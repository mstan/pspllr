#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile an observed batch of original XMB integer leaves in one overlay.

The private output contains owned code and must not be redistributed. This is
bounded CPU compilation, not qualification of inherited HLE kernel services.
Unsupported code remains interpreted; it is never replaced with success.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct

from xmb_foundation import checked, pin, write
from xmb_native_leaf import FILES, replace_once

HEADER = 'Core/HLE/NativeXmbBatch.inl'
MODULES = ('scePaf_Module','sceVshCommonUtil_Module')


def decode(word):
    op,rs,rt,rd,sa,fn=word>>26,(word>>21)&31,(word>>16)&31,(word>>11)&31,(word>>6)&31,word&63
    imm=word&65535; simm=imm if imm<32768 else imm-65536
    if word==0: return ('nop',0,0,0,0)
    if op==15 and rs==0: return ('lui',rt,0,0,imm<<16)
    if op in (9,10,11,12,13,14):
        return ({9:'addiu',10:'slti',11:'sltiu',12:'andi',13:'ori',14:'xori'}[op],rt,rs,0,simm if op<12 else imm)
    if op==0 and sa==0 and fn in (33,35,36,37,38,39,42,43,10,11):
        return ({33:'addu',35:'subu',36:'and',37:'or',38:'xor',39:'nor',42:'slt',43:'sltu',10:'movz',11:'movn'}[fn],rd,rs,rt,0)
    if op==0 and fn in (0,2,3) and rs==0:
        return ({0:'sll',2:'srl',3:'sra'}[fn],rd,rt,0,sa)
    if op==0 and fn in (4,6,7) and sa==0:
        return ({4:'sllv',6:'srlv',7:'srav'}[fn],rd,rt,rs,0)
    if op in (32,33,35,36,37,40,41,43):
        return ({32:'lb',33:'lh',35:'lw',36:'lbu',37:'lhu',40:'sb',41:'sh',43:'sw'}[op],rt,rs,0,simm)
    raise ValueError('Unsupported instruction')


def operations(words):
    if not 2<=len(words)<=128 or words[-2]!=0x03e00008:
        raise ValueError('Expected 2-128 instructions ending JR RA and its delay slot')
    result=[]
    for index,w in enumerate(words):
        if index==len(words)-2: continue
        step=decode(w)
        if step[1]==31 and step[0] not in ('sw','sh','sb'):
            raise ValueError('RA writes require another return contract')
        result.append((index,step))
    return result


