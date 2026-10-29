# SPDX-License-Identifier: GPL-3.0-only
"""Bounded address evidence for an explicitly selected developer capture.

Call apply(files) after apply_cpu_policy(files, 'capture'); pin this generator
with that overlay. Only NativeXmbAot.inl and CPUCoreSubscriber.cpp change. No
guard condition, return, existing counter, memory access or guest effect changes.
The original CPU-thread profile boundary reads the observations; profile start
resets only these new counters, and disabled profiling collects nothing.

Rows group (PC, size, alignment), retaining first/min/max actual Data() arguments.
These are guarded-span starts: merge instructions may supply effectiveAddress&~3.
Counts describe guard attempts, including retries after partial native prefixes,
not retired instructions or necessarily distinct interpreter fallbacks. Neither
the first address nor the min/max range establishes every accessed memory domain.

The existing Data() and profile boundaries derive from the pinned PPSSPP-based
PSPRecomp generator (GPL-3.0-only combined experiment). The selected donor remains
31e94fcf68e55d4794e436236dfcde10c817c0fb. No donor instruction semantics are copied
or replaced by this observer.
"""
from xmb_native_leaf import replace_once


CAPACITY = 64
ROW = '''struct DataGuardRejectRow {
    u32 pc, firstGuardAddress, minGuardAddress, maxGuardAddress, size, alignment;
    u64 attempts;
};
'''

OBSERVE = ROW + f'''
DataGuardRejectRow dataGuardRejectRows[{CAPACITY}]{{}};
u32 dataGuardRejectUsed=0;
u64 dataGuardObservedAttempts=0, dataGuardDroppedAttempts=0;
void ResetDataGuardObservations() {{
    dataGuardRejectUsed=0; dataGuardObservedAttempts=0; dataGuardDroppedAttempts=0;
    for (auto &row:dataGuardRejectRows) row={{}};
}}
static void ObserveDataGuardReject(MIPSState *mips,u32 addr,u32 size,u32 alignment) {{
    if (!NativeXmbProfile::enabled) return;
    ++dataGuardObservedAttempts;
    for (u32 i=0;i<dataGuardRejectUsed;++i) {{
        auto &row=dataGuardRejectRows[i];
        if (row.pc==mips->pc && row.size==size && row.alignment==alignment) {{
            ++row.attempts;
            if (addr<row.minGuardAddress) row.minGuardAddress=addr;
            if (addr>row.maxGuardAddress) row.maxGuardAddress=addr;
            return;
        }}
    }}
    if (dataGuardRejectUsed=={CAPACITY}) {{ ++dataGuardDroppedAttempts; return; }}
    dataGuardRejectRows[dataGuardRejectUsed++]={{mips->pc,addr,addr,addr,size,alignment,1}};
}}
'''

DECLARATIONS = ('namespace NativeXmbAot {\n' + ROW +
                f'extern DataGuardRejectRow dataGuardRejectRows[{CAPACITY}];\n'
                'extern u32 dataGuardRejectUsed;\n'
                'extern u64 dataGuardObservedAttempts, dataGuardDroppedAttempts;\n'
                'void ResetDataGuardObservations();\n}\n')

REPORT = f'''
        j.pushDict("nativeDataGuardRejects");
        j.writeString("scope","capture-only scalar AOT Data() rejections; guard attempts, not retired instructions");
        j.writeString("addressKind","actual guarded-span starts; merges may use effectiveAddress&~3; first/min/max do not establish every accessed domain");
        j.writeUint("capacity",{CAPACITY});
        j.writeBool("profileEnabled",enabled);
        j.writeUint("used",NativeXmbAot::dataGuardRejectUsed);
        j.writeFloat("observedAttempts",(double)NativeXmbAot::dataGuardObservedAttempts);
        j.writeFloat("droppedAttempts",(double)NativeXmbAot::dataGuardDroppedAttempts);
        j.pushArray("rows");
        for (u32 i=0;i<NativeXmbAot::dataGuardRejectUsed;++i) {{
            const auto &row=NativeXmbAot::dataGuardRejectRows[i];
            j.pushDict(); j.writeUint("pc",row.pc);
            j.writeUint("firstGuardAddress",row.firstGuardAddress);
            j.writeUint("minGuardAddress",row.minGuardAddress);
            j.writeUint("maxGuardAddress",row.maxGuardAddress);
            j.writeUint("size",row.size); j.writeUint("alignment",row.alignment);
            j.writeFloat("attempts",(double)row.attempts); j.pop();
        }}
        j.pop(); j.pop();'''


def apply(files):
    """Add capture-only evidence while preserving the existing Data bool path."""
    files = dict(files)
    policy = files['Core/MIPS/MIPSTables.cpp'].decode()
    if policy.count('extern const char *const name = "capture";') != 1:
        raise ValueError('Data-guard observations require explicit capture CPU policy')
    name = 'Core/MIPS/NativeXmbAot.inl'
    text = files[name].decode()
    if 'struct DataGuardRejectRow {' in text:
        raise ValueError('Data-guard observations already selected')
    anchor = 'static bool Data(MIPSState *mips,u32 addr,u32 size,u32 alignment) {'
    text = replace_once(text, anchor, OBSERVE + '\n' + anchor)
    text = replace_once(text, '        ++unsupportedData; return false;',
                        '        ObserveDataGuardReject(mips,addr,size,alignment);\n'
                        '        ++unsupportedData; return false;')
    files[name] = text.encode()
    name = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    text = files[name].decode()
    anchor = 'namespace NativeXmbAot { extern u64 instructions, unsupportedData, codeMisses; }'
    text = replace_once(text, anchor, anchor + '\n' + DECLARATIONS)
    anchor = '        total = outside = saturated = interpreterNs = droppedEdges = droppedServices = 0;'
    text = replace_once(text, anchor, anchor + '\n        NativeXmbAot::ResetDataGuardObservations();')
    anchor = 'j.writeFloat("nativeUnsupportedData",(double)NativeXmbAot::unsupportedData);'
    text = replace_once(text, anchor, anchor + REPORT)
    files[name] = text.encode()
    return files
