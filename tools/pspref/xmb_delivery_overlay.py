#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Emit a private direct-XMB startup and bounded interpreter profiler overlay.

Instrumentation is host-only and disabled until an explicit debugger request.
No firmware, guest service behavior, clock or execution backend is substituted.
"""
import argparse
import hashlib
import json
from pathlib import Path

from xmb_foundation import checked,pin,write
from xmb_native_leaf import replace_once

FILES=['Core/MIPS/MIPSTables.cpp','Core/MIPS/Interpreter.cpp','Core/HLE/HLE.cpp',
       'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp','UI/NativeApp.cpp','Windows/main.cpp']
HEADER='Core/MIPS/NativeXmbProfile.h'
PROFILE_HEADER=r'''// Host-only instrumentation for a private experimental build.
#pragma once
#include <array>
#include <chrono>
#include <limits>
#include <unordered_map>
#include "Core/HLE/HLE.h"
#include "Core/MIPS/MIPS.h"

namespace NativeXmbProfile {
using Clock = std::chrono::steady_clock;
inline bool enabled = false;
inline std::array<u32, 0x00800000> pcCounts{};
inline std::array<u64, 64> opCounts{};
inline u64 total = 0, outside = 0, saturated = 0, interpreterNs = 0;
inline u64 droppedEdges = 0, droppedServices = 0;
inline std::unordered_map<u64,u64> edges;
struct Service { u32 nid; const char *name; u64 calls = 0, ns = 0; };
inline std::unordered_map<u32,Service> services;
inline u64 Nanoseconds(Clock::time_point start) {
    return (u64)std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
}
inline void Instruction(MIPSState *mips, u32 pc, u32 op) {
    if (!enabled || mips->IsMediaEngine()) return;
    ++total; ++opCounts[op >> 26];
    if (pc >= 0x08000000u && pc < 0x0a000000u && !(pc & 3)) {
        u32 &value = pcCounts[(pc-0x08000000u) >> 2];
        if (value == std::numeric_limits<u32>::max()) ++saturated;
        else ++value;
    } else ++outside;
    if ((op >> 26) == 0 && ((op & 63) == 8 || (op & 63) == 9)) {
        const u64 key = ((u64)pc << 32) | mips->r[(op >> 21) & 31];
        auto it = edges.find(key);
        if (it != edges.end()) ++it->second;
        else if (edges.size() < 16384) edges.emplace(key,1);
        else ++droppedEdges;
    }
}
struct InterpreterScope {
    bool active; Clock::time_point start;
    explicit InterpreterScope(MIPSState *mips) : active(enabled && !mips->IsMediaEngine()) {
        if (active) start = Clock::now();
    }
    ~InterpreterScope() { if (active) interpreterNs += Nanoseconds(start); }
};
struct ServiceScope {
    Service *row = nullptr; Clock::time_point start;
    ServiceScope(u32 code, const HLEFunction *info) {
        if (!enabled) return;
        auto it = services.find(code);
        if (it == services.end() && services.size() < 4096)
            it = services.emplace(code,Service{info ? info->ID : 0,info && info->name ? info->name : "unresolved"}).first;
        if (it == services.end()) { ++droppedServices; return; }
        row = &it->second; ++row->calls; start = Clock::now();
    }
    ~ServiceScope() { if (row) row->ns += Nanoseconds(start); }
};
}
'''
PROFILE_QUERY=r'''
// Profile requests run only at a paused observation boundary on the CPU thread.
static void NativeXmbProfileStart(DebuggerRequest &req) {
    if (!Core_IsStepping() || PSP_CoreParameter().cpuCore != CPUCore::INTERPRETER)
        return req.Fail("Profile requires a paused instruction interpreter");
    Core_RunOnCPUThread([&] {
        using namespace NativeXmbProfile;
        if (enabled) return req.Fail("Profile already started; use a fresh process");
        enabled = false; pcCounts.fill(0); opCounts.fill(0); edges.clear(); services.clear();
        total = outside = saturated = interpreterNs = droppedEdges = droppedServices = 0;
        enabled = true;
        req.Respond().writeBool("enabled",true);
    });
}
static void NativeXmbProfileRead(DebuggerRequest &req) {
    if (!Core_IsStepping()) return req.Fail("Pause before reading a profile");
    Core_RunOnCPUThread([&] {
        using namespace NativeXmbProfile;
        auto &j = req.Respond();
        j.writeBool("enabled",enabled);
        j.writeFloat("instructions",(double)total); j.writeFloat("outsideRam",(double)outside);
        j.writeFloat("saturated",(double)saturated); j.writeFloat("interpreterInclusiveHostNs",(double)interpreterNs);
        j.writeFloat("droppedEdges",(double)droppedEdges); j.writeFloat("droppedServices",(double)droppedServices);
        j.pushArray("opcodes"); for (u64 count : opCounts) j.writeFloat((double)count); j.pop();
        j.pushArray("pcs");
        u32 visited = 0, exported = 0;
        for (u32 i=0; i<pcCounts.size(); ++i) if (pcCounts[i]) {
            ++visited;
            if (exported < 262144) {
                j.pushArray(); j.writeUint(0x08000000u + (i<<2)); j.writeUint(pcCounts[i]); j.pop(); ++exported;
            }
        }
        j.pop(); j.writeUint("visitedPcs",visited); j.writeUint("exportedPcs",exported);
        j.pushArray("indirectEdges");
        for (const auto &pair : edges) {
            j.pushArray(); j.writeUint((u32)(pair.first>>32)); j.writeUint((u32)pair.first); j.writeFloat((double)pair.second); j.pop();
        }
        j.pop(); j.pushArray("services");
        for (const auto &pair : services) {
            j.pushDict(); j.writeUint("slot",pair.first); j.writeUint("nid",pair.second.nid);
            j.writeString("name",pair.second.name); j.writeFloat("calls",(double)pair.second.calls);
            j.writeFloat("inclusiveHostNs",(double)pair.second.ns); j.pop();
        }
        j.pop();
    });
}
'''


def render(root):
    from xmb_build import git
    original={n:git(root,'show','HEAD:'+n)+'\n' for n in FILES}
    tables=replace_once(original[FILES[0]],'#include "JitCommon/JitCommon.h"',
        '#include "JitCommon/JitCommon.h"\n#include "Core/MIPS/NativeXmbProfile.h"')
    tables=replace_once(tables,'\t\t\tconst int cycles = ExecInstruction(mips, op);',
        '\t\t\tNativeXmbProfile::Instruction(mips, pc, op.encoding);\n\t\t\tconst int cycles = ExecInstruction(mips, op);')
    tables=replace_once(tables,'\t\t\tInterpretInstruction(mips, instr, op);',
        '\t\t\tNativeXmbProfile::Instruction(mips, pc, op.encoding);\n\t\t\tInterpretInstruction(mips, instr, op);')
    tables=replace_once(tables,'int MIPSInterpret_RunUntil(MIPSState *mips, u64 globalTicks) {',
        'int MIPSInterpret_RunUntil(MIPSState *mips, u64 globalTicks) {\n\tNativeXmbProfile::InterpreterScope profileScope(mips);')
    interp=replace_once(original[FILES[1]],'#include "Core/HW/MMIO.h"',
        '#include "Core/HW/MMIO.h"\n#include "Core/MIPS/NativeXmbProfile.h"')
    interp=replace_once(interp,'\tMIPSOpcode op = ReadExecutedOp(*mips->space, mips->pc);',
        '\tMIPSOpcode op = ReadExecutedOp(*mips->space, mips->pc);\n\tNativeXmbProfile::Instruction(mips, mips->pc, op.encoding);')
    hle=replace_once(original[FILES[2]],'#include "Core/HLE/HLE.h"',
        '#include "Core/HLE/HLE.h"\n#include "Core/MIPS/NativeXmbProfile.h"')
    hle=replace_once(hle,'\tconst HLEFunction *info = GetSyscallFunctionData(op, pc);',
        '\tconst HLEFunction *info = GetSyscallFunctionData(op, pc);\n\tNativeXmbProfile::ServiceScope profileScope((op.encoding >> 6) & 0xfffffu, info);')
    ws=replace_once(original[FILES[3]],'#include "Core/Reporting.h"',
        '#include "Core/Reporting.h"\n#include "Core/MIPS/NativeXmbProfile.h"\n'+PROFILE_QUERY)
    ws=replace_once(ws,'\tmap["cpu.status"] = &WebSocketCPUStatus;',
        '\tmap["cpu.status"] = &WebSocketCPUStatus;\n\tmap["native.xmb.profile.start"] = &NativeXmbProfileStart;\n\tmap["native.xmb.profile.read"] = &NativeXmbProfileRead;')
    ui=replace_once(original[FILES[4]],'\t\tboot_filename = g_Config.nandRootDirectory / "flash0/vsh/module/vshmain.prx";',
        '\t\tboot_filename = g_Config.nandRootDirectory / "flash0/vsh/module/vshmain.prx";\n\t\tskipLogo = true; // Dedicated XMB entry: firmware goes directly to EmuScreen.')
    # The private target always boots XMB; retain all upstream notices and About.
    win=replace_once(original[FILES[5]],'\t\tMainWindow::SetWindowTitle(winTitle.c_str());',
        '\t\tMainWindow::SetWindowTitle(L"PSP XMB");')
    return {FILES[0]:tables.encode(),FILES[1]:interp.encode(),FILES[2]:hle.encode(),FILES[3]:ws.encode(),
            FILES[4]:ui.encode(),FILES[5]:win.encode(),HEADER:PROFILE_HEADER.encode()}


def validate_overlay(root,path):
    r=json.loads(path.read_bytes())
    if r.get('schema')!='psprecomp.xmb-delivery-overlay.v1':raise ValueError('Unexpected delivery overlay')
    if r.get('injected_wrong_return') is not False or r.get('injected_wrong_store') is not False:
        raise ValueError('Delivery overlay cannot select an injected build')
    checked(Path(r['generator']['path']),r['generator']['sha256'])
    for name,data in render(root).items():checked(root/name,hashlib.sha256(data).hexdigest())
    return r


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-root',type=Path,required=True);p.add_argument('--output',type=Path)
    p.add_argument('--restore-overlay',type=Path);args=p.parse_args()
    from xmb_build import git,validate_source
    try:
        root=args.source_root.resolve(strict=True)
        if args.restore_overlay:
            validate_overlay(root,args.restore_overlay)
            for name in FILES:(root/name).write_text(git(root,'show','HEAD:'+name)+'\n',encoding='utf-8',newline='\n')
            (root/HEADER).unlink();validate_source(root);print('Restored pinned source; retained delivery evidence');return 0
        validate_source(root)
        if args.output is None or (root/HEADER).exists():raise ValueError('Supply a fresh output and clean source')
        out=args.output.resolve()
        if out.exists() or out==root or root in out.parents or out in root.parents:raise ValueError('Output must be fresh and separate from source')
        files=render(root);out.mkdir(parents=True);(out/'generator.py').write_bytes(Path(__file__).read_bytes())
        for name,data in files.items():
            target=out/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data);(root/name).write_bytes(data)
        write(out/'receipt.json',{'schema':'psprecomp.xmb-delivery-overlay.v1','generator':pin(out/'generator.py'),
              'injected_wrong_return':False,'injected_wrong_store':False,'files':[pin(out/n) for n in files],
              'guest_service_or_clock_behavior_changed':False,'profiler_enabled_by_default':False})
        print(json.dumps({'overlay':str(out/'receipt.json'),'files':len(files)}));return 0
    except Exception as exc:print(type(exc).__name__+': '+str(exc));return 2


if __name__=='__main__':raise SystemExit(main())