def translation(words,wrong_return=False,wrong_store=False):
    lines=[]
    store_injected=False
    for i,(kind,d,s,t,imm) in operations(words):
        a,b=f'mips->r[{s}]',f'mips->r[{t}]'; uimm=f'0x{imm&0xffffffff:08x}u'
        if kind=='nop': continue
        expressions={'lui':uimm,'addiu':f'{a} + {uimm}',
                     'slti':f'(({a} ^ 0x80000000u) < ({uimm} ^ 0x80000000u))',
                     'sltiu':f'{a} < {uimm}','andi':f'{a} & {uimm}',
                     'ori':f'{a} | {uimm}','xori':f'{a} ^ {uimm}',
                     'addu':f'{a} + {b}','subu':f'{a} - {b}','and':f'{a} & {b}',
                     'or':f'{a} | {b}','xor':f'{a} ^ {b}','nor':f'~({a} | {b})',
                     'slt':f'(({a} ^ 0x80000000u) < ({b} ^ 0x80000000u))','sltu':f'{a} < {b}',
                     'sll':f'{a} << {imm}','srl':f'{a} >> {imm}',
                     'sra':f'({a} >> {imm}) | ((0u - ({a} >> 31)) << {32-imm if imm else 0})' if imm else a,
                     'sllv':f'{a} << ({b} & 31)','srlv':f'{a} >> ({b} & 31)',
                     'srav':f'({a} >> ({b} & 31)) | ((0u - ({a} >> 31)) & ~(0xffffffffu >> ({b} & 31)))'}
        if kind in ('movz','movn'):
            if d: lines.append(f'if ({b} {"==" if kind=="movz" else "!="} 0) mips->r[{d}] = {a};')
        elif kind in expressions:
            if d: lines.append(f'mips->r[{d}] = {expressions[kind]};')
        else:
            size=4 if kind in ('lw','sw') else 2 if kind in ('lh','lhu','sh') else 1
            addr=f'addr{i}'
            lines += [f'const u32 {addr} = {a} + {uimm};',
                      f'if ({addr} < 0x08000000u || {addr} > 0x{0x0a000000-size:08x}u || ({addr} & {size-1}) != 0 || !Memory::IsValidRange({addr}, {size}))',
                      '    throw std::runtime_error("native XMB batch: unsupported data address");']
            if kind in ('sw','sh','sb'):
                value=f'mips->r[{d}]'
                if wrong_store and not store_injected:
                    value+=' ^ 1u'; store_injected=True
                lines.append(f'mips->space->WriteUnchecked_U{size*8}({value}, {addr});')
            elif d:
                expr=f'mips->space->ReadUnchecked_U{size*8}({addr})'
                if kind in ('lb','lh'):
                    sign=1<<(size*8-1)
                    expr=f'(({expr} ^ {sign}u) - {sign}u)'
                lines.append(f'mips->r[{d}] = {expr};')
    if wrong_store and not store_injected: raise ValueError('Memory fault requires an actual store')
    if wrong_return: lines.append('mips->r[2] ^= 1u; // deliberately linked mismatch specimen')
    lines += ['mips->nextPC = mips->r[31];','mips->inDelaySlot = false;',f'return {len(words)-1};']
    return '\n'.join('    '+line for line in lines)


def memory_windows(words,registers,read):
    """Plan read-only witnesses; actual reference execution supplies results."""
    regs=list(registers[:32]); windows=set(); pending={}
    for _,(kind,d,s,t,imm) in operations(words):
        a,b=regs[s],regs[t]; mask=0xffffffff
        if kind=='nop': continue
        vals={'lui':imm,'addiu':a+imm,'slti':(a^0x80000000)<((imm&mask)^0x80000000),
              'sltiu':a<(imm&mask),'andi':a&imm,'ori':a|imm,'xori':a^imm,
              'addu':a+b,'subu':a-b,'and':a&b,'or':a|b,'xor':a^b,'nor':~(a|b),
              'slt':(a^0x80000000)<(b^0x80000000),'sltu':a<b,
              'sll':lambda:a<<imm,'srl':lambda:a>>imm,
              'sra':lambda:(a if a<0x80000000 else a-0x100000000)>>imm,
              'sllv':a<<(b&31),'srlv':a>>(b&31),'srav':(a if a<0x80000000 else a-0x100000000)>>(b&31)}
        if kind in ('movz','movn'):
            if (b==0)==(kind=='movz'): regs[d]=a
        elif kind in vals: regs[d]=int(vals[kind]() if callable(vals[kind]) else vals[kind])&mask
        else:
            size=4 if kind in ('lw','sw') else 2 if kind in ('lh','lhu','sh') else 1
            addr=(a+imm)&mask
            if addr<0x08000000 or addr>0x0a000000-size or addr&(size-1):
                raise ValueError('Actual call uses an unsupported data address')
            windows.add(addr&~15)
            if kind in ('sw','sh','sb'):
                for j in range(size): pending[addr+j]=(regs[d]>>(8*j))&255
            else:
                data=read(addr,size)
                value=int.from_bytes(bytes(pending.get(addr+j,data[j]) for j in range(size)),'little')
                if kind in ('lb','lh') and value&(1<<(8*size-1)): value-=1<<(8*size)
                regs[d]=value&mask
        regs[0]=0
    return sorted(windows)


