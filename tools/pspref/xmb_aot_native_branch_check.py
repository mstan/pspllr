#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Qualify actual AOT groups and adopted branch/block/cycle processing.

Uses extracted adopted implementation and metadata, not a hardware clock oracle.
Original and native execution are compared at the same instruction/block seams.
"""
import argparse,hashlib,json,re,subprocess,sys
from pathlib import Path
from unittest.mock import patch
import xmb_aot
from xmb_aot_branch_check import body
from xmb_foundation import pin,write


def scaffold(root):
    tables=(root/'Core/MIPS/MIPSTables.cpp').read_text(encoding='utf-8')
    interpreter=(root/'Core/MIPS/Interpreter.cpp').read_text(encoding='utf-8')
    header=(root/'Core/MIPS/MIPSTables.h').read_text(encoding='utf-8')
    flags=header[header.index('#define CONDTYPE_MASK'):header.index('#ifndef CDECL')]
    flags+='\n'+body(header,'struct MIPSInfo {')+';\n'
    props={}
    for name in ['bvf','bvt','bvfl','bvtl','addiu','sw']:
        line=next(l for l in tables.splitlines() if 'INSTR("'+name+'"' in l)
        # The table's trailing comma is outside the INSTR initializer.
        props[name]=line.strip().rstrip(',').rsplit(',',1)[1].strip().rstrip(')')
    ir_constants=(root/'Core/MIPS/IR/IRInst.h').read_text(encoding='utf-8')
    definitions='\n'.join(next(l for l in ir_constants.splitlines() if re.search(r'\b'+name+r'\s*=',l))
        for name in ['IR_CONTINUE_BRANCHES','IR_MAX_CONTINUED_INSTRUCTIONS','IR_MAX_CONTINUED_BRANCHES'])
    head=r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using u8=uint8_t;using u16=uint16_t;using u32=uint32_t;using u64=uint64_t;using s16=int16_t;using s32=int32_t;
struct MIPSOpcode { u32 encoding; MIPSOpcode(u32 v):encoding(v){} operator u32() const {return encoding;} };
constexpr int VFPU_CTRL_SPREFIX=0,VFPU_CTRL_TPREFIX=1,VFPU_CTRL_DPREFIX=2,VFPU_CTRL_CC=3,MIPS_REG_ZERO=0;
constexpr u32 DATA=0x08810004u;
struct Space {
 u32 entry=0,word=0,slot=0,data[4]{0x11111111,0x22222222,0x33333333,0x44444444};u8 *backing=nullptr;
 bool IsValidAddress(u32 a) const {a&=0x3fffffffu;return a>=0x08000000u && a<0x0a000000u;}
 bool IsValid4AlignedAddress(u32 a) const {return !(a&3) && IsValidAddress(a) && IsValidAddress(a+3);}
 u8 ReadUnchecked_U8(u32 a) const {
  if(backing)return backing[(a&0x3fffffffu)-0x08000000u];
  u32 aligned=a&~3u,v=aligned==entry?word:aligned==entry+4?slot:aligned>=DATA-4&&aligned<DATA+12?data[(aligned-(DATA-4))/4]:0;
  return (v>>((a&3)*8))&255;
 }
 u16 ReadUnchecked_U16(u32 a) const {return ReadUnchecked_U8(a)|(ReadUnchecked_U8(a+1)<<8);}
 u32 ReadUnchecked_U32(u32 a) const {return ReadUnchecked_U16(a)|(u32(ReadUnchecked_U16(a+2))<<16);}
 void WriteUnchecked_U8(u8 v,u32 a) {
  if(backing){backing[(a&0x3fffffffu)-0x08000000u]=v;return;}
  if(a<DATA-4||a>=DATA+12)std::abort();u32 &w=data[(a-(DATA-4))/4];u32 shift=(a&3)*8;w=(w&~(255u<<shift))|(u32(v)<<shift);
 }
 void WriteUnchecked_U16(u16 v,u32 a){WriteUnchecked_U8(v,a);WriteUnchecked_U8(v>>8,a+1);}
 void WriteUnchecked_U32(u32 v,u32 a){WriteUnchecked_U16(v,a);WriteUnchecked_U16(v>>16,a+2);}
};
struct MIPSState {
 u32 r[32]{},vfpuCtrl[16]{},pc=0,nextPC=0,lo=0,hi=0;int downcount=0,llBit=0;bool inDelaySlot=false,me=false;Space *space=nullptr;
 bool IsMediaEngine() const {return me;}
};
static Space *active=nullptr;
namespace Memory {static bool IsValidRange(u32 a,u32 n){return active->IsValidAddress(a)&&active->IsValidAddress(a+n-1);} static MIPSOpcode Read_Instruction(u32 a){return MIPSOpcode(active->ReadUnchecked_U32(a));}}
namespace ExecExceptionType {constexpr int JUMP=1;}
static void Core_ExecException(u32,u32,int){std::abort();}
#define PC (mips->pc)
#define _SIMM16_SHL2 ((u32)(s32)(s16)(op & 0xFFFF) << 2)
'''+flags+r'''
struct MIPSInstruction {MIPSInfo flags;};
static const MIPSInstruction *MIPSGetInstruction(MIPSOpcode op) {
 static const MIPSInstruction branch[]={BRANCHES};
 static const MIPSInstruction scalar{MIPSInfo(0)};
 static const MIPSInstruction jump{MIPSInfo(IS_JUMP|DELAYSLOT)};
 static const MIPSInstruction cond{MIPSInfo(IS_CONDBRANCH|DELAYSLOT)};
 u32 major=op.encoding>>26;
 if(major==18 && ((op.encoding>>21)&31)==8)return &branch[(op.encoding>>16)&3];
 if(major==2||major==3||(major==0&&((op.encoding&63)==8||(op.encoding&63)==9)))return &jump;
 if(major==1||(major>=4&&major<=7)||(major>=20&&major<=23))return &cond;
 return &scalar;
}
static MIPSInfo MIPSGetInfo(MIPSOpcode op){return MIPSGetInstruction(op)->flags;}
static int MIPSGetInstructionCycleEstimate(MIPSOpcode op){return MIPSGetInfo(op).cycles;}
#define MIPS_CALL_REPLACEMENT_OP 0x6A000000
#define MIPS_REPLACEMENT_INDEX_MASK 0x00FFFFFF
constexpr int REPFLAG_DISABLED=1,REPFLAG_HOOKENTER=2,REPFLAG_HOOKEXIT=4;
struct ReplacementTableEntry {void *replaceFunc;int flags;};
static const ReplacementTableEntry *GetReplacementFunc(u32){return nullptr;}
'''.replace('BRANCHES',','.join('{MIPSInfo('+props[name]+')}' for name in ['bvf','bvt','bvfl','bvtl']))
    head+='\n'+definitions+'\n'
    for name in ['enum class IRBlockEnd {','static inline IRBlockEnd GetIRBlockEnd(',
                 'static inline bool IsContinuableBranch(','static inline bool MayHavePrefix(',
                 'struct IRBlockState {','static MIPSOpcode ReadDelaySlot(','static inline bool StepIRBlock(']:
        head+=body(tables,name)+(';' if name.startswith(('enum','struct')) else '')+'\n'
    for name in ['static inline void DelayBranchTo(','static inline void SkipLikely(','void Int_VBranch(']:
        head+=body(interpreter,name)+'\n'
    head+=r'''
constexpr int CORE_RUNNING_CPU=0;static int coreState=0;static bool stopExec=false;
struct Breakpoints {bool HasMemChecks() const {return false;}u32 GetRegBreakpointMask() const {return 0;}};static Breakpoints g_breakpoints;
static bool CheckExecBreakpoints(const MIPSState*,u32){return stopExec;}
static bool CheckMemBreakpoints(const MIPSState*,const MIPSInstruction*,MIPSOpcode){return false;}
static bool CheckRegBreakpoints(const MIPSState*,const MIPSInstruction*,MIPSOpcode,u32){return false;}
namespace NativeXmbProfile {static bool enabled=true;static u64 calls=0;static void Instruction(MIPSState*,u32,u32){++calls;}}
'''
    return head


def generated(targets,cached,root,compiler_donor):
    module=dict(name='authored',address=0x08804000,size=0x10000)
    with patch.object(xmb_aot,'selection',return_value=(module,targets)):
        files,summary=xmb_aot.render(root,None,None,compiler_donor,limit=1,scope='whole',predecode=cached)
    text=files[xmb_aot.HEADER].decode()
    cpp='struct Result {bool executed=false,ended=false,stopped=false;};\nu64 instructions=0,unsupportedData=0,codeMisses=0;bool observing=false;\n'
    for name in ['Before','Data','W8','W16','W32','Advance','Branch','Lwl','Lwr','Swl','Swr']:
        match=re.search(r'static (?:bool|void|u32) '+name+r'\(',text)
        cpp+=body(text,match.group(0))+'\n'
    if cached:
        start=text.index('static int cycleCache[');at=text.index('static void PrepareMetadata(',start)
        cpp+=text[start:at]+body(text,'static void PrepareMetadata(')+'\n'
    for match in re.finditer(r'static Result Group\d+\(',text):cpp+=body(text,match.group(0))+'\n'
    cpp+=body(text,'static Result Run(')+'\n'
    return cpp,summary


def run(args):
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    reference_files=['Core/MIPS/MIPSTables.cpp','Core/MIPS/Interpreter.cpp','Core/MIPS/MIPSTables.h','Core/MIPS/IR/IRInst.h']
    inputs={name:pin(args.source_root/name) for name in reference_files}
    targets=[];cases=[]
    for kind in range(4):
      for cc in range(8):
       for slot in [0x24420001,0xac820000]:
        for imm in [-1,0,1,2]:
         pc=0x08804000+len(cases)*0x40
         word=(18<<26)|(8<<21)|(cc<<18)|(kind<<16)|(imm&65535)
         targets.append(dict(address=pc,size=12,name='authored',words=[word,slot,0]));cases.append((pc,word,slot,cc))
    nested_pc=0x0880f000
    targets.append(dict(address=nested_pc,size=12,name='nested',words=[0x49010001,0x10000000,0]))
    source=scaffold(args.source_root)
    for ns,cached in [('Full',False),('Cached',True)]:
        code,summary=generated(targets,cached,args.source_root,args.compiler_donor)
        assert sum(x['op'] in ['bvf','bvt','bvfl','bvtl'] for x in summary['unsupported'])==65
        assert any(x['pc']==nested_pc and x['reason']=='Control delay outside captured extent' for x in summary['unsupported'])
        source+='namespace '+ns+'{\n'+code+'}\n'
    rows=','.join('{'+f'{pc}u,{w}u,{s}u,{cc}'+'}' for pc,w,s,cc in cases)
    source+=r'''
struct Case{u32 pc,word,slot,cc;};static const Case cases[]={ROWS};
static bool equal(const MIPSState&a,const MIPSState&b,const IRBlockState&x,const IRBlockState&y){
 return !std::memcmp(a.r,b.r,sizeof(a.r))&&!std::memcmp(a.vfpuCtrl,b.vfpuCtrl,sizeof(a.vfpuCtrl))&&a.pc==b.pc&&a.nextPC==b.nextPC&&a.downcount==b.downcount&&a.inDelaySlot==b.inDelaySlot&&a.lo==b.lo&&a.hi==b.hi&&a.llBit==b.llBit&&
 x.numInstructions==y.numInstructions&&x.continuedBranches==y.continuedBranches&&x.endAfterNext==y.endAfterNext&&x.continueAfterNext==y.continueAfterNext&&x.skipNext==y.skipNext;
}
int main(){unsigned count=0,guards=0,barriers=0;u32 vals[]={0,0x89abcdefu,0xffffffffu};int downs[]={0,2,16};
 for(const auto &c:cases)for(int cached=0;cached<2;++cached){
  if(c.cc>=6){Space s;s.entry=c.pc;s.word=c.word;s.slot=c.slot;MIPSState m;m.pc=c.pc;m.space=&s;active=&s;IRBlockState b;
   if(cached){auto r=Cached::Run(&m,b,false);if(r.executed||m.pc!=c.pc)return 1;}else{auto r=Full::Run(&m,b,false);if(r.executed||m.pc!=c.pc)return 1;}++guards;continue;}
  for(int guard=0;guard<5;++guard){Space s;s.entry=c.pc;s.word=c.word;s.slot=c.slot;MIPSState m;m.pc=c.pc;m.space=&s;m.downcount=7;
   if(guard==0)s.word^=1;if(guard==1)s.slot^=4;if(guard==2)m.inDelaySlot=true;if(guard==3)m.me=true;stopExec=guard==4;
   active=&s;IRBlockState b;bool executed,stopped;
   if(cached){auto r=Cached::Run(&m,b,guard==4);executed=r.executed;stopped=r.stopped;}else{auto r=Full::Run(&m,b,guard==4);executed=r.executed;stopped=r.stopped;}
   stopExec=false;if(executed||stopped!=(guard==4)||m.pc!=c.pc||m.downcount!=7||b.numInstructions)return 4;++barriers;
  }
  for(u32 cc=0;cc<64;++cc)for(u32 v:vals)for(int down:downs)for(int prefix=0;prefix<2;++prefix){
   Space a;a.entry=c.pc;a.word=c.word;a.slot=c.slot;Space b=a;MIPSState ref,native;ref.pc=c.pc;ref.r[2]=v;ref.r[4]=DATA;ref.vfpuCtrl[0]=ref.vfpuCtrl[1]=0xe4;ref.vfpuCtrl[2]=prefix;ref.vfpuCtrl[3]=cc;ref.downcount=down;ref.lo=0x12345678;ref.hi=0x87654321;ref.llBit=1;
   native=ref;ref.space=&a;native.space=&b;IRBlockState rb,nb;active=&a;
   Int_VBranch(&ref,MIPSOpcode(c.word));ref.downcount-=MIPSGetInstructionCycleEstimate(MIPSOpcode(c.word));bool end=StepIRBlock(rb,&ref,MIPSOpcode(c.word),c.pc);
   unsigned retired=1;
   if(!end){bool wasDelay=ref.inDelaySlot;if(c.slot==0x24420001)++ref.r[2];else a.WriteUnchecked_U32(ref.r[2],DATA);ref.pc+=4;
    ref.downcount-=MIPSGetInstructionCycleEstimate(MIPSOpcode(c.slot));if(ref.inDelaySlot&&wasDelay){ref.pc=ref.nextPC;ref.inDelaySlot=false;}end=StepIRBlock(rb,&ref,MIPSOpcode(c.slot),c.pc+4);++retired;}
   if(!end)return 2;active=&b;NativeXmbProfile::calls=0;
   bool executed,ended,stopped;u64 instructions;
   if(cached){Cached::instructions=0;auto r=Cached::Run(&native,nb,false);executed=r.executed;ended=r.ended;stopped=r.stopped;instructions=Cached::instructions;}
   else{Full::instructions=0;auto r=Full::Run(&native,nb,false);executed=r.executed;ended=r.ended;stopped=r.stopped;instructions=Full::instructions;}
   if(!equal(ref,native,rb,nb)||std::memcmp(a.data,b.data,sizeof(a.data))||!executed||!ended||stopped||instructions!=retired||NativeXmbProfile::calls!=retired){std::printf("bad pc %x word%x cached%d refpc%x nativepc%x cycles%d/%d\n",c.pc,c.word,cached,ref.pc,native.pc,ref.downcount,native.downcount);return 3;}++count;
  }
 }
 for(int cached=0;cached<2;++cached){Space s;s.entry=0x0880f000;s.word=0x49010001;s.slot=0x10000000;MIPSState m;m.pc=s.entry;m.space=&s;active=&s;IRBlockState b;
  if(cached){if(Cached::Run(&m,b,false).executed)return 5;}else{if(Full::Run(&m,b,false).executed)return 5;}++barriers;}
 std::printf("{\"paired_cases\":%u,\"reserved_guards\":%u,\"barrier_checks\":%u,\"mismatches\":0}\n",count,guards,barriers);return 0;
}
'''.replace('ROWS',rows)
    (out/'check.cpp').write_text(source,encoding='utf-8',newline='\n')
    with (out/'build.txt').open('wb') as log:
        subprocess.run([str(args.compiler),'-std=c++17','-O2','-static',str(out/'check.cpp'),'-o',str(out/'check.exe')],stdout=log,stderr=log,check=True,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    result=subprocess.run([str(out/'check.exe')],capture_output=True,text=True,check=True,timeout=30,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    totals=json.loads(result.stdout)
    if totals!={'paired_cases':442368,'reserved_guards':128,'barrier_checks':1922,'mismatches':0}:
        raise ValueError('Unexpected native branch accounting: '+result.stdout)
    if inputs!={name:pin(args.source_root/name) for name in reference_files}:raise ValueError('Reference input changed')
    record=dict(schema='pspllr.native-vfpu-branch-check.v1',status='passed',**totals,
                reference_inputs=inputs,producer=pin(Path(__file__)),
                generator=pin(Path(xmb_aot.__file__)),source=pin(out/'check.cpp'),executable=pin(out/'check.exe'),
                scope='Actual AOT groups and adopted interpreter/block/cycle processing; no hardware clock or reserved-selector behavior claim')
    write(out/'receipt.json',record);print(json.dumps(totals),flush=True)
    return 0


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['source-root','compiler-donor','compiler','output']:parser.add_argument('--'+name,type=Path,required=True)
    return run(parser.parse_args())


if __name__=='__main__':raise SystemExit(main())
