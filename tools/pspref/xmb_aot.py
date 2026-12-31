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
#include "Core/MIPS/PspllrFloat.h"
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
// Execution totals are independent of optional profiling and recording.
u64 totalNativeInstructions = 0;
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
    const bool mainRam=physical >= 0x08000000u && physical <= 0x0a000000u-size;
    // The main CPU's VRAM and scratchpad are plain memory behind the same
    // accessors the interpreter uses. The Media Engine has its own memory at
    // those addresses, so it keeps the interpreter there.
    const bool local=!mips->IsMediaEngine() &&
        ((addr&0xbf800000u) == 0x04000000u || (addr&0x3fffc000u) == 0x00010000u);
    if ((!mainRam && !local) || (addr & (alignment-1)) || !Memory::IsValidRange(addr,size)) {
        ++unsupportedData; return false;
    }
    return true;
}
static void W8(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U8((u8)v,a); }
static void W16(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U16((u16)v,a); }
static void W32(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U32(v,a); }
static bool Advance(MIPSState *mips, IRBlockState &block, Result &result, u32 pc,u32 word,bool wasDelay) {
    ++totalNativeInstructions;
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


def compiler_files(root):
    from xmb_build import GIT,git
    root=Path(root)
    bundled=Path(__file__).resolve().parent/'third_party/allegrex-compiler'
    if root.resolve()==bundled.resolve():
        provenance=json.loads((root/'upstream.json').read_text())
        if provenance['revision']!=DONOR_REVISION:raise ValueError('Wrong bundled compiler revision')
        expected=provenance['files']
    else:
        if git(root,'rev-parse','HEAD') != DONOR_REVISION: raise ValueError('Wrong compiler donor revision')
        expected={name:hashlib.sha256(subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+name],
            creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))).hexdigest()
            for name in ('recomp/allegrex.py','recomp/emitc.py','LICENSE')}
    files=[]
    for name in ['recomp/allegrex.py','recomp/emitc.py','LICENSE']:
        checked(root/name,expected[name]);files.append(pin(root/name))
    return files


def donor(root):
    files=compiler_files(root)
    for name in ['allegrex','emitc']:
        spec=importlib.util.spec_from_file_location(name,root/('recomp/'+name+'.py'))
        module=importlib.util.module_from_spec(spec);sys.modules[name]=module;spec.loader.exec_module(module)
    # The pinned decoder omits the two VFPU likely forms. Updating its metadata
    # also fixes decode references already imported by emitc, without editing
    # checksum-pinned donor files. Reserved VFPU branch selectors stay guarded.
    sys.modules['allegrex'].LIKELY.update(('bvfl','bvtl'))
    return sys.modules['allegrex'],sys.modules['emitc'],files


def branch_condition(instruction,decoder,emitter):
    if instruction.op in ('bvf','bvt','bvfl','bvtl'):
        cc=(instruction.word>>18)&7
        if cc>=6:raise ValueError('Reserved VFPU branch condition selector')
        bit=f'((mips->vfpuCtrl[VFPU_CTRL_CC] >> {cc}) & 1u)'
        return bit if instruction.op.startswith('bvt') else '!'+bit
    condition=emitter.branch_cond(instruction).replace('c->','mips->') if instruction.flow==decoder.BRANCH else 'true'
    if 'RT_' in condition:raise ValueError('Unadapted branch helper')
    return condition


