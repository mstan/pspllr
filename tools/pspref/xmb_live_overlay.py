#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compose bounded running-frame diagnostics with an unchanged static CPU batch.

Host observation only. Rendering/readback uses the existing renderer at its
normal CPU/render boundary; there is no guest service or clock substitution.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

from xmb_aot import FILES as AOT_FILES, HEADER as AOT_HEADER
from xmb_foundation import checked, pin, write
from xmb_native_leaf import replace_once

FILES=AOT_FILES+['Core/Screenshot.cpp','headless/Headless.cpp']
HEADER='Core/MIPS/NativeXmbLive.h'

LIVE_HEADER=r'''// PSPRecomp host diagnostics, combined experiment GPL-3.0-only.
// Core rendering/CPU interfaces retain their upstream component terms.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "Common/Data/Encoding/Base64.h"
#include "Core/CoreTiming.h"
#include "Core/HW/Display.h"
#include "Core/HLE/sceCtrl.h"
#include "Core/MIPS/MIPS.h"
#include "Core/Screenshot.h"
#include "GPU/GPUCommon.h"
#include "GPU/Common/FramebufferManagerCommon.h"

namespace NativeXmbLive {
using Clock=std::chrono::steady_clock;
inline u64 Ns() { return (u64)std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }
struct Frame {
    u64 seq=0, hostNs=0, guestUs=0, ticks=0, captureNs=0;
    u32 pc=0, hi=0, lo=0, buttons=0, vblanks=0, flips=0, clockHz=0;
    std::array<u32,32> r{};
};
struct Capture {
    u32 id=0; bool processing=false, done=false;
    u64 frameSeq=0, hostNs=0;
    std::string uri, error;
};
inline std::mutex lock;
inline std::array<Frame,4096> frames;
inline u64 sequence=0;
inline std::atomic<bool> enabled{true};
inline u32 captureId=0;
inline std::shared_ptr<Capture> capture;

// Called only at an existing CPU/render boundary, never from the socket thread.
// A boundary/flip counter is NOT a distinct-content-frame or presentation proof.
inline void FrameEnd() {
    if (!currentMIPS) return;
    const bool record=enabled.load(std::memory_order_relaxed);
    std::shared_ptr<Capture> job;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (capture && !capture->processing && !capture->done) {
            job=capture; job->processing=true;
        }
    }
    if (!record && !job) return;
    Frame f; f.hostNs=Ns(); f.guestUs=(u64)CoreTiming::PeekGlobalTimeUs();
    f.ticks=CoreTiming::GetTicks(currentMIPS); f.clockHz=CoreTiming::GetClockFrequencyHz();
    f.vblanks=__DisplayGetNumVblanks(); f.flips=__DisplayGetFlipCount();
    f.buttons=__CtrlPeekButtons(); f.pc=currentMIPS->pc; f.hi=currentMIPS->hi; f.lo=currentMIPS->lo;
    std::copy_n(currentMIPS->r,32,f.r.begin());
    std::string uri,error;
    if (job) {
        const u64 start=Ns();
        GPUDebugBuffer buf;
        if (!gpu || !gpu->GetCurrentFramebuffer(buf,GPU_DBG_FRAMEBUF_DISPLAY,1)) {
            error="Displayed framebuffer unavailable";
        } else if (buf.GetStride()<480 || buf.GetHeight()<272 || buf.GetStride()>2048 || buf.GetHeight()>2048) {
            error="Displayed framebuffer outside bounded native-resolution capture";
        } else {
            // Convert at full stride, then crop rows explicitly. A native RGBA
            // buffer can be returned without copying by the core converter.
            u32 w=buf.GetStride(),h=buf.GetHeight(); u8 *temporary=nullptr;
            const u8 *pixels=ConvertBufferToScreenshot(buf,true,temporary,w,h);
            if (!pixels) error="Framebuffer conversion failed";
            else {
                std::vector<u8> cropped(480*272*4),png;
                for (u32 y=0;y<272;++y) std::memcpy(cropped.data()+y*480*4,pixels+y*w*4,480*4);
                if (!Save8888RGBAScreenshot(png,cropped.data(),480,272) || png.size()>2*1024*1024)
                    error="Bounded PNG encode failed";
                else uri="data:image/png;base64,"+Base64Encode(png.data(),png.size());
            }
            delete[] temporary;
        }
        f.captureNs=Ns()-start;
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        if (record) { f.seq=++sequence; frames[(sequence-1)%frames.size()]=f; }
        if (job) {
            job->uri=std::move(uri); job->error=std::move(error);
            job->hostNs=f.hostNs; job->frameSeq=f.seq; job->done=true;
        }
    }
}
}
'''

