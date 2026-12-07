# SPDX-License-Identifier: GPL-3.0-only
"""PSPLLR build-selected CPU policy for the adopted native execution domain.

This owns build selection, not a second CPU or kernel. Player builds select
native AOT/HLE with a linked, counted interpreter floor that continues on a
miss. The separately named aot-only QA build stops on a coverage miss.
"""
from xmb_native_leaf import replace_once

POLICIES = ('aot-with-residual', 'aot-only', 'capture', 'reference')

PATH_REPORT = r'''
namespace NativeXmbAot { extern u64 totalNativeInstructions, unsupportedData, codeMisses; }
namespace PspllrCpuPolicy { extern const char *const name; extern u64 interpreterDispatches;
extern u32 rejectedPC; extern bool rejected, backendRejected; }
static bool PspllrWriteCpuReport(const char *phase = "exit") {
    char report[1536];
    const int size = std::snprintf(report, sizeof(report),
        "{\"schema\":\"pspllr.cpu-terminal.v2\",\"owner\":\"PSPLLR\","
        "\"phase\":\"%s\",\"cpuPolicy\":\"%s\",\"fallbackLinked\":true,"
        "\"nativeInstructions\":%llu,\"interpreterDispatches\":%llu,"
        "\"fallbacks\":%llu,\"codeMisses\":%llu,\"unsupportedData\":%llu,"
        "\"aotCoverageRejected\":%s,\"cpuBackendRejected\":%s,\"aotRejectedPC\":%u}\n",
        phase, PspllrCpuPolicy::name,
        (unsigned long long)NativeXmbAot::totalNativeInstructions,
        (unsigned long long)PspllrCpuPolicy::interpreterDispatches,
        (unsigned long long)PspllrCpuPolicy::interpreterDispatches,
        (unsigned long long)NativeXmbAot::codeMisses,
        (unsigned long long)NativeXmbAot::unsupportedData,
        PspllrCpuPolicy::rejected ? "true" : "false",
        PspllrCpuPolicy::backendRejected ? "true" : "false", PspllrCpuPolicy::rejectedPC);
    if (size < 0 || size >= (int)sizeof(report)) return false;
    std::fputs(report, stderr);
    const char *configured = std::getenv("PSPLLR_CPU_REPORT");
    if (!configured || !*configured) return !PspllrCpuPolicy::rejected && !PspllrCpuPolicy::backendRejected;
    std::string path(configured);
    if (!std::strcmp(phase, "startup")) path += ".startup.json";
    FILE *out = File::OpenCFile(Path(path), "wb");
    if (!out) return false;
    const bool written = std::fwrite(report, 1, size, out) == (size_t)size;
    const bool closed = std::fclose(out) == 0;
    return written && closed && !PspllrCpuPolicy::rejected && !PspllrCpuPolicy::backendRejected;
}
'''


def with_cpu_shares(text):
    """Refresh only the CPU report, preserving normal-build report extensions."""
    start = text.index('static bool PspllrWriteCpuReport(')
    end = text.index('\n}\n', start) + 2
    report = text[start:end]
    present = [field in report for field in
               (r'\"nativePercent\":', r'\"interpretedPercent\":')]
    if any(present):
        if all(present):
            return text
        raise ValueError('Incomplete CPU instruction shares in the exit report')
    report = replace_once(report, '    char report[1536];\n', r'''    char report[1536];
    const double instructions = double(NativeXmbAot::totalNativeInstructions) +
                                double(PspllrCpuPolicy::interpreterDispatches);
    // Millionths of one percent: keep JSON decimals independent of the locale.
    // Both counters count executed guest instructions, not blocks or host time.
    const u32 nativeShare = instructions ? u32(
        100000000.0 * double(NativeXmbAot::totalNativeInstructions) / instructions + 0.5) : 0;
    const u32 interpretedShare = instructions ? 100000000U - nativeShare : 0;
''')
    fields = r'''        "\"nativeInstructions\":%llu,\"interpreterDispatches\":%llu,"
'''
    report = replace_once(report, fields, fields + r'''        "\"nativePercent\":%u.%06u,\"interpretedPercent\":%u.%06u,"
''')
    arguments = '''        (unsigned long long)NativeXmbAot::totalNativeInstructions,
        (unsigned long long)PspllrCpuPolicy::interpreterDispatches,
'''
    report = replace_once(report, arguments, arguments + '''        nativeShare / 1000000U, nativeShare % 1000000U,
        interpretedShare / 1000000U, interpretedShare % 1000000U,
''')
    return text[:start] + report + text[end:]


# The legacy exporter and the normal materializer use the same update.
PATH_REPORT = with_cpu_shares(PATH_REPORT)