def selection(profile_path,discovery_path,limit,excluded=(),scope='navigation',module_capture=None,reached_blocks=False):
    p=json.loads(profile_path.read_bytes());d=json.loads(discovery_path.read_bytes())
    if p.get('schema')=='psprecomp.game-route.v1':
        if p.get('status')!='captured' or scope!='whole' or not reached_blocks or excluded:
            raise ValueError('Game AOT requires a complete whole-route reached-block capture')
        from xmb_route_profile import validate_profile
        validate_profile(p['profiles'][-1],True)
        hits=dict(p['profiles'][-1]['pcs']);targets=[]
        modules=[]
        for item in p['module_captures']:
            m=item['module'];data=checked(Path(item['file']['path']),item['file']['sha256']).read_bytes()
            if len(data)!=m['size'] or m['address']&3 or any(old['name']==m['name'] for old in modules):
                raise ValueError('Incomplete, unaligned or duplicate game module capture')
            modules.append(m);addresses=set()
            for pc in hits:
                if m['address']<=pc and pc+4<=m['address']+m['size']:
                    addresses.add(pc)
                    if pc+8<=m['address']+m['size']:addresses.add(pc+4)
            spans=[]
            for pc in sorted(addresses):
                if spans and pc==spans[-1][0]+spans[-1][1] and spans[-1][1]<1024:spans[-1][1]+=4
                else:spans.append([pc,4])
            for pc,size in spans:
                if pc+size+4<=m['address']+m['size']:size+=4
                offset=pc-m['address'];count=sum(hits.get(a,0) for a in range(pc,pc+size,4))
                targets.append(dict(address=pc,size=size,name='reached_block_'+format(pc,'08x'),
                    module=m['name'],module_info=m,instructions=count,entry_hits=hits.get(pc,0),
                    instruction_share=count/p['profiles'][-1]['instructions'],origin='reached_pc_block',
                    words=list(struct.unpack('<'+'I'*(size//4),data[offset:offset+size]))))
        if not targets or len(targets)>32768:raise ValueError('Empty or excessive game AOT batch')
        return max(modules,key=lambda m:m['size']),targets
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
    if scope not in ('navigation','whole'):raise ValueError('Invalid coverage scope')
    for f in p['post14s_ranking' if scope=='navigation' else 'ranking']['functions']:
        if f['module']!='scePaf_Module':continue
        offset=f['address']-module['address']
        if not 0<=offset<module['size'] or f['size']%4 or not 4<=f['size']<=8192 or offset+f['size']>len(raw):continue
        targets.append(dict(f,words=list(struct.unpack('<'+'I'*(f['size']//4),raw[offset:offset+f['size']]))))
        if len(targets)==limit:break
    if len(targets)!=limit:raise ValueError('Incomplete reached compilation selection')
    if not set(excluded).issubset({t['address'] for t in targets}):raise ValueError('Excluded function absent from reached selection')
    blocked={pc for t in targets if t['address'] in excluded for pc in range(t['address'],t['address']+t['size'],4)}
    targets=[t for t in targets if t['address'] not in excluded]
    if not targets:raise ValueError('No selected CPU work remains')
    if module_capture is not None:
        capture=json.loads(module_capture.read_bytes())
        if scope!='whole' or capture.get('schema')!='psprecomp.xmb-route-profile.v1' or capture.get('status')!='captured':
            raise ValueError('Additional code requires a captured whole-route inventory')
        modules={}
        for item in capture['module_captures']:
            m=item['module'];data=checked(Path(item['file']['path']),item['file']['sha256']).read_bytes()
            if len(data)!=m['size'] or m['name'] in modules:raise ValueError('Invalid or duplicated module capture')
            modules[m['name']]=(m,data)
        for f in p['ranking']['functions']:
            if f['module']==module['name'] or f['module'] not in modules:continue
            m,data=modules[f['module']];offset=f['address']-m['address']
            if not 0<=offset<m['size'] or f['size']%4 or not 4<=f['size']<=8192 or offset+f['size']>len(data):continue
            targets.append(dict(f,module_info=m,words=list(struct.unpack('<'+'I'*(f['size']//4),data[offset:offset+f['size']]))))
        if reached_blocks:
            # Symbols are incomplete in VSH. Compile reached code, rather than
            # making symbol recovery a prerequisite for otherwise captured PCs.
            covered={pc for t in targets for pc in range(t['address'],t['address']+4*len(t['words']),4)}
            hits=dict(p['profiles'][-1]['pcs'])
            for m,data in modules.values():
                addresses=set()
                for pc,n in p['profiles'][-1]['pcs']:
                    if pc not in covered and pc not in blocked and m['address']<=pc<m['address']+m['size']:
                        addresses.add(pc)
                        # Capture real delay words too, even if a likely branch
                        # did not execute that delay in the recorded route.
                        if pc+4 not in blocked and pc+4<m['address']+m['size']:addresses.add(pc+4)
                spans=[]
                for pc in sorted(addresses):
                    if spans and pc==spans[-1][0]+spans[-1][1] and spans[-1][1]<1024:spans[-1][1]+=4
                    else:spans.append([pc,4])
                for pc,size in spans:
                    if pc+size not in blocked and pc+size<m['address']+m['size']:size+=4
                    offset=pc-m['address'];count=sum(hits.get(a,0) for a in range(pc,pc+size,4))
                    targets.append({'address':pc,'size':size,'name':'reached_block_'+format(pc,'08x'),
                        'module':m['name'],'module_info':m,'instructions':count,'entry_hits':hits.get(pc,0),
                        'instruction_share':count/p['profiles'][-1]['instructions'],'origin':'reached_pc_block',
                        'words':list(struct.unpack('<'+'I'*(size//4),data[offset:offset+size]))})
    elif reached_blocks:raise ValueError('Reached blocks require complete module captures')
    return module,targets


FLOAT_RESULTS={'add.s':'Add','sub.s':'Sub','mul.s':'Mul','div.s':'Div','sqrt.s':'Sqrt'}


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
    # The host must not choose the sign or the operand of a NaN result: PspllrFloat.h has the PSP's rule.
    if i.op in FLOAT_RESULTS:
        operands=f'mips->f[{i.fs}]'+('' if i.op=='sqrt.s' else f', mips->f[{i.ft}]')
        body=f'mips->f[{i.fd}] = PspllrFloat::{FLOAT_RESULTS[i.op]}({operands});'
    if i.op=='abs.s':body=f'mips->fi[{i.fd}] = mips->fi[{i.fs}] & 0x7fffffffu;'
    if i.op=='neg.s':body=f'mips->fi[{i.fd}] = mips->fi[{i.fs}] ^ 0x80000000u;'
    if i.op=='div.s':
        body=(f'mips->fcr31 &= ~FCR31_CAUSE_DIV_BY_ZERO;\n'
            f'if (mips->f[{i.ft}]==0.0f && mips->f[{i.fs}]!=0.0f && std::isfinite(mips->f[{i.fs}])) {{\n'
            'mips->fcr31 |= FCR31_CAUSE_DIV_BY_ZERO;\n'
            'if (!(mips->fcr31 & FCR31_ENABLE_DIV_BY_ZERO)) mips->fcr31 |= FCR31_FLAG_DIV_BY_ZERO;\n}\n'+body)
    body=body.replace('isnan(','std::isnan(')
    if 'rt_' in body:raise ValueError('Unadapted compiler helper '+i.op)
    if i.op in ('lw','lh','lhu','lb','lbu') and i.rt==0:
        size=4 if i.op=='lw' else 2 if i.op in ('lh','lhu') else 1
        body=f'(void)mips->space->ReadUnchecked_U{size*8}(dataAddress);'
    return body


SCALAR_RUNTIME = r'''
static void HiLo(MIPSState *m,u64 value) { m->lo=(u32)value; m->hi=(u32)(value>>32); }
static u32 Rotate(u32 value,u32 shift) {
    shift&=31; return shift ? (value>>shift)|(value<<(32-shift)) : value;
}
static u32 LeadingZeroes(u32 value) {
    u32 n=0; for (u32 mask=0x80000000u; mask && !(value&mask);mask>>=1) ++n;
    return n;
}
static u32 ReverseBits(u32 value) {
    u32 result=0; for (int n=0;n<32;++n) { result=(result<<1)|(value&1); value>>=1; }
    return result;
}
static void Divide(MIPSState *m,u32 x,u32 y) {
    const s32 a=(s32)x,b=(s32)y;
    if (x==0x80000000u && b==-1) { m->lo=0x80000000u; m->hi=0; }
    else if (b) { m->lo=(u32)(a/b); m->hi=(u32)(a%b); }
    else { m->lo=a<0 ? 1u : 0xffffffffu; m->hi=x; }
}
static void DivideUnsigned(MIPSState *m,u32 a,u32 b) {
    // Preserve the pinned core's documented Allegrex zero-divisor behavior.
    m->lo=b ? a/b : a<=0xffffu ? 0xffffu : 0xffffffffu; m->hi=b ? a%b : a;
}
'''

STATE_QUERY = r'''
static void NativeXmbCpuState(DebuggerRequest &req) {
    if (!Core_IsStepping()) return req.Fail("Pause before reading CPU state");
    Core_RunOnCPUThread([&] {
        auto &j=req.Respond(); const auto *m=currentMIPS;
        j.writeUint("fcr31",m->fcr31); j.writeUint("fpcond",m->fpcond);
        j.writeUint("lo",m->lo); j.writeUint("hi",m->hi); j.writeUint("nextPC",m->nextPC);
        j.writeInt("downcount",m->downcount); j.writeInt("llBit",m->llBit);
        j.writeBool("inDelaySlot",m->inDelaySlot);
        j.pushArray("vfpuControl"); for (u32 v:m->vfpuCtrl) j.writeUint(v); j.pop();
        j.pushArray("cop0"); for (u32 v:m->cop0) j.writeUint(v); j.pop();
        j.pushArray("cop0Control"); for (u32 v:m->cop0Control) j.writeUint(v); j.pop();
        // Read RAM without a renderer readback, cache flush or guest mutation.
        const u32 size=Memory::g_MemorySize; j.writeUint("ramBytes",size);
        j.pushArray("ramPages");
        for (u32 offset=0;offset<size;offset+=4096) {
            sha256_context c; sha256_starts(&c);
            sha256_update(&c,m->space->GetPointerUnchecked(0x08000000u+offset),std::min(4096u,size-offset));
            u8 hash[32]; sha256_finish(&c,hash); std::string hex;
            const char *digits="0123456789abcdef";
            for (u8 v:hash) { hex+=digits[v>>4]; hex+=digits[v&15]; }
            j.writeString(hex);
        }
        j.pop();
    });
}
'''


def extended_expression(i,emitter):
    """Native scalar arithmetic using the pinned core's boundary behavior."""
    r=lambda n:f'mips->r[{n}]'
    put=lambda value:'' if i.rd==0 else f'{r(i.rd)}={value};'
    if i.op in ('mult','multu','madd','maddu','msub','msubu'):
        signed=i.op in ('mult','madd','msub')
        product=f'(u64)((s64)(s32){r(i.rs)}*(s64)(s32){r(i.rt)})' if signed else f'(u64){r(i.rs)}*(u64){r(i.rt)}'
        if i.op not in ('mult','multu'):
            product=f'((u64)mips->lo|((u64)mips->hi<<32))'+('-' if i.op.startswith('msub') else '+')+'('+product+')'
        return 'HiLo(mips,'+product+');'
    if i.op in ('div','divu'):return ('Divide' if i.op=='div' else 'DivideUnsigned')+f'(mips,{r(i.rs)},{r(i.rt)});'
    if i.op in ('clz','clo'):return put('LeadingZeroes('+('~' if i.op=='clo' else '')+r(i.rs)+')')
    if i.op in ('rotr','rotrv'):return put(f'Rotate({r(i.rt)},'+(str(i.sa) if i.op=='rotr' else r(i.rs))+')')
    if i.op=='wsbw':return put(f'(({r(i.rt)}&0xffu)<<24)|(({r(i.rt)}&0xff00u)<<8)|(({r(i.rt)}>>8)&0xff00u)|({r(i.rt)}>>24)')
    if i.op=='bitrev':return put('ReverseBits('+r(i.rt)+')')
    return expression(i,emitter)


def render(root,profile_path,discovery_path,donor_root,limit=35,fault_pc=None,fault_kind='register',reference=False,excluded=(),control_witness=True,predecode=True,word_stores=True,scope='navigation',module_capture=None,reached_blocks=False,scalar_jobs=False,*,block_jobs=False,targets_override=None,guest_only=False):
    if not 1<=limit<=2048 or fault_kind not in ('register','store') or (reference and fault_pc is not None):
        raise ValueError('Invalid bounded AOT selection')
    if scalar_jobs and (scope!='whole' or not predecode or reference or fault_pc is not None):
        raise ValueError('Scalar jobs require the normal predecoded whole-route native selection')
    if block_jobs and (scalar_jobs or not guest_only or scope!='whole' or not predecode or reference or fault_pc is not None):
        raise ValueError('Block jobs replace scalar jobs in the normal predecoded guest-only generation')
    decoder,emitter,_=donor(donor_root)
    module,targets=(targets_override if targets_override is not None else
        selection(profile_path,discovery_path,limit,excluded,scope,module_capture,reached_blocks))
    pruned=reference and module_capture is not None
    generated=RUNTIME;addresses=set();unsupported=[];groups=[];indexed_words=[];scalar_parts=[]
    if scope=='whole':generated+=SCALAR_RUNTIME
    if scalar_jobs:
        import pspllr_scalar_jobs
        generated+=pspllr_scalar_jobs.RUNTIME
    builder=None
    if block_jobs:
        import pspllr_block_jobs
        generated=replace_once(generated,'#include "Core/Config.h"','#include "Core/Config.h"'+pspllr_block_jobs.INCLUDES)
        entries=set().union(*(pspllr_block_jobs.branch_targets(t['words'],t['address']) for t in targets))
        builder=pspllr_block_jobs.Builder(entries,decoder)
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
        if builder:generated+=pspllr_block_jobs.RUNTIME
    # Whole programs reach hundreds of megabytes: join pieces once instead of
    # copying the accumulated source for every group or address.
    bodies=[]
    for group,target in enumerate(targets):
        statements=[];scalar_items=[];job_items=[]
        for index,w in enumerate(target['words']):
            pc=target['address']+4*index;i=decoder.decode(w,pc)
            if pc in addresses:continue
            condition=None
            try:
                if i.has_delay_slot:
                    if index+1>=len(target['words']) or decoder.decode(target['words'][index+1],pc+4).has_delay_slot:
                        raise ValueError('Control delay outside captured extent')
                    body=''
                    condition=branch_condition(i,decoder,emitter)
                else:body=(extended_expression if scope=='whole' else expression)(i,emitter)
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
            statements.append((pc,statement));addresses.add(pc)
            if scalar_jobs:
                scalar_items.append(dict(pc=pc,word=w,slot=len(indexed_words),op=i.op,body=body))
            if builder:job_items.append(pspllr_block_jobs.Item(pc,w,len(indexed_words),i,body,condition))
            indexed_words.append(w)
        if not statements:continue
        if builder:builder.group(job_items)
        if scalar_jobs:
            positions={pc:index for index,(pc,_) in enumerate(statements)}
            for part in pspllr_scalar_jobs.chunks(scalar_items):
                number=len(scalar_parts);scalar_parts.append(part)
                first=positions[part[0]['pc']];last=positions[part[-1]['pc']]
                next_pc=statements[last+1][0] if last+1<len(statements) else None
                pc,statement=statements[first]
                marker=f' L_{pc:x}: {{\n'
                statement=replace_once(statement,marker,marker+pspllr_scalar_jobs.emit(part,number,next_pc))
                statements[first]=(pc,statement)
        # A missing/uncompiled instruction must return to the existing interpreter,
        # not fall through to the next supported label and omit its effects.
        function=f'static Result Group{group}(MIPSState *mips,IRBlockState &block,bool checks) {{\nResult result;\nswitch(mips->pc) {{\n'
        for pc,_ in statements:function+=f'case {pc}u: goto L_{pc:x};\n'
        function+='default:return result;\n}\n'
        for j,(pc,statement) in enumerate(statements):
            function+=statement
            if j+1==len(statements) or statements[j+1][0]!=pc+4:function+='return result;\n'
        function+='return result;\n}\n'
        if not pruned:bodies.append(function)
        groups.append((group,[pc for pc,_ in statements]))
    if fault_pc is not None and fault_pc not in addresses:raise ValueError('Fault PC is not compiled')
    if predecode and not pruned:
        metadata=f'static int cycleCache[{len(indexed_words)}];\nstatic bool linearCache[{len(indexed_words)}];\nstatic bool metadataReady=false;\n'
        if scalar_parts:
            metadata+=f'static int scalarCycles[{len(scalar_parts)}];\nstatic bool scalarLinear[{len(scalar_parts)}];\n'
        metadata+='static void PrepareMetadata() {\nstatic const u32 words[]={'+','.join(str(w)+'u' for w in indexed_words)+'};\n'
        metadata+=f'for (int i=0;i<{len(indexed_words)};++i) {{\n'
        metadata+='cycleCache[i]=MIPSGetInstructionCycleEstimate(MIPSOpcode(words[i]));\n'
        metadata+='linearCache[i]=GetIRBlockEnd(MIPSOpcode(words[i]))==IRBlockEnd::NONE;\n}\n'
        for number,part in enumerate(scalar_parts):
            metadata+=f'scalarCycles[{number}]='+'+'.join(f'cycleCache[{x["slot"]}]' for x in part)+';\n'
            metadata+=f'scalarLinear[{number}]='+'&&'.join(f'linearCache[{x["slot"]}]' for x in part)+';\n'
        if builder:
            storage,prepare=builder.metadata(len(indexed_words))
            metadata=storage+metadata+prepare
        metadata+='metadataReady=true;\n}\n'
        generated=replace_once(generated,'// NATIVE_METADATA_CACHE',metadata)
    generated+=''.join(bodies)
    generated+='static Result Run(MIPSState *mips,IRBlockState &block,bool checks) {\n'
    if reference:generated+='return {}; // Build-selected original interpreter counterpart.\n'
    if not pruned:
        generated+='if (mips->IsMediaEngine()) return {};\n'
        if predecode:generated+='if (!metadataReady) PrepareMetadata();\n'
        generated+='switch(mips->pc) {\n'
        generated+=''.join(''.join(f'case {pc}u:\n' for pc in pcs)+f'return Group{group}(mips,block,checks);\n'
                           for group,pcs in groups)
        generated+='default:return {};\n}\n'
    generated+='}\n'
    generated+='void Observe(MIPSState *mips,u32 pc,u32 word) {\nif (!observing || mips->IsMediaEngine()) return;\nswitch(pc) {\n'
    generated+=''.join(f'case {pc}u:\n' for pc in sorted(addresses))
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
    summary={'module':module,'functions':len(groups),'compiled_instructions':len(addresses),
                  'unsupported':unsupported,'selected_function_addresses':[t['address'] for t in targets],
                  'excluded_function_addresses':sorted(set(excluded))}
    if reached_blocks:summary['reached_pc_blocks']=sum(t.get('origin')=='reached_pc_block' for t in targets)
    if scalar_jobs:summary['scalar_jobs']=len(scalar_parts)
    if builder:summary['block_jobs']=builder
    if guest_only:
        return generated.encode(),summary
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
    if scope=='whole':
        query='#include "Common/Crypto/sha256.h"\n'+query+STATE_QUERY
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
    if scope=='whole':
        text=replace_once(text,'\tmap["native.xmb.witness.start"] = &NativeXmbWitnessStart;',
            '\tmap["native.xmb.cpu.state"] = &NativeXmbCpuState;\n\tmap["native.xmb.witness.start"] = &NativeXmbWitnessStart;')
    files[name]=text.encode()
    return files,summary


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['source-root','compiler-donor']:p.add_argument('--'+name,type=Path,required=True)
    for name in ['profile','discovery','output','restore-overlay','module-capture']:p.add_argument('--'+name,type=Path)
    p.add_argument('--functions',type=int,default=35)
    p.add_argument('--scope',choices=['navigation','whole'],default='navigation',help='Whole-route ranking plus reached scalar arithmetic extensions')
    p.add_argument('--reached-blocks',action='store_true',help='Also compile observed PCs missing from the symbol inventory')
    p.add_argument('--fault-pc',type=lambda x:int(x,0));p.add_argument('--fault-kind',choices=['register','store'],default='register')
    p.add_argument('--reference',action='store_true',help='Build the all-interpreted comparable observer')
    p.add_argument('--exclude-function',type=lambda x:int(x,0),action='append',default=[],help='Keep an explicitly unqualified routine interpreted')
    args=p.parse_args()
    from xmb_build import git,validate_source
    root=args.source_root.resolve(strict=True)
    if args.restore_overlay:
        r=json.loads(args.restore_overlay.read_bytes())
        files,_=render(root,Path(r['profile']['path']),Path(r['discovery']['path']),args.compiler_donor,r['function_limit'],r['fault_pc'],r['fault_kind'],r['reference'],r['excluded'],r.get('control_witness',False),r.get('predecode',False),r.get('word_stores',False),r.get('scope','navigation'),Path(r['module_capture']['path']) if r.get('module_capture') else None,r.get('reached_blocks',False))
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
    files,summary=render(root,args.profile,args.discovery,args.compiler_donor,args.functions,args.fault_pc,args.fault_kind,args.reference,args.exclude_function,scope=args.scope,module_capture=args.module_capture,reached_blocks=args.reached_blocks)
    _,_,donor_files=donor(args.compiler_donor)
    out.mkdir(parents=True);(out/'generator.py').write_bytes(Path(__file__).read_bytes())
    for n,data in files.items():
        dest=out/n;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(data);(root/n).write_bytes(data)
    r={'schema':'psprecomp.xmb-aot-overlay.v1','generator':pin(out/'generator.py'),
       'profile':pin(args.profile),'discovery':pin(args.discovery),'module_capture':pin(args.module_capture) if args.module_capture else None,'compiler_donor':str(args.compiler_donor.resolve()),
       'compiler_sources':donor_files,'function_limit':args.functions,'fault_pc':args.fault_pc,'fault_kind':args.fault_kind,'reference':args.reference,'excluded':args.exclude_function,'control_witness':True,'predecode':True,'word_stores':True,'scope':args.scope,'reached_blocks':args.reached_blocks,
       'injected_wrong_return':args.fault_pc is not None and args.fault_kind=='register',
       'injected_wrong_store':args.fault_pc is not None and args.fault_kind=='store','summary':summary,
       'files':[pin(out/n) for n in files]}
    write(out/'receipt.json',r);print(json.dumps({'functions':summary['functions'],'instructions':summary['compiled_instructions'],'unsupported':len(summary['unsupported'])}));return 0


if __name__=='__main__':raise SystemExit(main())