LIVE_QUERY=r'''
static void NativeXmbLiveRead(DebuggerRequest &req) {
    u32 after=0,count=64;
    if (!req.ParamU32("after",&after,false,DebuggerParamType::OPTIONAL) ||
        !req.ParamU32("count",&count,false,DebuggerParamType::OPTIONAL)) return;
    if (count<1 || count>256) return req.Fail("count must be 1..256");
    using namespace NativeXmbLive;
    std::vector<Frame> rows; u64 newest,oldest;
    {
        std::lock_guard<std::mutex> guard(lock);
        newest=sequence; oldest=newest>=frames.size() ? newest-frames.size()+1 : 1;
        u64 first=after ? std::max<u64>(oldest,(u64)after+1) : std::max<u64>(oldest,newest>=count ? newest-count+1 : 1);
        for (u64 n=first;n<=newest && rows.size()<count;++n) rows.push_back(frames[(n-1)%frames.size()]);
    }
    auto &j=req.Respond(); j.writeBool("enabled",enabled.load());
    j.writeFloat("newestSeq",(double)newest); j.writeFloat("oldestSeq",(double)oldest);
    j.writeFloat("evicted",(double)(oldest-1)); j.writeString("kind","CPU/render boundary; not distinct-content or present count");
    j.pushArray("rows");
    for (const auto &f:rows) {
        j.pushDict(); j.writeFloat("seq",(double)f.seq); j.writeFloat("hostNs",(double)f.hostNs);
        j.writeFloat("guestUs",(double)f.guestUs); j.writeFloat("ticks",(double)f.ticks);
        j.writeFloat("captureNs",(double)f.captureNs); j.writeUint("vblanks",f.vblanks); j.writeUint("flips",f.flips);
        j.writeUint("buttons",f.buttons); j.writeUint("pc",f.pc); j.writeUint("hi",f.hi); j.writeUint("lo",f.lo);
        j.writeUint("clockHz",f.clockHz); j.pushArray("gpr");for(u32 r:f.r)j.writeUint(r);j.pop();j.pop();
    }
    j.pop();
}
static void NativeXmbLiveConfigure(DebuggerRequest &req) {
    bool value;
    if (!req.ParamBool("enabled",&value)) return;
    NativeXmbLive::enabled.store(value);
    req.Respond().writeBool("enabled",value);
}
static void NativeXmbLiveCapture(DebuggerRequest &req) {
    using namespace NativeXmbLive;
    std::lock_guard<std::mutex> guard(lock);
    if (capture && !capture->done) return req.Fail("A framebuffer capture is already pending");
    if (captureId==0xffffffffu) return req.Fail("Capture identity exhausted");
    capture=std::make_shared<Capture>();capture->id=++captureId;
    auto &j=req.Respond();j.writeUint("captureId",capture->id);j.writeBool("pending",true);
}
static void NativeXmbLiveCaptureRead(DebuggerRequest &req) {
    u32 id;
    if (!req.ParamU32("captureId",&id)) return;
    using namespace NativeXmbLive;
    std::lock_guard<std::mutex> guard(lock);
    if (!capture || capture->id!=id) return req.Fail("Unknown capture identity");
    auto &j=req.Respond();j.writeUint("captureId",id);j.writeBool("done",capture->done);
    if (capture->done) {
        j.writeString("error",capture->error);j.writeString("uri",capture->uri);
        j.writeInt("width",480);j.writeInt("height",272);
        j.writeFloat("hostNs",(double)capture->hostNs);j.writeFloat("frameSeq",(double)capture->frameSeq);
        j.writeString("source","displayed PSP framebuffer at normal CPU/render boundary");
    }
}
'''