def selected(record):
    if record.get('schema')!='psprecomp.xmb-batch-observation.v1' or record.get('status')!='captured':
        raise ValueError('Expected a complete actual original batch observation')
    if record.get('writes_or_register_overrides') is not False or not record.get('controlled_inspection_stop'):
        raise ValueError('Expected read-only original counterpart observation')
    targets=record['targets']
    if not 2<=len(targets)<=128 or len(targets)!=len(record['calls']):
        raise ValueError('Expected 2-128 distinct observed functions')
    keys=set(); ranges=[]
    for target,call in zip(targets,record['calls']):
        module=target['module']; addr=target['address']; words=target['words']; key=(module['name'],target['offset'])
        if key in keys or module['name'] not in MODULES: raise ValueError('Duplicate or unsupported module target')
        keys.add(key); operations(words)
        if addr!=module['address']+target['offset'] or target['offset']<0 or target['offset']+len(words)*4>module['size']:
            raise ValueError('Target outside selected module')
        if any(addr<end and start<addr+4*len(words) for start,end in ranges):
            raise ValueError('Overlapping function extents')
        ranges.append((addr,addr+4*len(words)))
        before,after=call['before'],call['after']
        if before['status']['pc']!=addr or before['code_memory']['base64']!=base64.b64encode(struct.pack('<'+'I'*len(words),*words)).decode():
            raise ValueError('Target code differs from original actual entry')
        if any('replacement:' in line.get('name','') for line in call['entry_display']['lines']):
            raise ValueError('Expected original interpreted instruction counterpart')
        category=before['regs']['categories'][0]
        ra=category['uintValues'][category['registerNames'].index('ra')]
        if after['status']['pc']!=ra or after['status']['ticks']-before['status']['ticks']!=len(words):
            raise ValueError('Original caller return/model-cycle contract differs')
    return targets


def render(root,observation,fault_index=None,fault_kind='return'):
    from xmb_build import git
    record=json.loads(observation.read_bytes()); targets=selected(record)
    if fault_kind not in ('return','store'): raise ValueError('Invalid injected fault kind')
    if fault_index is not None and not 0<=fault_index<len(targets): raise ValueError('Invalid injected target index')
    header='#include <stdexcept>\n// Private owned-code translations; do not redistribute.\n'
    for i,target in enumerate(targets):
        header+=f'static int Replace_NativeXmbBatch_{i}(MIPSState *mips) {{\n{translation(target["words"],i==fault_index and fault_kind=="return",i==fault_index and fault_kind=="store")}\n}}\n'
    original={n:git(root,'show','HEAD:'+n)+'\n' for n in FILES}
    table=replace_once(original[FILES[0]],'static const ReplacementTableEntry entries[] = {',
                       f'#include "{HEADER}"\n\nstatic const ReplacementTableEntry entries[] = {{')
    entries=''.join(f'\n\t{{ "native_xmb_batch_{i}", &Replace_NativeXmbBatch_{i}, nullptr, 0, 0 }},' for i in range(len(targets)))
    table=replace_once(table,'\n\t{}\n};',entries+'\n\t{}\n};')
    install='void Replacement_InstallNativeXmbBatch(const char *name, u32 base, u32 size) {\n'
    for name in sorted({t['module']['name'] for t in targets}):
        group=[(i,t) for i,t in enumerate(targets) if t['module']['name']==name]; mod=group[0][1]['module']
        if any(t['module']!=mod for _,t in group): raise ValueError('Inconsistent module identity')
        install+=f'  if (strcmp(name, "{name}") == 0) {{\n    if (base != {mod["address"]}u || size != {mod["size"]}u) throw std::runtime_error("native XMB batch: module identity changed");\n'
        # Validate every code word before installing any replacement in this module.
        for _,t in group:
            for j,w in enumerate(t['words']):
                install+=f'    if (Memory::ReadUnchecked_U32(base + {t["offset"]+4*j}u) != {w}u) throw std::runtime_error("native XMB batch: code identity changed");\n'
        for i,t in group:
            addr=f'base + {t["offset"]}u'; size=4*len(t['words'])
            install+=f'    WriteReplaceInstruction({addr}, ARRAY_SIZE(entries) - {len(targets)+1-i}, {addr}, {size}, HashReplacedFunc({addr}, {size}));\n'
        install+='  }\n'
    install+='}\n\n'
    table=replace_once(table,'void WriteReplaceInstructions(u32 address, u64 hash, int size) {',
                       install+'void WriteReplaceInstructions(u32 address, u64 hash, int size) {')
    loader=replace_once(original[FILES[1]],'#include "Core/HLE/ReplaceTables.h"',
                        '#include "Core/HLE/ReplaceTables.h"\nvoid Replacement_InstallNativeXmbBatch(const char *, u32, u32);')
    loader=replace_once(loader,'\t// Look at the exports, too.',
                        '\tReplacement_InstallNativeXmbBatch(module->GetName(), module->memoryBlockAddr, module->memoryBlockSize);\n\n\t// Look at the exports, too.')
    return {FILES[0]:table.encode(),FILES[1]:loader.encode(),HEADER:header.encode()}


