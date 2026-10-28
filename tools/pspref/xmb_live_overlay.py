#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compose bounded running-frame diagnostics with an unchanged static CPU batch.

Rendering/readback uses the existing renderer at its normal CPU/render
boundary. New delivery builds also include the qualified existing-integer
Registry persistence and configured kernel-model fixes; retained diagnostic
overlays remain reproducible.
"""
import argparse
import hashlib
import importlib.util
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


SERVICE_HEADER=r'''
#include <optional>
#include "Core/HLE/sceKernelThread.h"
namespace NativeXmbLive {
// Actual dispatcher boundaries, not guest completion/ABI-return witnesses.
// hleFinishSyscall can reschedule, deliver callbacks or split a call over GE.
struct ServiceEvent {
    u32 seq=0, callId=0, code=0, nid=0, entryPc=0, pc=0, thread=0, caller=0;
    u32 filterEpoch=0;
    u32 v0=0, v1=0, sp=0, ra=0;
    u64 hostNs=0, guestUs=0, ticks=0;
    bool exit=false, hasFunction=false;
    std::array<u32,8> entryArgs{};
    std::array<char,64> name{};
};
inline std::mutex serviceLock;
inline std::array<ServiceEvent,4096> serviceEvents;
inline u32 serviceSequence=0;
inline u64 serviceDropped=0;
inline std::atomic<bool> serviceEnabled{false};
inline std::array<u32,32> serviceExcluded{};
inline std::array<u64,32> serviceFiltered{};
inline u32 serviceExcludedCount=0,serviceFilterEpoch=0;
inline u64 serviceCalls=0;
inline bool AcceptService(u32 nid,u32 &epoch) {
    std::lock_guard<std::mutex> guard(serviceLock);
    if (!serviceEnabled.load(std::memory_order_relaxed)) return false;
    ++serviceCalls;epoch=serviceFilterEpoch;
    for (u32 i=0;i<serviceExcludedCount;++i) {
        if (serviceExcluded[i]==nid) { ++serviceFiltered[i];return false; }
    }
    return true;
}
inline u32 AppendService(ServiceEvent event) {
    std::lock_guard<std::mutex> guard(serviceLock);
    if (serviceSequence==0xffffffffu) { ++serviceDropped; return 0; }
    event.seq=++serviceSequence;
    if (!event.callId) event.callId=event.seq;
    serviceEvents[(event.seq-1)%serviceEvents.size()]=event;
    return event.seq;
}
struct ServiceScope {
    MIPSState *mips; std::optional<ServiceEvent> value;
    void Snapshot() {
        auto &event=*value;
        event.hostNs=Ns();event.guestUs=(u64)CoreTiming::PeekGlobalTimeUs();
        event.ticks=CoreTiming::GetTicks(mips);event.pc=mips->pc;
        event.thread=(u32)__KernelGetCurThread();
        event.v0=mips->r[2];event.v1=mips->r[3];event.sp=mips->r[29];event.ra=mips->r[31];
    }
    ServiceScope(MIPSState *cpu,u32 code,u32 pc,u32 nid,const char *name,bool hasFunction):mips(cpu) {
        if (!serviceEnabled.load(std::memory_order_relaxed)) return;
        u32 epoch;
        if (!AcceptService(nid,epoch)) return;
        value.emplace();auto &event=*value;
        event.filterEpoch=epoch;
        event.code=code;event.nid=nid;event.entryPc=pc ? pc : cpu->pc;event.hasFunction=hasFunction;
        const char *sourceName=name ? name : "unresolved";
        std::copy_n(sourceName,std::min(std::strlen(sourceName),event.name.size()-1),event.name.begin());
        std::copy_n(cpu->r+4,8,event.entryArgs.begin());
        Snapshot();event.caller=event.thread;event.callId=AppendService(event);
    }
    ~ServiceScope() {
        if (!value || !value->callId) return;
        auto &event=*value;
        // Finish already-observed entries even if recording is toggled off.
        event.exit=true;Snapshot();AppendService(event);
    }
};
}
'''

SERVICE_QUERY=r'''
static void NativeXmbServicesConfigure(DebuggerRequest &req) {
    bool value;std::string excluded;
    if (!req.ParamBool("enabled",&value) ||
        !req.ParamString("exclude",&excluded,DebuggerParamType::OPTIONAL)) return;
    std::array<u32,32> nids{};u32 count=0;
    if (excluded.size()>32*9) return req.Fail("At most 32 excluded NIDs");
    for (size_t pos=0;pos<excluded.size();) {
        if (count==32 || excluded.size()-pos<8) return req.Fail("Excluded NIDs require eight hex digits");
        u32 nid=0;
        for (size_t i=0;i<8;++i) {
            char c=excluded[pos++];u32 digit;
            if (c>='0' && c<='9') digit=c-'0';
            else if (c>='a' && c<='f') digit=c-'a'+10;
            else if (c>='A' && c<='F') digit=c-'A'+10;
            else return req.Fail("Invalid excluded NID hex digit");
            nid=(nid<<4)|digit;
        }
        if (std::find(nids.begin(),nids.begin()+count,nid)!=nids.begin()+count) return req.Fail("Duplicate excluded NID");
        nids[count++]=nid;
        if (pos<excluded.size() && (excluded[pos++]!=',' || pos==excluded.size())) return req.Fail("Invalid excluded NID separator");
    }
    using namespace NativeXmbLive;
    u32 epoch;
    {
        std::lock_guard<std::mutex> guard(serviceLock);
        const bool changed=serviceFilterEpoch==0 || serviceExcludedCount!=count ||
            !std::equal(nids.begin(),nids.begin()+count,serviceExcluded.begin());
        if (changed) {
            if (serviceFilterEpoch==0xffffffffu) return req.Fail("Service filter epoch exhausted");
            serviceExcluded=nids;serviceExcludedCount=count;serviceFiltered.fill(0);serviceCalls=0;++serviceFilterEpoch;
        }
        epoch=serviceFilterEpoch;serviceEnabled.store(value);
    }
    auto &j=req.Respond();j.writeBool("enabled",value);j.writeUint("filterEpoch",epoch);
    j.pushArray("excludedNids");for(u32 i=0;i<count;++i)j.writeUint(nids[i]);j.pop();
}
static void NativeXmbServicesRead(DebuggerRequest &req) {
    u32 after=0,count=64;
    if (!req.ParamU32("after",&after,false,DebuggerParamType::OPTIONAL) ||
        !req.ParamU32("count",&count,false,DebuggerParamType::OPTIONAL)) return;
    if (count<1 || count>256) return req.Fail("count must be 1..256");
    using namespace NativeXmbLive;
    std::vector<ServiceEvent> rows;u32 newest,oldest,excludedCount,epoch;u64 dropped,calls;bool active;
    std::array<u32,32> excluded;std::array<u64,32> filtered;
    {
        std::lock_guard<std::mutex> guard(serviceLock);
        newest=serviceSequence;oldest=newest>=serviceEvents.size() ? newest-(u32)serviceEvents.size()+1 : 1;
        dropped=serviceDropped;
        excluded=serviceExcluded;filtered=serviceFiltered;excludedCount=serviceExcludedCount;
        epoch=serviceFilterEpoch;calls=serviceCalls;active=serviceEnabled.load();
        u64 first=std::max<u64>(oldest,(u64)after+1);
        for (u64 n=first;n<=newest && rows.size()<count;++n) rows.push_back(serviceEvents[(n-1)%serviceEvents.size()]);
    }
    auto &j=req.Respond();j.writeBool("enabled",active);
    j.writeUint("filterEpoch",epoch);j.writeFloat("callsInFilterEpoch",(double)calls);
    j.pushArray("exclusions");
    for(u32 i=0;i<excludedCount;++i) {
        j.pushDict();j.writeUint("nid",excluded[i]);j.writeFloat("omittedCalls",(double)filtered[i]);j.pop();
    }
    j.pop();
    j.writeUint("oldestSeq",oldest);j.writeUint("newestSeq",newest);j.writeFloat("dropped",(double)dropped);
    j.writeFloat("evicted",(double)(oldest-1));j.writeBool("gap",(u64)after+1<oldest);
    j.writeString("kind","HLE host dispatch entry/exit; not guest operation completion or qualified ABI returns");
    j.pushArray("rows");
    for (const auto &e:rows) {
        j.pushDict();j.writeUint("seq",e.seq);j.writeUint("callId",e.callId);
        j.writeUint("filterEpoch",e.filterEpoch);
        j.writeString("phase",e.exit ? "dispatch_exit" : "dispatch_entry");
        j.writeFloat("hostNs",(double)e.hostNs);j.writeFloat("guestUs",(double)e.guestUs);j.writeFloat("ticks",(double)e.ticks);
        j.writeUint("code",e.code);j.writeUint("nid",e.nid);j.writeString("name",e.name.data());
        j.writeBool("hasFunction",e.hasFunction);j.writeUint("entryPc",e.entryPc);j.writeUint("pc",e.pc);
        j.writeUint("callerThread",e.caller);j.writeUint("currentThread",e.thread);j.writeBool("sameThread",e.caller==e.thread);
        j.writeUint("v0",e.v0);j.writeUint("v1",e.v1);j.writeUint("sp",e.sp);j.writeUint("ra",e.ra);
        j.pushArray("entryArgs");for(u32 v:e.entryArgs)j.writeUint(v);j.pop();j.pop();
    }
    j.pop();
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


def render(root, base_path, indexed=False, services=False, registry=False, model=False, memory=False, content=False, frame=None):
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
    if services:
        files[HEADER]+=SERVICE_HEADER.encode()
        name='Core/HLE/HLE.cpp';text=files[name].decode()
        text=replace_once(text,'#include "Core/HLE/HLE.h"',
            '#include "Core/HLE/HLE.h"\n#include "Core/MIPS/NativeXmbLive.h"')
        text=replace_once(text,'\tconst HLEFunction *info = GetSyscallFunctionData(op, pc);',
            '\tconst HLEFunction *info = GetSyscallFunctionData(op, pc);\n'
            '\tNativeXmbLive::ServiceScope liveService(mips,(op.encoding >> 6) & 0xfffffu,pc,\n'
            '\t\tinfo ? info->ID : 0,info ? info->name : nullptr,info && info->func);')
        files[name]=text.encode()
        name='Core/Debugger/WebSocket/CPUCoreSubscriber.cpp';text=files[name].decode()
        text=replace_once(text,LIVE_QUERY,LIVE_QUERY+SERVICE_QUERY)
        text=replace_once(text,'\tmap["native.xmb.live.read"] = &NativeXmbLiveRead;',
            '\tmap["native.xmb.live.read"] = &NativeXmbLiveRead;\n'
            '\tmap["native.xmb.services.read"] = &NativeXmbServicesRead;\n'
            '\tmap["native.xmb.services.configure"] = &NativeXmbServicesConfigure;')
        files[name]=text.encode()
    if registry:
        if isinstance(registry,dict):
            if registry.get('profile')!='existing-integer-owned-image-v1':raise ValueError('Unknown Registry store profile')
            producer=checked(Path(registry['generator']['path']),registry['generator']['sha256'])
            spec=importlib.util.spec_from_file_location('frozen_native_registry_store',producer)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
            header=checked(Path(registry['header']['path']),registry['header']['sha256']).read_bytes()
            files.update(module.render(root,header))
        else:
            from xmb_registry_store import render as registry_render
            files.update(registry_render(root))
        base=dict(base,registry_integer_store=True)
    if model:
        if isinstance(model,dict):
            if model.get('profile')!='configured-kernel-model-v1':raise ValueError('Unknown kernel model profile')
            producer=checked(Path(model['generator']['path']),model['generator']['sha256'])
            spec=importlib.util.spec_from_file_location('frozen_native_model_identity',producer)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
            files.update(module.render(root))
        elif model is True:
            from xmb_model_identity import render as model_render
            files.update(model_render(root))
        else:raise ValueError('Invalid kernel model source identity')
        base=dict(base,configured_model_identity=True)
    if memory:
        if isinstance(memory,dict):
            if memory.get('profile')!='partition2-fixed-address-suffix-v1':raise ValueError('Unknown memory suffix profile')
            producer=checked(Path(memory['generator']['path']),memory['generator']['sha256'])
            spec=importlib.util.spec_from_file_location('frozen_native_memory_edges',producer)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
            files.update(module.render(root))
        elif memory is True:
            from xmb_memory_edges import render as memory_render
            files.update(memory_render(root))
        else:raise ValueError('Invalid memory suffix source identity')
        base=dict(base,partition2_memory_suffix=True)
    if content:
        if isinstance(content,dict):
            if content.get('profile')!='headless-content-observation-v1':raise ValueError('Unknown content observation profile')
            producer=checked(Path(content['generator']['path']),content['generator']['sha256'])
            spec=importlib.util.spec_from_file_location('frozen_native_content_metrics',producer)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
            files.update(module.render(files))
        elif content is True:
            from xmb_content_metrics import render as content_render
            files.update(content_render(files))
        else:raise ValueError('Invalid content observation source identity')
        base=dict(base,headless_content_observations=True)
    if frame:
        if base['reference'] or not indexed:
            raise ValueError('Native frame service requires the indexed static CPU build')
        if isinstance(frame,dict):
            if frame.get('profile')!='native-frame-service-v1':raise ValueError('Unknown frame service profile')
            producer=checked(Path(frame['generator']['path']),frame['generator']['sha256'])
            spec=importlib.util.spec_from_file_location('frozen_native_frame_service',producer)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
            backend=frame['backend']
        else:
            import xmb_frame_service as module
            backend=frame
        files=module.render(files,backend)
        base=dict(base,native_frame_backend=backend)
    return base,files


def retire_source(root,name,tracked):
    """Restore a validated tracked source; only known generated files unlink."""
    from xmb_build import GIT
    root=root.resolve();target=(root/name).resolve()
    if root not in target.parents:raise ValueError('Retired source escaped cache')
    if tracked:
        # A Git read failure must preserve the current source, never turn into
        # a deletion fallback for a tracked file.
        original=subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+name])
        target.write_bytes(original)
    else:target.unlink()


def main():
    from xmb_build import GIT,validate_source
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-root',type=Path,required=True)
    p.add_argument('--base-overlay',type=Path)
    p.add_argument('--output',type=Path)
    p.add_argument('--restore-overlay',type=Path)
    p.add_argument('--update-overlay',type=Path,help='Validate an applied prior overlay and preserve byte-identical source timestamps for incremental builds')
    p.add_argument('--indexed-dispatch',action='store_true',help='Experimental host entry lookup; compiled CPU operations/guards unchanged')
    p.add_argument('--service-history',action='store_true',help='Build bounded HLE dispatch history; recording remains disabled until requested')
    p.add_argument('--content-observations',action='store_true',help='Build opt-in headless displayed-RGB and run-loop diagnostics; disabled by default')
    p.add_argument('--frame-backend',choices=['software','d3d11'],help='Build-select the native frame service; requires indexed static CPU')
    registry=p.add_mutually_exclusive_group()
    registry.add_argument('--registry-integer-store',dest='registry_integer_store',action='store_true',default=True,
        help='Original-format existing-integer Registry persistence (default for new delivery builds)')
    registry.add_argument('--legacy-volatile-registry',dest='registry_integer_store',action='store_false',
        help='Regression control only: retain the known process-local Registry defect')
    p.add_argument('--legacy-slim-model',dest='configured_model_identity',action='store_false',default=True,
        help='Regression control only: retain the getter that always reports Slim')
    p.add_argument('--legacy-fixed-allocation',dest='partition2_memory_suffix',action='store_false',default=True,
        help='Regression control only: retain rejection of the original fixed-address suffix allocation')
    args=p.parse_args();root=args.source_root.resolve(strict=True)
    if args.restore_overlay and args.update_overlay:raise ValueError('Choose restore or update, not both')
    if args.restore_overlay:
        r=json.loads(args.restore_overlay.read_bytes());base=checked(Path(r['base_overlay']['path']),r['base_overlay']['sha256'])
        _,files=render(root,base,'dispatch_index' in r,r.get('service_history',False),r.get('registry_store',False),r.get('model_identity',False),r.get('memory_edges',False),r.get('content_metrics',False),r.get('frame_service'))
        tracked=FILES+(['Core/HLE/sceReg.cpp'] if r.get('registry_integer_store') else [])+(['Core/HLE/sceKernelHeap.cpp'] if r.get('configured_model_identity') else [])+(['Core/HLE/sceKernelMemory.cpp'] if r.get('partition2_memory_suffix') else [])
        for name,data in files.items():checked(root/name,hashlib.sha256(data).hexdigest())
        # Restore bytes, including leading/trailing blank lines. The text git
        # helper strips whitespace and is unsuitable for exact restoration.
        originals={name:subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+name]) for name in tracked}
        for name,data in originals.items():(root/name).write_bytes(data)
        for name in set(files)-set(tracked):(root/name).unlink()
        validate_source(root);print('Restored exact source; retained live diagnostic build');return
    prior_files={};prior_tracked=[]
    if args.update_overlay:
        validate_source(root,args.update_overlay)
        from xmb_build import overlay_material
        _,prior_files,prior_tracked=overlay_material(root,args.update_overlay)
    else:validate_source(root)
    if args.base_overlay is None or args.output is None:raise ValueError('Supply base overlay and fresh output')
    out=args.output.resolve()
    if out.exists() or out==root or root in out.parents or out in root.parents:raise ValueError('Use fresh separate output')
    base,files=render(root,args.base_overlay,args.indexed_dispatch,args.service_history,args.registry_integer_store,args.configured_model_identity,args.partition2_memory_suffix,args.content_observations,args.frame_backend)
    out.mkdir(parents=True);(out/'generator.py').write_bytes(Path(__file__).read_bytes())
    for name in set(prior_files)-set(files):
        # Only paths from the exact validated overlay can be retired. Restore
        # tracked files from HEAD; remove its known generated files individually.
        retire_source(root,name,name in prior_tracked)
    rewritten=[]
    for name,data in files.items():
        target=out/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
        live=root/name
        if not live.is_file() or live.read_bytes()!=data:
            live.write_bytes(data);rewritten.append(name)
    result=dict(base,schema='psprecomp.xmb-live-overlay.v1',base_overlay=pin(args.base_overlay),generator=pin(out/'generator.py'),
        files=[pin(out/name) for name in files],live_ring_capacity=4096,live_sampling_default=True,
        per_instruction_profiling_default=False,guest_service_or_clock_behavior_changed=False)
    if args.update_overlay:result.update(previous_overlay=pin(args.update_overlay),rewritten_sources=rewritten)
    if args.service_history:result.update(service_history=True,service_ring_capacity=4096,
        service_recording_default=False,service_history_format=2,service_filter_capacity=32)
    if args.registry_integer_store:
        from xmb_registry_store import HEADER as REGISTRY_HEADER
        (out/'registry_generator.py').write_bytes(Path(__file__).with_name('xmb_registry_store.py').read_bytes())
        result.update(guest_service_or_clock_behavior_changed=True,
            registry_store={'profile':'existing-integer-owned-image-v1','generator':pin(out/'registry_generator.py'),'header':pin(out/REGISTRY_HEADER)})
    if args.configured_model_identity:
        (out/'model_generator.py').write_bytes(Path(__file__).with_name('xmb_model_identity.py').read_bytes())
        result.update(guest_service_or_clock_behavior_changed=True,
            model_identity={'profile':'configured-kernel-model-v1','generator':pin(out/'model_generator.py')})
    if args.partition2_memory_suffix:
        (out/'memory_generator.py').write_bytes(Path(__file__).with_name('xmb_memory_edges.py').read_bytes())
        result.update(guest_service_or_clock_behavior_changed=True,
            memory_edges={'profile':'partition2-fixed-address-suffix-v1','generator':pin(out/'memory_generator.py')})
    if args.content_observations:
        (out/'content_generator.py').write_bytes(Path(__file__).with_name('xmb_content_metrics.py').read_bytes())
        result.update(content_metrics={'profile':'headless-content-observation-v1',
            'generator':pin(out/'content_generator.py')},content_observation_capacity=4096,
            content_observation_default=False)
    if args.frame_backend:
        (out/'frame_generator.py').write_bytes(Path(__file__).with_name('xmb_frame_service.py').read_bytes())
        result.update(frame_service={'profile':'native-frame-service-v1','backend':args.frame_backend,
            'generator':pin(out/'frame_generator.py')})
    write(out/'receipt.json',result);print(json.dumps({'files':len(files),'overlay':str(out/'receipt.json')}))


if __name__=='__main__':main()