def index_dispatch(data):
    """Replace only the host entry switch; preserve every compiled group byte.

    Two levels avoid a large sparse PC switch. Keys are exact guest addresses,
    without folding segments/aliases. Unsupported and unaligned PCs still
    return to the existing interpreter. All per-instruction guards stay put.
    """
    text=data.decode();start=text.index('static Result Run(');end=text.index('\nvoid Observe(',start)
    original=text[start:end];marker='switch(mips->pc) {\n'
    at=original.index(marker);prefix=original[:at]
    cases=original[at+len(marker):]
    suffix='default:return {};\n}\n}'
    if not cases.endswith(suffix):raise ValueError('Unexpected native dispatch suffix')
    cases=cases[:-len(suffix)]
    pattern=r'((?:case [0-9]+u:\n)+)return Group([0-9]+)\(mips,block,checks\);\n'
    matches=list(re.finditer(pattern,cases))
    if ''.join(m.group(0) for m in matches)!=cases:raise ValueError('Unexpected native dispatch body')
    mapping={};groups=set()
    for m in matches:
        group=int(m[2]);groups.add(group)
        if group>=65535:raise ValueError('Native group index exceeds u16')
        for pc in map(int,re.findall(r'case ([0-9]+)u:',m[1])):
            if pc&3 or pc in mapping:raise ValueError('Duplicate/unaligned native entry')
            mapping[pc]=group
    declared={int(n) for n in re.findall(r'static Result Group([0-9]+)\(',text[:start])}
    if not mapping or declared!=groups:raise ValueError('Compiled group/dispatch inventory differs')
    first=min(mapping)>>12;last=max(mapping)>>12
    if last-first>=8192 or last==0xfffff:raise ValueError('Indexed dispatch requires a bounded exact-address window')
    pages={}
    for pc,group in mapping.items():pages.setdefault(pc>>12,[0]*1024)[(pc>>2)&1023]=group+1
    # Exhaustively validate entries and holes before emitting native source.
    for page,values in pages.items():
        for i,value in enumerate(values):
            expected=mapping.get((page<<12)+(i<<2),-1)+1
            if value!=expected:raise ValueError('Native dispatch table differs')
    tables='\n// Exact-address compiled-group entry index; guest guards/bodies unchanged.\n'
    for page,values in sorted(pages.items()):
        tables+=f'static const u16 nativeEntryPage{page}[1024]={{'+','.join(map(str,values))+'};\n'
    tables+='static const u16 *const nativeEntryPages[]={'+','.join(
        f'nativeEntryPage{p}' if p in pages else 'nullptr' for p in range(first,last+1))+'};\n'
    tables+='using NativeEntry=Result (*)(MIPSState *,IRBlockState &,bool);\n'
    tables+='static const NativeEntry nativeEntries[]={nullptr,'+','.join(
        f'&Group{g}' if g in groups else 'nullptr' for g in range(max(groups)+1))+'};\n'
    replacement=prefix+f'const u32 pc=mips->pc;\nif ((pc&3u) || pc<{first<<12}u || pc>={(last+1)<<12}u) return {{}};\n'
    replacement+=f'const u16 *page=nativeEntryPages[(pc-{first<<12}u)>>12];\n'
    replacement+='if (!page) return {};\nconst u16 index=page[(pc>>2)&1023u];\n'
    replacement+='return index ? nativeEntries[index](mips,block,checks) : Result{};\n}\n'
    output=text[:start]+tables+replacement+text[end:]
    metadata={'schema':'psprecomp.native-entry-page-index.v1','entries':len(mapping),'groups':len(groups),
              'pages':len(pages),'page_slots':last-first+1,'first_pc_page':first<<12,'end_pc_page':(last+1)<<12,
              'mapping_sha256':hashlib.sha256(json.dumps(sorted(mapping.items()),separators=(',',':')).encode()).hexdigest(),
              'compiled_groups_sha256':hashlib.sha256(text[:start].encode()).hexdigest(),
              'compiled_groups_byte_unchanged':text[:start] in output,
              'reference_guard_and_timing_changes':False}
    return output.encode(),metadata


