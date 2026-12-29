// SPDX-License-Identifier: GPL-3.0-only
// Host counters for optional profiling and diagnostic observations.
#pragma once
#include <array>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include "Core/HLE/HLE.h"
#include "Core/MIPS/MIPS.h"

namespace NativeXmbAot { extern bool observing; void Observe(MIPSState *,u32,u32); }
namespace NativeXmbProfile {
using Clock = std::chrono::steady_clock;
inline bool enabled = false;
// One counter per RAM instruction. An inline array here would put 32 MB of zeros
// in every generated unit's object file and in the executable, so the profile
// start allocates it. Constant initialisation: there is no start-up order to
// depend on. enabled is set only after Allocate succeeds.
using PcCounts = std::array<u32, 0x00800000>;
inline PcCounts *pcCounts = nullptr;
inline bool Allocate() {
    if (!pcCounts) pcCounts = static_cast<PcCounts *>(std::calloc(1, sizeof(PcCounts)));
    return pcCounts != nullptr;
}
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
    if (NativeXmbAot::observing) NativeXmbAot::Observe(mips,pc,op);
    if (!enabled || mips->IsMediaEngine()) return;
    ++total; ++opCounts[op >> 26];
    if (pc >= 0x08000000u && pc < 0x0a000000u && !(pc & 3)) {
        u32 &value = (*pcCounts)[(pc-0x08000000u) >> 2];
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
