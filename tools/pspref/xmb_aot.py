#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Adapt pinned Allegrex code generation into the working XMB CPU domain.

The decoder and scalar emitter come from the pinned GPL game-neutral compiler,
not its game runtime. Original/private firmware words and translations stay in
private outputs. Native instructions use the donor core's IR scheduling boundary
planner; loops/calls return through that core rather than becoming atomic HLE.
"""
import argparse
import base64
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

from xmb_delivery_overlay import FILES, render as delivery_render
from xmb_foundation import checked, pin, write
from xmb_native_leaf import replace_once

HEADER = 'Core/MIPS/NativeXmbAot.inl'
DONOR_REVISION = 'ef886b037bf936921835f563e03008dea87dfa3e'
FORBIDDEN = {'add','addi','sub','ll','sc','sync','cache','mfic','mtic','cop0',
             'break','syscall','halt','vfpu','invalid','ctc1','cfc1'}

WITNESS_QUERY = r'''
#include <set>
namespace NativeXmbAot {
extern bool observing;
extern u64 memoryEvents, memoryOutside, droppedWindows, witnessNativeStart;
extern std::set<u32> writeWindows;
void BeginWitness(); std::string WitnessDigest();
}
static void NativeXmbWitnessStart(DebuggerRequest &req) {
    if (!Core_IsStepping()) return req.Fail("Pause before starting a CPU witness");
    Core_RunOnCPUThread([&] {
        if (NativeXmbAot::observing) return req.Fail("Witness already started");
        NativeXmbAot::BeginWitness(); req.Respond().writeBool("enabled",true);
    });
}
static void NativeXmbWitnessFinish(DebuggerRequest &req) {
    if (!Core_IsStepping()) return req.Fail("Pause before reading a CPU witness");
    Core_RunOnCPUThread([&] {
        using namespace NativeXmbAot;
        if (!observing) return req.Fail("Witness not started");
        observing=false;
        auto &j=req.Respond(); j.writeString("sha256",WitnessDigest());
        j.writeFloat("memoryEvents",(double)memoryEvents);
        j.writeFloat("outsideMemory",(double)memoryOutside);
        j.writeFloat("droppedWindows",(double)droppedWindows);
        j.writeFloat("nativeInstructions",(double)(instructions-witnessNativeStart));
        j.pushArray("writeWindows"); for(u32 a:writeWindows) j.writeUint(a); j.pop();
    });
}
'''

RUNTIME = r'''
// Derived compiler expressions: DrummingBird1/gow-psp-recomp (GPL-3.0).
// CPU scheduling/FPU contracts: PPSSPP Project (GPL-2.0-or-later).
// Combined private experiment: GPL-3.0-only; retain component notices.
#include <cmath>
#include <set>
#include "Common/Crypto/sha256.h"
#include "Common/Math/math_util.h"
#include "Core/Config.h"
#ifdef _MSC_VER
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif
static bool CheckExecBreakpoints(const MIPSState *, u32);
static bool CheckMemBreakpoints(const MIPSState *, const MIPSInstruction *, MIPSOpcode);
static bool CheckRegBreakpoints(const MIPSState *, const MIPSInstruction *, MIPSOpcode, u32);
namespace NativeXmbAot {
struct Result { bool executed=false, ended=false, stopped=false; };
u64 instructions = 0, unsupportedData = 0, codeMisses = 0;
inline bool faultDone = false;
bool observing = false;
inline sha256_context memoryContext;
inline u64 memoryEvents = 0, memoryOutside = 0;
inline u64 witnessNativeStart = 0;
inline std::set<u32> writeWindows;
inline u64 droppedWindows = 0;
void BeginWitness() {
    sha256_starts(&memoryContext); memoryEvents=memoryOutside=droppedWindows=0;
    writeWindows.clear(); witnessNativeStart=instructions; observing=true;
}
std::string WitnessDigest() {
    auto copy=memoryContext; u8 hash[32]; sha256_finish(&copy,hash);
    const char *digits="0123456789abcdef"; std::string result;
    for (u8 b:hash) { result+=digits[b>>4]; result+=digits[b&15]; }
    return result;
}
static bool Before(MIPSState *mips, u32 pc, u32 word, bool control, bool checks, Result &result) {
    if (mips->pc != pc || (control && mips->inDelaySlot)) return false;
    if (!mips->space->IsValid4AlignedAddress(pc) || mips->space->ReadUnchecked_U32(pc) != word) { ++codeMisses; return false; }
    if (checks) {
        const MIPSOpcode op(word);
        const auto *info = MIPSGetInstruction(op);
        bool stop = CheckExecBreakpoints(mips,pc);
        if (g_breakpoints.HasMemChecks() && info && CheckMemBreakpoints(mips,info,op)) stop=true;
        const u32 mask = g_breakpoints.GetRegBreakpointMask();
        if (mask && info && CheckRegBreakpoints(mips,info,op,mask)) stop=true;
        if (stop) { result.stopped=true; return false; }
    }
    return true;
}
static bool Data(MIPSState *mips,u32 addr,u32 size,u32 alignment) {
    const u32 physical=addr&0x3fffffffu;
    if (physical < 0x08000000u || physical > 0x0a000000u-size || (addr & (alignment-1)) || !Memory::IsValidRange(addr,size)) {
        ++unsupportedData; return false;
    }
    return true;
}
static void W8(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U8((u8)v,a); }
static void W16(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U16((u16)v,a); }
static void W32(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U32(v,a); }
static bool Advance(MIPSState *mips, IRBlockState &block, Result &result, u32 pc,u32 word,bool wasDelay) {
    // Charge at each original boundary, just as the existing interpreter does.
    mips->downcount -= MIPSGetInstructionCycleEstimate(MIPSOpcode(word));
    if (mips->inDelaySlot && wasDelay) { mips->pc=mips->nextPC; mips->inDelaySlot=false; }
    result.executed=true;
    const bool ended=StepIRBlock(block,mips,MIPSOpcode(word),pc);
    if (!mips->inDelaySlot && (ended || coreState != CORE_RUNNING_CPU)) {
        result.ended=true; return false;
    }
    return true;
}
static void Branch(MIPSState *mips,u32 target) {
    mips->pc+=4; mips->nextPC=target; mips->inDelaySlot=true;
}
static u32 Lwl(MIPSState *m,u32 a,u32 old) {
    const u32 n=a&3, v=m->space->ReadUnchecked_U32(a&~3u);
    return n==3 ? v : (old & (0x00ffffffu>>(8*n))) | (v<<(24-8*n));
}
static u32 Lwr(MIPSState *m,u32 a,u32 old) {
    const u32 n=a&3, v=m->space->ReadUnchecked_U32(a&~3u);
    return n==0 ? v : (old & (0xffffff00u<<(24-8*n))) | (v>>(8*n));
}
static void Swl(MIPSState *m,u32 a,u32 v) {
    const u32 n=a&3; for (u32 j=0;j<=n;++j) W8(m,(a&~3u)+j,v>>(8*(3-n+j)));
}
static void Swr(MIPSState *m,u32 a,u32 v) {
    const u32 n=a&3; for (u32 j=0;j<4-n;++j) W8(m,a+j,v>>(8*j));
}
'''


def donor(root):
    from xmb_build import GIT,git
    if git(root,'rev-parse','HEAD') != DONOR_REVISION: raise ValueError('Wrong compiler donor revision')
    files=[]
    for name in ['recomp/allegrex.py','recomp/emitc.py','LICENSE']:
        data=subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+name],
            creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
        checked(root/name,hashlib.sha256(data).hexdigest());files.append(pin(root/name))
    for name in ['allegrex','emitc']:
        spec=importlib.util.spec_from_file_location(name,root/('recomp/'+name+'.py'))
        module=importlib.util.module_from_spec(spec);sys.modules[name]=module;spec.loader.exec_module(module)
    return sys.modules['allegrex'],sys.modules['emitc'],files


def selection(profile_path,discovery_path,limit,excluded=()):
    p=json.loads(profile_path.read_bytes());d=json.loads(discovery_path.read_bytes())
    if p.get('schema')!='psprecomp.xmb-route-profile.v1' or p.get('status')!='captured': raise ValueError('Require original reached profile')
    module=next(m for m in p['snapshots'][-1]['modules']['modules'] if m['name']=='scePaf_Module')
    memories=[base64.b64decode(m['base64'],validate=True) for m in d['messages']
              if m.get('event')=='memory.read' and len(m.get('base64',''))>1000000]
    raw=next(m for m in memories if len(m)==module['size'])
    for sample in p['hot_function_samples']:
        offset=sample['function']['address']-module['address']
        if raw[offset:offset+sample['captured_bytes']]!=base64.b64decode(sample['memory']['base64'],validate=True):
            raise ValueError('Earlier complete code differs from reached sample')
    targets=[]
    for f in p['post14s_ranking']['functions']:
        if f['module']!='scePaf_Module':continue
        offset=f['address']-module['address']
        if not 0<=offset<module['size'] or f['size']%4 or not 4<=f['size']<=8192 or offset+f['size']>len(raw):continue
        targets.append(dict(f,words=list(struct.unpack('<'+'I'*(f['size']//4),raw[offset:offset+f['size']]))))
        if len(targets)==limit:break
    if len(targets)!=limit:raise ValueError('Incomplete reached compilation selection')
    if not set(excluded).issubset({t['address'] for t in targets}):raise ValueError('Excluded function absent from reached selection')
    targets=[t for t in targets if t['address'] not in excluded]
    if not targets:raise ValueError('No selected CPU work remains')
    return module,targets


def expression(i,emitter):
    if i.op in FORBIDDEN:raise ValueError('Unsupported semantic '+i.op)
    body=emitter.simple(i)
    body=re.sub(r'c->fpr\[(\d+)\]\.i',r'mips->fi[\1]',body)
    body=re.sub(r'c->fpr\[(\d+)\]\.f',r'mips->f[\1]',body)
    body=body.replace('c->','mips->')
    for width in [8,16,32]:
        body=body.replace('rt_r'+str(width)+'(',f'mips->space->ReadUnchecked_U{width}(')
        body=body.replace('rt_w'+str(width)+'(',f'W{width}(mips,')
    for name,cpp in [('lwl','Lwl'),('lwr','Lwr'),('swl','Swl'),('swr','Swr')]:body=body.replace('rt_'+name+'(',cpp+'(mips,')
    for name,fn in [('trunc','truncf'),('ceil','ceilf'),('floor','floorf')]:
        body=body.replace('rt_'+name+'_w_s('+f'mips->f[{i.fs}]'+')',f'(u32)SaturatedFloatToInt({fn}(FlushForConversion(mips,mips->f[{i.fs}])))')
    if i.op=='mul.s':
        body=f'if ((std::isinf(mips->f[{i.fs}]) && mips->f[{i.ft}]==0.0f) || (std::isinf(mips->f[{i.ft}]) && mips->f[{i.fs}]==0.0f)) mips->fi[{i.fd}]=0x7fc00000; else '+body
    if i.op=='div.s':
        body=(f'mips->fcr31 &= ~FCR31_CAUSE_DIV_BY_ZERO;\n'
            f'if (mips->f[{i.ft}]==0.0f && mips->f[{i.fs}]!=0.0f && std::isfinite(mips->f[{i.fs}])) {{\n'
            'mips->fcr31 |= FCR31_CAUSE_DIV_BY_ZERO;\n'
            'if (!(mips->fcr31 & FCR31_ENABLE_DIV_BY_ZERO)) mips->fcr31 |= FCR31_FLAG_DIV_BY_ZERO;\n}\n'+body)
    if i.op=='sqrt.s':
        body+=f' if (mips->f[{i.fs}]<0.0f) mips->fi[{i.fd}]=0x7fc00000;'
    body=body.replace('isnan(','std::isnan(')
    if 'rt_' in body:raise ValueError('Unadapted compiler helper '+i.op)
    if i.op in ('lw','lh','lhu','lb','lbu') and i.rt==0:
        size=4 if i.op=='lw' else 2 if i.op in ('lh','lhu') else 1
        body=f'(void)mips->space->ReadUnchecked_U{size*8}(dataAddress);'
    return body


def render(root,profile_path,discovery_path,donor_root,limit=35,fault_pc=None,fault_kind='register',reference=False,excluded=(),control_witness=True,predecode=True,word_stores=True):
    if not 1<=limit<=64 or fault_kind not in ('register','store') or (reference and fault_pc is not None):
        raise ValueError('Invalid bounded AOT selection')
    decoder,emitter,_=donor(donor_root)
    module,targets=selection(profile_path,discovery_path,limit,excluded)
    generated=RUNTIME;addresses=set();unsupported=[];groups=[];indexed_words=[]
    if word_stores:
        # Preserve the reference's single aligned read/modify/write transaction,
        # including observers sharing RAM, rather than splitting it into bytes.
        generated=replace_once(generated,'const u32 n=a&3; for (u32 j=0;j<=n;++j) W8(m,(a&~3u)+j,v>>(8*(3-n+j)));',
            'const u32 n=a&3, old=m->space->ReadUnchecked_U32(a&~3u);\n'
            '    W32(m,a&~3u,(old & (0xffffff00u<<(8*n))) | (v>>(24-8*n)));')
        generated=replace_once(generated,'const u32 n=a&3; for (u32 j=0;j<4-n;++j) W8(m,a+j,v>>(8*j));',
            'const u32 n=a&3, old=m->space->ReadUnchecked_U32(a&~3u);\n'
            '    W32(m,a&~3u,(old & (0x00ffffffu>>(24-8*n))) | (v<<(8*n)));')
    if predecode:
        generated=replace_once(generated,'u32 pc,u32 word,bool wasDelay) {',
            'u32 pc,u32 word,bool wasDelay,int cycles,bool linear) {')
        generated=replace_once(generated,'mips->downcount -= MIPSGetInstructionCycleEstimate(MIPSOpcode(word));',
            'mips->downcount -= cycles;')
        generated=replace_once(generated,'const bool ended=StepIRBlock(block,mips,MIPSOpcode(word),pc);',
            'bool ended;\n    if (linear && !block.endAfterNext && !block.skipNext && !block.continueAfterNext) {\n'
            '        ++block.numInstructions; ended=false;\n'
            '    } else ended=StepIRBlock(block,mips,MIPSOpcode(word),pc);')
        # This marker is filled once the statically compiled instruction set is known.
        generated+='\n// NATIVE_METADATA_CACHE\n'
    for group,target in enumerate(targets):
        statements=[]
        for index,w in enumerate(target['words']):
            pc=target['address']+4*index;i=decoder.decode(w,pc)
            if pc in addresses:continue
            try:
                if i.has_delay_slot:
                    if index+1>=len(target['words']) or decoder.decode(target['words'][index+1],pc+4).has_delay_slot:
                        raise ValueError('Control delay outside captured extent')
                    body=''
                else:body=expression(i,emitter)
            except (ValueError,KeyError,emitter.Untranslatable) as exc:
                unsupported.append({'pc':pc,'op':i.op,'reason':str(exc)});continue
            statement=f' L_{pc:x}: {{\nconst u32 pc={pc}u, word={w}u;\nif (!Before(mips,pc,word,{str(i.has_delay_slot).lower()},checks,result)) return result;\n'
            # Guard data before counting or writing any part of this instruction.
            memory=i.op in {'lb','lbu','lh','lhu','lw','lwl','lwr','sb','sh','sw','swl','swr','lwc1','swc1'}
            if memory:
                size=1 if i.op in ('lb','lbu','sb') else 2 if i.op in ('lh','lhu','sh') else 4
                merge=i.op in ('lwl','lwr','swl','swr')
                statement+=f'const u32 dataAddress=mips->r[{i.rs}]+{i.imm & 0xffffffff}u;\nif (!Data(mips,{"dataAddress&~3u" if merge else "dataAddress"},{size},{size})) return result;\n'
            if i.op=='div.s':
                statement+=f'if (g_Config.bEnableFPUExceptionTraps && mips->f[{i.ft}]==0.0f && mips->f[{i.fs}]!=0.0f && std::isfinite(mips->f[{i.fs}])) return result;\n'
            if i.has_delay_slot:
                statement+=f'if (!mips->space->IsValid4AlignedAddress(pc+4) || mips->space->ReadUnchecked_U32(pc+4)!={target["words"][index+1]}u) {{ ++codeMisses; return result; }}\n'
                condition=emitter.branch_cond(i).replace('c->','mips->') if i.flow==decoder.BRANCH else 'true'
                target_expr=f'(mips->r[{i.rs}] & ~3u)' if i.flow in (decoder.JR,decoder.JALR) else f'{i.target}u'
                statement+=f'const bool taken=({condition}); const u32 destination={target_expr};\nif (taken && (!mips->space->IsValidAddress(destination) || (destination&3))) return result;\n'
            statement+='const bool wasDelay=mips->inDelaySlot;\nNativeXmbProfile::Instruction(mips,pc,word);\nif (NativeXmbProfile::enabled || observing) ++instructions;\n'
            if i.has_delay_slot:
                if i.link:
                    rd=i.rd if i.flow==decoder.JALR else 31
                    if rd:statement+=f'mips->r[{rd}]=pc+8;\n'
                statement+='if (taken) Branch(mips,destination);\n'
                if i.likely:
                    statement+='else { mips->pc+=8; mips->downcount-=MIPSGetInstructionCycleEstimate(MIPSOpcode('+str(target['words'][index+1])+'u)); }\n'
                else:statement+='else mips->pc+=4;\n'
            else:statement+=body+'\nmips->pc+=4;\n'
            if fault_pc==pc:
                if fault_kind=='register':statement+='if (!faultDone) { mips->r[2]^=1; faultDone=true; }\n'
                else:
                    if i.op!='sw':raise ValueError('Store fault requires an actual word store')
                    statement+='if (!faultDone) { W32(mips,dataAddress,mips->space->ReadUnchecked_U32(dataAddress)^1u); faultDone=true; }\n'
            cache=f',cycleCache[{len(indexed_words)}],linearCache[{len(indexed_words)}]' if predecode else ''
            statement+=f'if (!Advance(mips,block,result,pc,word,wasDelay{cache})) return result;\n'
            statement+=f'if (mips->pc!=pc+4) return result;\n}}\n'
            statements.append((pc,statement));addresses.add(pc);indexed_words.append(w)
        if not statements:continue
        # A missing/uncompiled instruction must return to the existing interpreter,
        # not fall through to the next supported label and omit its effects.
        function=f'static Result Group{group}(MIPSState *mips,IRBlockState &block,bool checks) {{\nResult result;\nswitch(mips->pc) {{\n'
        for pc,_ in statements:function+=f'case {pc}u: goto L_{pc:x};\n'
        function+='default:return result;\n}\n'
        for j,(pc,statement) in enumerate(statements):
            function+=statement
            if j+1==len(statements) or statements[j+1][0]!=pc+4:function+='return result;\n'
        function+='return result;\n}\n';generated+=function;groups.append((group,[pc for pc,_ in statements]))
    if fault_pc is not None and fault_pc not in addresses:raise ValueError('Fault PC is not compiled')
    if predecode:
        metadata=f'static int cycleCache[{len(indexed_words)}];\nstatic bool linearCache[{len(indexed_words)}];\nstatic bool metadataReady=false;\n'
        metadata+='static void PrepareMetadata() {\nstatic const u32 words[]={'+','.join(str(w)+'u' for w in indexed_words)+'};\n'
        metadata+=f'for (int i=0;i<{len(indexed_words)};++i) {{\n'
        metadata+='cycleCache[i]=MIPSGetInstructionCycleEstimate(MIPSOpcode(words[i]));\n'
        metadata+='linearCache[i]=GetIRBlockEnd(MIPSOpcode(words[i]))==IRBlockEnd::NONE;\n}\nmetadataReady=true;\n}\n'
        generated=replace_once(generated,'// NATIVE_METADATA_CACHE',metadata)
    generated+='static Result Run(MIPSState *mips,IRBlockState &block,bool checks) {\n'
    if reference:generated+='return {}; // Build-selected original interpreter counterpart.\n'
    generated+='if (mips->IsMediaEngine()) return {};\n'
    if predecode:generated+='if (!metadataReady) PrepareMetadata();\n'
    generated+='switch(mips->pc) {\n'
    for group,pcs in groups:
        for pc in pcs:generated+=f'case {pc}u:\n'
        generated+=f'return Group{group}(mips,block,checks);\n'
    generated+='default:return {};\n}\n}\n'
    generated+='void Observe(MIPSState *mips,u32 pc,u32 word) {\nif (!observing || mips->IsMediaEngine()) return;\nswitch(pc) {\n'
    for pc in sorted(addresses):generated+=f'case {pc}u:\n'
    generated+='break;\ndefault:return;\n}\n'
    generated+=r'''
    const u32 op=word>>26, rs=(word>>21)&31, rt=(word>>16)&31;
    u32 size=0; bool store=false;
    switch (op) {
    case 32:case 36:size=1;break; case 33:case 37:size=2;break;
    case 34:case 35:case 38:case 49:size=4;break;
    case 40:size=1;store=true;break;case 41:size=2;store=true;break;
    case 42:case 43:case 46:case 57:size=4;store=true;break;
    default:return;
    }
    const u32 addr=mips->r[rs]+(u32)(s32)(s16)word;
    const bool merge=op==34||op==38||op==42||op==46;
    const u32 start=merge ? addr&~3u : addr;
    if (!Data(mips,start,size,merge?1:size)) { ++memoryOutside;return; }
    const u32 value=op==57 ? mips->fi[rt] : mips->r[rt];
    // Canonical little-endian transcript: original PC/op/address, source value
    // and old memory bytes. Final touched windows are read independently later.
    u8 bytes[20]{};
    const u32 fields[]={pc,word,addr,value};
    for (int k=0;k<4;++k) for (int j=0;j<4;++j) bytes[4*k+j]=(u8)(fields[k]>>(8*j));
    for (u32 j=0;j<size;++j) bytes[16+j]=mips->space->ReadUnchecked_U8(start+j);
    sha256_update(&memoryContext,bytes,16+size);++memoryEvents;
    if (store) {
        for (u32 w=start&~15u;w<=((start+size-1)&~15u);w+=16) {
            if (writeWindows.count(w) || writeWindows.size()<8192) writeWindows.insert(w);
            else ++droppedWindows;
        }
    }
}
}
#ifdef _MSC_VER
#pragma float_control(pop)
#endif
'''
    files=delivery_render(root);files[HEADER]=generated.encode()
    name='Core/MIPS/MIPSTables.cpp';text=files[name].decode()
    anchor='// This is the fast runloop for the interpreter.'
    text=replace_once(text,anchor,'#include "Core/MIPS/NativeXmbAot.inl"\n\n'+anchor)
    for context,checks in [('static void RunUntilDowncountZeroFast(MIPSState *mips) {','false'),
                           ('static void RunUntilDowncountZeroWithChecks(MIPSState *mips, u64 globalTicks) {','true')]:
        start=text.index(context);at=text.index('\t\twhile (true) {',start)+len('\t\twhile (true) {')
        text=text[:at]+f'\n\t\t\tconst auto native=NativeXmbAot::Run(mips,block,{checks});\n\t\t\tif (native.stopped) return;\n\t\t\tif (native.executed) {{ if (native.ended) break; continue; }}\n'+text[at:]
    files[name]=text.encode()
    name='Core/MIPS/NativeXmbProfile.h';text=files[name].decode()
    text=replace_once(text,'namespace NativeXmbProfile {',
        'namespace NativeXmbAot { extern bool observing; void Observe(MIPSState *,u32,u32); }\nnamespace NativeXmbProfile {')
    text=replace_once(text,'inline void Instruction(MIPSState *mips, u32 pc, u32 op) {',
        'inline void Instruction(MIPSState *mips, u32 pc, u32 op) {\n    if (NativeXmbAot::observing) NativeXmbAot::Observe(mips,pc,op);')
    files[name]=text.encode()
    name='Core/Debugger/WebSocket/CPUCoreSubscriber.cpp';text=files[name].decode()
    query=WITNESS_QUERY
    if control_witness:
        query=replace_once(query,'NativeXmbAot::BeginWitness(); req.Respond().writeBool("enabled",true);',
            'NativeXmbAot::BeginWitness(); auto &j=req.Respond(); j.writeBool("enabled",true);\n'
            '        j.writeUint("fcr31",currentMIPS->fcr31); j.writeUint("fpcond",currentMIPS->fpcond);')
        query=replace_once(query,'auto &j=req.Respond(); j.writeString("sha256",WitnessDigest());',
            'auto &j=req.Respond(); j.writeString("sha256",WitnessDigest());\n'
            '        j.writeUint("fcr31",currentMIPS->fcr31); j.writeUint("fpcond",currentMIPS->fpcond);')
    text=replace_once(text,'static void NativeXmbProfileStart(DebuggerRequest &req) {',
        'namespace NativeXmbAot { extern u64 instructions, unsupportedData, codeMisses; }\n'+query+
        'static void NativeXmbProfileStart(DebuggerRequest &req) {')
    text=replace_once(text,'j.writeBool("enabled",enabled);',
        'j.writeBool("enabled",enabled);\n        j.writeFloat("nativeInstructions",(double)NativeXmbAot::instructions);\n'
        '        j.writeFloat("nativeUnsupportedData",(double)NativeXmbAot::unsupportedData);\n'
        '        j.writeFloat("nativeCodeMisses",(double)NativeXmbAot::codeMisses);')
    files[name]=text.encode()
    text=files[name].decode()
    text=replace_once(text,'\tmap["native.xmb.profile.start"] = &NativeXmbProfileStart;',
        '\tmap["native.xmb.witness.start"] = &NativeXmbWitnessStart;\n'
        '\tmap["native.xmb.witness.finish"] = &NativeXmbWitnessFinish;\n'
        '\tmap["native.xmb.profile.start"] = &NativeXmbProfileStart;')
    files[name]=text.encode()
    return files,{'module':module,'functions':len(groups),'compiled_instructions':len(addresses),
                  'unsupported':unsupported,'selected_function_addresses':[t['address'] for t in targets],
                  'excluded_function_addresses':sorted(set(excluded))}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['source-root','compiler-donor']:p.add_argument('--'+name,type=Path,required=True)
    for name in ['profile','discovery','output','restore-overlay']:p.add_argument('--'+name,type=Path)
    p.add_argument('--functions',type=int,default=35,choices=range(1,65))
    p.add_argument('--fault-pc',type=lambda x:int(x,0));p.add_argument('--fault-kind',choices=['register','store'],default='register')
    p.add_argument('--reference',action='store_true',help='Build the all-interpreted comparable observer')
    p.add_argument('--exclude-function',type=lambda x:int(x,0),action='append',default=[],help='Keep an explicitly unqualified routine interpreted')
    args=p.parse_args()
    from xmb_build import git,validate_source
    root=args.source_root.resolve(strict=True)
    if args.restore_overlay:
        r=json.loads(args.restore_overlay.read_bytes())
        files,_=render(root,Path(r['profile']['path']),Path(r['discovery']['path']),args.compiler_donor,r['function_limit'],r['fault_pc'],r['fault_kind'],r['reference'],r['excluded'],r.get('control_witness',False),r.get('predecode',False),r.get('word_stores',False))
        for n,data in files.items():checked(root/n,hashlib.sha256(data).hexdigest())
        for n in FILES:(root/n).write_text(git(root,'show','HEAD:'+n)+'\n',encoding='utf-8',newline='\n')
        for n in [HEADER,'Core/MIPS/NativeXmbProfile.h']:(root/n).unlink()
        validate_source(root);print('Restored source; retained native CPU experiment');return 0
    validate_source(root)
    if args.profile is None or args.discovery is None or args.output is None:raise ValueError('Supply reached inputs and a fresh output')
    out=args.output.resolve()
    if out.exists() or root==out or root in out.parents or out in root.parents:raise ValueError('Use a fresh separate output')
    if any((root/n).exists() for n in [HEADER,'Core/MIPS/NativeXmbProfile.h']):raise ValueError('Private header already exists')
    if args.reference and args.fault_pc is not None:raise ValueError('Reference cannot inject a native fault')
    files,summary=render(root,args.profile,args.discovery,args.compiler_donor,args.functions,args.fault_pc,args.fault_kind,args.reference,args.exclude_function)
    _,_,donor_files=donor(args.compiler_donor)
    out.mkdir(parents=True);(out/'generator.py').write_bytes(Path(__file__).read_bytes())
    for n,data in files.items():
        dest=out/n;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(data);(root/n).write_bytes(data)
    r={'schema':'psprecomp.xmb-aot-overlay.v1','generator':pin(out/'generator.py'),
       'profile':pin(args.profile),'discovery':pin(args.discovery),'compiler_donor':str(args.compiler_donor.resolve()),
       'compiler_sources':donor_files,'function_limit':args.functions,'fault_pc':args.fault_pc,'fault_kind':args.fault_kind,'reference':args.reference,'excluded':args.exclude_function,'control_witness':True,'predecode':True,'word_stores':True,
       'injected_wrong_return':args.fault_pc is not None and args.fault_kind=='register',
       'injected_wrong_store':args.fault_pc is not None and args.fault_kind=='store','summary':summary,
       'files':[pin(out/n) for n in files]}
    write(out/'receipt.json',r);print(json.dumps({'functions':summary['functions'],'instructions':summary['compiled_instructions'],'unsupported':len(summary['unsupported'])}));return 0


if __name__=='__main__':raise SystemExit(main())