def render(root, base_path, indexed=False):
    from xmb_build import git, overlay_material
    base,files,_=overlay_material(root,base_path)
    if base['schema']!='psprecomp.xmb-aot-overlay.v1' or base['injected_wrong_return'] or base['injected_wrong_store']:
        raise ValueError('Live diagnostics require a non-fault static CPU base')
    if indexed and base['reference']:raise ValueError('Indexed entry lookup requires the native CPU selection')
    files=dict(files)
    if indexed:
        files[AOT_HEADER],metadata=index_dispatch(files[AOT_HEADER])
        base=dict(base,dispatch_index=metadata)
    name='Core/Debugger/WebSocket/CPUCoreSubscriber.cpp';text=files[name].decode()
    text=replace_once(text,'#include "Core/Reporting.h"','#include "Core/Reporting.h"\n#include "Core/MIPS/NativeXmbLive.h"\n'+LIVE_QUERY)
    text=replace_once(text,'\tmap["cpu.status"] = &WebSocketCPUStatus;',
        '\tmap["cpu.status"] = &WebSocketCPUStatus;\n'
        '\tmap["native.xmb.live.read"] = &NativeXmbLiveRead;\n'
        '\tmap["native.xmb.live.configure"] = &NativeXmbLiveConfigure;\n'
        '\tmap["native.xmb.live.capture"] = &NativeXmbLiveCapture;\n'
        '\tmap["native.xmb.live.capture.read"] = &NativeXmbLiveCaptureRead;')
    files[name]=text.encode()
    name='Core/Screenshot.cpp';text=git(root,'show','HEAD:'+name)+'\n'
    text=replace_once(text,'#include "Core/Screenshot.h"','#include "Core/Screenshot.h"\n#include "Core/MIPS/NativeXmbLive.h"')
    text=replace_once(text,'bool ScreenshotNotifyPostGameRender(Draw::DrawContext *draw) {',
        'bool ScreenshotNotifyPostGameRender(Draw::DrawContext *draw) {\n\tNativeXmbLive::FrameEnd();')
    files[name]=text.encode()
    name='headless/Headless.cpp';text=git(root,'show','HEAD:'+name)+'\n'
    text=replace_once(text,'#include "GPU/GPUCommon.h"','#include "GPU/GPUCommon.h"\n#include "Core/MIPS/NativeXmbLive.h"')
    text=replace_once(text,'\t\tif (coreState == CORE_NEXTFRAME) {',
        '\t\tif (coreState == CORE_NEXTFRAME) {\n\t\t\tNativeXmbLive::FrameEnd();')
    files[name]=text.encode();files[HEADER]=LIVE_HEADER.encode()
    return base,files


def main():
    from xmb_build import GIT,validate_source
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-root',type=Path,required=True)
    p.add_argument('--base-overlay',type=Path)
    p.add_argument('--output',type=Path)
    p.add_argument('--restore-overlay',type=Path)
    p.add_argument('--indexed-dispatch',action='store_true',help='Experimental host entry lookup; compiled CPU operations/guards unchanged')
    args=p.parse_args();root=args.source_root.resolve(strict=True)
    if args.restore_overlay:
        r=json.loads(args.restore_overlay.read_bytes());base=checked(Path(r['base_overlay']['path']),r['base_overlay']['sha256'])
        _,files=render(root,base,'dispatch_index' in r)
        for name,data in files.items():checked(root/name,hashlib.sha256(data).hexdigest())
        # Restore bytes, including leading/trailing blank lines. The text git
        # helper strips whitespace and is unsuitable for exact restoration.
        originals={name:subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+name]) for name in FILES}
        for name,data in originals.items():(root/name).write_bytes(data)
        for name in set(files)-set(FILES):(root/name).unlink()
        validate_source(root);print('Restored exact source; retained live diagnostic build');return
    validate_source(root)
    if args.base_overlay is None or args.output is None:raise ValueError('Supply base overlay and fresh output')
    out=args.output.resolve()
    if out.exists() or out==root or root in out.parents or out in root.parents:raise ValueError('Use fresh separate output')
    base,files=render(root,args.base_overlay,args.indexed_dispatch)
    out.mkdir(parents=True);(out/'generator.py').write_bytes(Path(__file__).read_bytes())
    for name,data in files.items():
        target=out/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data);(root/name).write_bytes(data)
    result=dict(base,schema='psprecomp.xmb-live-overlay.v1',base_overlay=pin(args.base_overlay),generator=pin(out/'generator.py'),
        files=[pin(out/name) for name in files],live_ring_capacity=4096,live_sampling_default=True,
        per_instruction_profiling_default=False,guest_service_or_clock_behavior_changed=False)
    write(out/'receipt.json',result);print(json.dumps({'files':len(files),'overlay':str(out/'receipt.json')}))


if __name__=='__main__':main()