def apply_cpu_policy(files, policy):
    if policy not in POLICIES:
        raise ValueError('Unknown PSPLLR CPU policy')
    files = dict(files)
    name = 'Core/MIPS/NativeXmbAot.inl'
    text = files[name].decode()
    # A reference build must never execute a generated native group. Keep the
    # linked code for reproducible source identities, but select before Run.
    if policy == 'reference':
        text = replace_once(text,
            'static Result Run(MIPSState *mips,IRBlockState &block,bool checks) {',
            'static Result Run(MIPSState *mips,IRBlockState &block,bool checks) {\n'
            'return {}; // Explicit build-selected CPU reference.\n')
    files[name] = text.encode()
    name = 'Core/MIPS/MIPSTables.cpp'
    text = files[name].decode()
    allow = 'false' if policy == 'aot-only' else 'true'
    text = replace_once(text, '#include "Core/MIPS/NativeXmbAot.inl"',
        '#include "Core/MIPS/NativeXmbAot.inl"\n'
        'namespace PspllrCpuPolicy {\n'
        f'extern const char *const name = "{policy}";\n'
        'u64 interpreterDispatches = 0;\n'
        'u32 rejectedPC = 0; bool rejected = false, backendRejected = false;\n'
        'void RejectBackend(MIPSState *mips) {\n'
        '    backendRejected=true; coreState=CORE_RUNTIME_ERROR;\n'
        '}\n'
        'bool PermitInterpretation(MIPSState *mips) {\n'
        f'    if ({allow}) return true;\n'
        '    rejectedPC=mips->pc; rejected=true;\n'
        '    ERROR_LOG(Log::CPU,"PSPLLR: AOT coverage required at %08x; interpretation disabled",mips->pc);\n'
        '    coreState=CORE_RUNTIME_ERROR; return false;\n'
        '}\n}\n')
    # Preserve invalid-fetch and checked-loop breakpoint priority. The policy
    # runs immediately before either loop records/dispatches a guest instruction.
    hook = ('\t\t\tconst bool wasInDelaySlot = mips->inDelaySlot;\n'
            '\t\t\tNativeXmbProfile::Instruction(mips, pc, op.encoding);')
    if text.count(hook) != 2:
        raise ValueError('Expected both checked and fast CPU admission points')
    text = text.replace(hook,
        '\t\t\tif (!PspllrCpuPolicy::PermitInterpretation(mips)) return;\n' + hook)
    text = replace_once(text, 'const int cycles = ExecInstruction(mips, op);',
        'const int cycles = ExecInstruction(mips, op);\n'
        '\t\t\tif (cycles >= 0) ++PspllrCpuPolicy::interpreterDispatches;')
    # MIPSInterpret is also used outside the run loops (debug stepping and
    # replacement continuations). Guard before decoding, then count at the
    # actual semantic dispatch shared with the checked run loop.
    text = replace_once(text,
        'static inline void InterpretInstruction(MIPSState *mips, const MIPSInstruction *instr, MIPSOpcode op) {',
        'static inline void InterpretInstruction(MIPSState *mips, const MIPSInstruction *instr, MIPSOpcode op) {\n'
        '\tif (!PspllrCpuPolicy::PermitInterpretation(mips)) return;')
    text = replace_once(text, '\t\tinstr->interpret(mips, op);',
        '\t\t++PspllrCpuPolicy::interpreterDispatches;\n\t\tinstr->interpret(mips, op);')
    text = replace_once(text, 'void MIPSInterpret(MIPSState *mips, MIPSOpcode op) {',
        'void MIPSInterpret(MIPSState *mips, MIPSOpcode op) {\n'
        '\tif (!PspllrCpuPolicy::PermitInterpretation(mips)) return;')
    files[name] = text.encode()
    name = 'Core/MIPS/Interpreter.cpp'
    text = files[name].decode()
    text = replace_once(text, 'int MIPS_InterpretSingleStep(MIPSState *mips) {',
        'namespace PspllrCpuPolicy { bool PermitInterpretation(MIPSState *); }\n'
        'int MIPS_InterpretSingleStep(MIPSState *mips) {\n'
        '\tif (!PspllrCpuPolicy::PermitInterpretation(mips)) return 0;')
    files[name] = text.encode()
    name = 'Core/MIPS/MIPS.cpp'
    text = files[name].decode()
    # The donor enum still calls our dispatcher INTERPRETER. Fix its driver at
    # construction/update; config files/debug UI cannot select a JIT around it.
    text = replace_once(text, 'void MIPSState::Init() {',
        'namespace PspllrCpuPolicy { void RejectBackend(MIPSState *); }\n'
        'void MIPSState::Init() {\n'
        '\tPSP_CoreParameter().cpuCore = CPUCore::INTERPRETER; // PSPLLR owns CPU selection.\n')
    text = replace_once(text, 'void MIPSState::UpdateCore(CPUCore desired) {',
        'void MIPSState::UpdateCore(CPUCore desired) {\n'
        '\tdesired = CPUCore::INTERPRETER; // Build-selected PSPLLR CPU policy.\n')
    text = replace_once(text, 'int MIPSState::RunLoopUntil(u64 globalTicks) {',
        'int MIPSState::RunLoopUntil(u64 globalTicks) {\n'
        '\tif (PSP_CoreParameter().cpuCore != CPUCore::INTERPRETER) {\n'
        '\t\tERROR_LOG(Log::CPU,"PSPLLR: non-AOT dispatcher selection rejected");\n'
        '\t\tPspllrCpuPolicy::RejectBackend(this); return 1;\n\t}\n')
    files[name] = text.encode()
    name = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    text = files[name].decode()
    text = replace_once(text,
        'namespace NativeXmbAot { extern u64 instructions, unsupportedData, codeMisses; }',
        'namespace NativeXmbAot { extern u64 instructions, unsupportedData, codeMisses; }\n'
        'namespace PspllrCpuPolicy { extern const char *const name; extern u64 interpreterDispatches; '
        'extern u32 rejectedPC; extern bool rejected, backendRejected; }')
    text = replace_once(text,
        'j.writeFloat("nativeCodeMisses",(double)NativeXmbAot::codeMisses);',
        'j.writeFloat("nativeCodeMisses",(double)NativeXmbAot::codeMisses);\n'
        '        j.writeString("cpuPolicy",PspllrCpuPolicy::name);\n'
        '        j.writeFloat("interpreterDispatches",(double)PspllrCpuPolicy::interpreterDispatches);\n'
        '        j.writeBool("aotCoverageRejected",PspllrCpuPolicy::rejected);\n'
        '        j.writeBool("cpuBackendRejected",PspllrCpuPolicy::backendRejected);\n'
        '        j.writeUint("aotRejectedPC",PspllrCpuPolicy::rejectedPC);')
    # Profile reads require stepping. This bounded status remains readable
    # after an AOT runtime error as well, through the existing CPU-thread queue.
    text = replace_once(text, 'static void NativeXmbProfileStart(DebuggerRequest &req) {',
        'static void PspllrCpuPolicyRead(DebuggerRequest &req) {\n'
        '    Core_RunOnCPUThread([&] {\n'
        '        auto &j=req.Respond();\n'
        '        j.writeString("owner","PSPLLR");\n'
        '        j.writeString("cpuPolicy",PspllrCpuPolicy::name);\n'
        '        j.writeFloat("interpreterDispatches",(double)PspllrCpuPolicy::interpreterDispatches);\n'
        '        j.writeBool("aotCoverageRejected",PspllrCpuPolicy::rejected);\n'
        '        j.writeBool("cpuBackendRejected",PspllrCpuPolicy::backendRejected);\n'
        '        j.writeUint("aotRejectedPC",PspllrCpuPolicy::rejectedPC);\n'
        '        j.writeString("coreState",CoreStateToString(coreState));\n'
        '    });\n}\n'
        'static void NativeXmbProfileStart(DebuggerRequest &req) {')
    text = replace_once(text, '\tmap["native.xmb.profile.read"] = &NativeXmbProfileRead;',
        '\tmap["pspllr.cpu.policy"] = &PspllrCpuPolicyRead;\n'
        '\tmap["native.xmb.profile.read"] = &NativeXmbProfileRead;')
    files[name] = text.encode()
    return files


def apply_presentation(files):
    """Product caption only; donor UI removal and runtime adoption are separate."""
    files = dict(files)
    name = 'Windows/main.cpp'
    text = files[name].decode()
    text = replace_once(text, 'MainWindow::SetWindowTitle(L"PSP XMB");',
        'std::wstring productTitle=L"PSPLLR";\n'
        '\t\tif (!param1.empty()) productTitle.append(L" - ").append(ConvertUTF8ToWString(param1));\n'
        '\t\tMainWindow::SetWindowTitle(productTitle.c_str());')
    files[name] = text.encode()
    return files


def apply_headless_report(files):
    """Retain policy outcome even when a runtime error closes the debug socket."""
    files = dict(files)
    name = 'headless/Headless.cpp'
    text = files[name].decode()
    text = replace_once(text, '#include "Core/MIPS/NativeXmbLive.h"',
        '#include "Core/MIPS/NativeXmbLive.h"\n' + PATH_REPORT)
    text = replace_once(text, '\tg_threadManager.Teardown();\n\n\treturn retval;',
        '\tg_threadManager.Teardown();\n\n'
        '\tif (!PspllrWriteCpuReport()) retval=1;\n'
        '\treturn retval;')
    files[name] = text.encode()
    return files
