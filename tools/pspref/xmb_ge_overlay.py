#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Emit a private, opt-in GE cost/ordering observation build of the XMB core.

The software renderer remains available. This adds host counters and bounded
CPU-thread events, not guest services, synchronization shortcuts or a new GPU.
"""
import argparse
import hashlib
import json
from pathlib import Path

from xmb_delivery_overlay import render as delivery_render, FILES as DELIVERY_FILES
from xmb_foundation import checked, pin, write
from xmb_native_leaf import replace_once

EXTRA_FILES = ['GPU/GPUCommon.cpp', 'GPU/Software/BinManager.cpp',
               'GPU/D3D11/DrawEngineD3D11.cpp', 'Core/HLE/sceGe.cpp',
               'Core/Debugger/WebSocket/GPUBufferSubscriber.cpp']
FILES = DELIVERY_FILES + EXTRA_FILES
HEADER = 'Core/MIPS/NativeXmbGeProfile.h'

GE_HEADER = r'''// Private host observation only; no firmware-derived source.
#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <vector>
#include "Core/CoreTiming.h"
#include "Core/HLE/HLE.h"
#include "Core/MIPS/MIPS.h"

namespace NativeXmbGe {
using Clock = std::chrono::steady_clock;
enum Metric { Queue, RunQueue, SoftFlush, SoftWait, SoftTiles, SoftSplit,
              HardwareFlush, DepthWait, Count };
inline const char *names[] = {"queue", "runQueue", "softwareFlush", "softwareWait",
    "softwareTiles", "softwareSplit", "hardwareFlush", "depthWait"};
struct Counter { std::atomic<u64> calls{0}, ns{0}, active{0}; };
inline std::array<Counter, Count> counters;
inline std::atomic<bool> enabled{false};
struct Scope {
    Metric metric; bool active; Clock::time_point start;
    explicit Scope(Metric m) : metric(m), active(enabled.load(std::memory_order_relaxed)) {
        if (active) { ++counters[m].active; start = Clock::now(); }
    }
    ~Scope() {
        if (active) {
            counters[metric].ns.fetch_add((u64)std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count(), std::memory_order_relaxed);
            ++counters[metric].calls; --counters[metric].active;
        }
    }
};
// Events are CPU-thread-owned. Worker threads use atomic counters only.
struct Event { u32 kind; u64 ticks; std::array<u32, 8> values; };
inline std::vector<Event> events;
inline u64 dropped = 0;
inline void Trace(u32 kind, u32 a=0, u32 b=0, u32 c=0, u32 d=0,
                  u32 e=0, u32 f=0, u32 g=0, u32 h=0) {
    if (!enabled.load(std::memory_order_relaxed)) return;
    if (events.size() >= 262144) { ++dropped; return; }
    events.push_back({kind, CoreTiming::GetTicks(currentMIPS), {a,b,c,d,e,f,g,h}});
}
struct ServiceScope {
    MIPSState *mips; u32 nid; bool active;
    ServiceScope(MIPSState *m, const HLEFunction *info) : mips(m), nid(info ? info->ID : 0),
        active(enabled.load(std::memory_order_relaxed) && info && info->name && std::strncmp(info->name,"sceGe",5)==0) {
        if (active) Trace(1,nid,m->r[4],m->r[5],m->r[6],m->r[7],m->r[31],m->pc,m->r[29]);
    }
    ~ServiceScope() { if (active) Trace(2,nid,mips->r[2],mips->r[3],mips->pc); }
};
}
'''

GE_QUERY = r'''
// Each read is a bounded CPU-thread snapshot. Worker scopes may still be active.
static void NativeXmbGeStart(DebuggerRequest &req) {
    if (!Core_IsStepping() || PSP_CoreParameter().cpuCore != CPUCore::INTERPRETER)
        return req.Fail("GE observation requires a paused instruction interpreter");
    Core_RunOnCPUThread([&] {
        if (NativeXmbGe::enabled.load()) return req.Fail("GE observation already started; use a fresh process");
        NativeXmbGe::events.reserve(262144);
        NativeXmbGe::enabled.store(true);
        req.Respond().writeBool("enabled",true);
    });
}
static void NativeXmbGeRead(DebuggerRequest &req) {
    if (!Core_IsStepping()) return req.Fail("Pause before GE observation");
    Core_RunOnCPUThread([&] {
        using namespace NativeXmbGe;
        auto &j = req.Respond();
        j.writeBool("enabled",enabled.load());
        j.writeFloat("droppedEvents",(double)dropped);
        j.pushArray("costs");
        for (int i=0; i<Count; ++i) {
            j.pushDict(); j.writeString("name",names[i]);
            j.writeFloat("calls",(double)counters[i].calls.load());
            j.writeFloat("inclusiveHostNs",(double)counters[i].ns.load());
            j.writeFloat("activeScopes",(double)counters[i].active.load()); j.pop();
        }
        j.pop(); j.pushArray("events");
        for (const auto &ev : events) {
            j.pushArray(); j.writeUint(ev.kind); j.writeFloat((double)ev.ticks);
            for (u32 v : ev.values) j.writeUint(v);
            j.pop();
        }
        j.pop();
        if (gpu) {
            std::string primary, full; gpu->GetReportingInfo(primary,full);
            j.writeString("gpuPrimary",primary); j.writeString("gpuDetails",full);
            j.pushArray("commandState"); for (u32 v : gstate.cmdmem) j.writeUint(v); j.pop();
            j.pushArray("lists");
            for (int i=0; i<64; ++i) {
                const auto &dl = gpu->GetDisplayList(i);
                if (dl.state == PSP_GE_DL_STATE_NONE) continue;
                j.pushDict(); j.writeInt("id",dl.id); j.writeUint("pc",dl.pc);
                j.writeUint("start",dl.startpc); j.writeUint("stall",dl.stall);
                j.writeInt("state",dl.state); j.writeInt("signal",dl.signal);
                j.writeFloat("waitUntilTicks",(double)dl.waitUntilTicks);
                j.writeBool("pendingInterrupt",dl.pendingInterrupt); j.pop();
            }
            j.pop(); j.pushArray("queue");
            for (int i : gpu->GetDisplayListQueue()) j.writeInt(i);
            j.pop();
        }
    });
}
'''


def render(root):
    from xmb_build import git
    files = delivery_render(root)
    files[HEADER] = GE_HEADER.encode()
    ws_name = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    ws = files[ws_name].decode()
    ws = replace_once(ws, '#include "Core/MIPS/NativeXmbProfile.h"',
        '#include "Core/MIPS/NativeXmbProfile.h"\n#include "Core/MIPS/NativeXmbGeProfile.h"\n'
        '#include "GPU/GPUCommon.h"\n#include "GPU/GPUState.h"\n' + GE_QUERY)
    ws = replace_once(ws, '\tmap["native.xmb.profile.start"] = &NativeXmbProfileStart;',
        '\tmap["native.xmb.ge.start"] = &NativeXmbGeStart;\n'
        '\tmap["native.xmb.ge.read"] = &NativeXmbGeRead;\n'
        '\tmap["native.xmb.profile.start"] = &NativeXmbProfileStart;')
    files[ws_name] = ws.encode()
    name = 'Core/HLE/HLE.cpp'
    text = replace_once(files[name].decode(), '#include "Core/MIPS/NativeXmbProfile.h"',
        '#include "Core/MIPS/NativeXmbProfile.h"\n#include "Core/MIPS/NativeXmbGeProfile.h"')
    text = replace_once(text, '\tconst HLEFunction *info = GetSyscallFunctionData(op, pc);',
        '\tconst HLEFunction *info = GetSyscallFunctionData(op, pc);\n\tNativeXmbGe::ServiceScope geScope(mips, info);')
    files[name] = text.encode()
    originals = {n: git(root, 'show', 'HEAD:' + n) + '\n' for n in EXTRA_FILES}
    text = replace_once(originals[EXTRA_FILES[0]], '#include "GPU/GPUCommon.h"',
        '#include "GPU/GPUCommon.h"\n#include "Core/MIPS/NativeXmbGeProfile.h"')
    for signature, metric in [('DLResult GPUCommon::ProcessDLQueue() {', 'Queue'),
                              ('DLResult GPUCommon::RunDLQueue() {', 'RunQueue')]:
        text = replace_once(text, signature, signature + '\n\tNativeXmbGe::Scope geScope(NativeXmbGe::' + metric + ');')
    text = replace_once(text, '\t\tdrawEngineCommon_->WaitForSubmittedDepth();',
        '\t\tNativeXmbGe::Scope depthScope(NativeXmbGe::DepthWait);\n\t\tdrawEngineCommon_->WaitForSubmittedDepth();')
    files[EXTRA_FILES[0]] = text.encode()
    text = replace_once(originals[EXTRA_FILES[1]], '#include "Core/System.h"',
        '#include "Core/System.h"\n#include "Core/MIPS/NativeXmbGeProfile.h"')
    for signature, metric in [('\tvoid Wait() override {', 'SoftWait'),
        ('void BinManager::Flush(const char *reason) {', 'SoftFlush'),
        ('bool BinManager::ProcessTiles(int start) {', 'SoftTiles'),
        ('void BinManager::DrawSplit(const BinItem &item, const RasterizerState &state) {', 'SoftSplit')]:
        text = replace_once(text, signature, signature + '\n\tNativeXmbGe::Scope geScope(NativeXmbGe::' + metric + ');')
    files[EXTRA_FILES[1]] = text.encode()
    text = replace_once(originals[EXTRA_FILES[2]], '#include "Core/Config.h"',
        '#include "Core/Config.h"\n#include "Core/MIPS/NativeXmbGeProfile.h"')
    text = replace_once(text, 'void DrawEngineD3D11::Flush() {',
        'void DrawEngineD3D11::Flush() {\n\tNativeXmbGe::Scope geScope(NativeXmbGe::HardwareFlush);')
    files[EXTRA_FILES[2]] = text.encode()
    text = replace_once(originals[EXTRA_FILES[3]], '#include "Core/HLE/sceGe.h"',
        '#include "Core/HLE/sceGe.h"\n#include "Core/MIPS/NativeXmbGeProfile.h"')
    for signature, event in [
        ('bool __GeTriggerSync(GPUSyncType type, int id, u64 atTicks) {', '3,type,id,(u32)atTicks,(u32)(atTicks>>32)'),
        ('bool __GeTriggerInterrupt(int listid, u32 pc, u64 atTicks) {', '4,listid,pc,(u32)atTicks,(u32)(atTicks>>32)'),
        ('void __GeWaitCurrentThread(GPUSyncType type, SceUID waitId, const char *reason) {', '5,type,waitId,__KernelGetCurThread()'),
        ('static void __GeExecuteSync(u64 userdata, int cyclesLate) {', '8,(u32)userdata,(u32)(userdata>>32),cyclesLate'),
        ('static void __GeExecuteInterrupt(u64 userdata, int cyclesLate) {', '9,(u32)userdata,(u32)(userdata>>32),cyclesLate'),
    ]:
        text = replace_once(text, signature, signature + '\n\tNativeXmbGe::Trace(' + event + ');')
    text = replace_once(text, '\tfor (int threadID : waitingThreads)\n\t\twokeThreads |= HLEKernel::ResumeFromWait(threadID, waitType, waitId, 0);',
        '\tfor (int threadID : waitingThreads) {\n'
        '\t\tNativeXmbGe::Trace(6,waitType,waitId,threadID);\n'
        '\t\tbool resumed = HLEKernel::ResumeFromWait(threadID, waitType, waitId, 0);\n'
        '\t\tNativeXmbGe::Trace(7,waitType,waitId,threadID,resumed);\n'
        '\t\twokeThreads |= resumed;\n\t}')
    text = replace_once(text, '\t\t\tcurrentMIPS->pc = handler->handlerAddress;',
        '\t\t\tNativeXmbGe::Trace(10,handler->handlerAddress,handler->handlerArg,dl->subIntrToken,intrdata.pc,intrdata.listid);\n'
        '\t\t\tcurrentMIPS->pc = handler->handlerAddress;')
    files[EXTRA_FILES[3]] = text.encode()
    # The generic screenshot prefers the host backbuffer, which is not presented
    # during a paused hidden D3D11 run. Read the actual displayed PSP framebuffer.
    text = replace_once(originals[EXTRA_FILES[4]], 'DebuggerSubscriber *WebSocketGPUBufferInit(DebuggerEventHandlerMap &map) {',
        'static void WebSocketNativeXmbGeDisplay(DebuggerRequest &req);\n\n'
        'DebuggerSubscriber *WebSocketGPUBufferInit(DebuggerEventHandlerMap &map) {')
    text = replace_once(text, '\tmap["gpu.buffer.screenshot"] = &WebSocketGPUBufferScreenshot;',
        '\tmap["gpu.buffer.screenshot"] = &WebSocketGPUBufferScreenshot;\n'
        '\tmap["native.xmb.ge.framebuffer"] = &WebSocketNativeXmbGeDisplay;')
    text += '''
static void WebSocketNativeXmbGeDisplay(DebuggerRequest &req) {
    GenericStreamBuffer(req, [](const GPUDebugBuffer *&buf, bool *isFramebuffer) {
        *isFramebuffer = true;
        return GPUStepping::GPU_GetCurrentFramebuffer(buf, GPU_DBG_FRAMEBUF_DISPLAY);
    });
}
'''
    files[EXTRA_FILES[4]] = text.encode()
    return files


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-root', type=Path, required=True)
    p.add_argument('--output', type=Path)
    p.add_argument('--restore-overlay', type=Path)
    args = p.parse_args()
    from xmb_build import git, validate_source
    root = args.source_root.resolve(strict=True)
    if args.restore_overlay:
        overlay = json.loads(args.restore_overlay.read_bytes())
        if overlay['schema'] != 'psprecomp.xmb-ge-overlay.v1': raise ValueError('Wrong GE overlay')
        checked(Path(overlay['generator']['path']), overlay['generator']['sha256'])
        for name, data in render(root).items(): checked(root/name, hashlib.sha256(data).hexdigest())
        for name in FILES: (root/name).write_text(git(root,'show','HEAD:'+name)+'\n', encoding='utf-8', newline='\n')
        for name in [HEADER, 'Core/MIPS/NativeXmbProfile.h']: (root/name).unlink()
        validate_source(root)
        print('Restored pinned source; retained GE evidence')
        return 0
    validate_source(root)
    if args.output is None: raise ValueError('Supply a fresh output')
    out = args.output.resolve()
    if out.exists() or out == root or root in out.parents or out in root.parents: raise ValueError('Use a fresh separate output')
    files = render(root)
    if any((root/n).exists() for n in files if n not in FILES): raise ValueError('Private header already exists')
    out.mkdir(parents=True)
    (out/'generator.py').write_bytes(Path(__file__).read_bytes())
    for name, data in files.items():
        dest = out/name; dest.parent.mkdir(parents=True, exist_ok=True); dest.write_bytes(data)
        (root/name).write_bytes(data)
    write(out/'receipt.json', {'schema':'psprecomp.xmb-ge-overlay.v1', 'generator':pin(out/'generator.py'),
        'injected_wrong_return':False, 'injected_wrong_store':False,
        'files':[pin(out/n) for n in files], 'guest_service_or_clock_behavior_changed':False,
        'profiler_enabled_by_default':False})
    print(json.dumps({'overlay':str(out/'receipt.json'), 'files':len(files)}))
    return 0


if __name__ == '__main__': raise SystemExit(main())