def validate_overlay(root,path):
    overlay=json.loads(path.read_bytes())
    if overlay.get('schema')!='psprecomp.xmb-native-batch-overlay.v1': raise ValueError('Unexpected batch overlay schema')
    observation=checked(Path(overlay['observation']['path']),overlay['observation']['sha256'])
    checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
    injected=overlay['fault_index'] is not None
    kind=overlay.get('fault_kind','return')
    if (overlay['injected_wrong_return']!=(injected and kind=='return') or
            overlay['injected_wrong_store']!=(injected and kind=='store')):
        raise ValueError('Injected mode flags differ from the emitted batch selection')
    targets=selected(json.loads(observation.read_bytes()))
    if overlay['function_count']!=len(targets) or overlay['instruction_count']!=sum(len(t['words']) for t in targets):
        raise ValueError('Batch coverage metadata differs from observed functions')
    for n,data in render(root,observation,overlay['fault_index'],overlay.get('fault_kind','return')).items():
        checked(root/n,hashlib.sha256(data).hexdigest())
    return overlay


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-root',type=Path,required=True)
    p.add_argument('--observation',type=Path)
    p.add_argument('--output',type=Path)
    p.add_argument('--fault-index',type=int)
    p.add_argument('--fault-kind',choices=['return','store'],default='return')
    p.add_argument('--restore-overlay',type=Path)
    args=p.parse_args()
    try:
        from xmb_build import git,validate_source
        root=args.source_root.resolve(strict=True)
        if args.restore_overlay:
            validate_overlay(root,args.restore_overlay)
            for n in FILES: (root/n).write_text(git(root,'show','HEAD:'+n)+'\n',encoding='utf-8',newline='\n')
            (root/HEADER).unlink(); validate_source(root)
            print('Restored pinned source; retained private batch evidence'); return 0
        validate_source(root)
        if not args.observation or not args.output: raise ValueError('Supply observation and fresh output')
        if (root/HEADER).exists(): raise ValueError('Unexpected existing private batch header')
        files=render(root,args.observation,args.fault_index,args.fault_kind); out=args.output.resolve()
        if out.exists() or out==root or root in out.parents or out in root.parents:
            raise ValueError('Use a fresh overlay output separate from source')
        out.mkdir(parents=True); (out/'generator.py').write_bytes(Path(__file__).read_bytes())
        for n,data in files.items():
            dest=out/n; dest.parent.mkdir(parents=True,exist_ok=True); dest.write_bytes(data); (root/n).write_bytes(data)
        targets=selected(json.loads(args.observation.read_bytes()))
        record={'schema':'psprecomp.xmb-native-batch-overlay.v1','observation':pin(args.observation),
                'generator':pin(out/'generator.py'),'fault_index':args.fault_index,'fault_kind':args.fault_kind,
                'injected_wrong_return':args.fault_index is not None and args.fault_kind=='return',
                'injected_wrong_store':args.fault_index is not None and args.fault_kind=='store',
                'function_count':len(targets),'instruction_count':sum(len(t['words']) for t in targets),
                'files':[pin(out/n) for n in files]}
        write(out/'receipt.json',record); print(json.dumps({k:record[k] for k in ['function_count','instruction_count','fault_index']})); return 0
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc)); return 2


if __name__=='__main__': raise SystemExit(main())
