# SPDX-License-Identifier: GPL-3.0-only
"""Execute the emitted CPU admission policy around actual donor control flow.

These bounded native mocks test policy, not Allegrex semantics or a game. The
checked/fast loops, base dispatch, stepping, backend selection, AOT entry lookup
and emitted policy namespace come from apply_cpu_policy's actual output. Memory,
instruction semantics, timing and one compiled group are explicit test doubles.

Run in an MSVC developer environment, for example:
  python -B tools/pspref/game_runtime_policy_test.py --donor-root <private-checkout>
PSPLLR_POLICY_DONOR_ROOT and PSPLLR_POLICY_CXX are equivalent environment inputs.
No donor tree is searched, modified or built; all tiny build outputs are private
temporary files. An omitted donor root skips these optional integration tests.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

from game_runtime_policy import POLICIES, apply_cpu_policy, apply_headless_report


# The retained headless02 receipt selects Community/v143/14.41.34120/x64.
# vcvars must already have supplied INCLUDE/LIB; this file never starts a shell.
DEFAULT_CXX = Path('C:/Program Files/Microsoft Visual Studio/2022/Community/VC/'
                   'Tools/MSVC/14.41.34120/bin/Hostx64/x64/cl.exe')
INPUTS = ('Core/MIPS/NativeXmbAot.inl', 'Core/MIPS/MIPSTables.cpp',
          'Core/MIPS/Interpreter.cpp', 'Core/MIPS/MIPS.cpp',
          'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp', 'headless/Headless.cpp')


def definition(text, signature):
    """Extract one real C++ definition, ignoring braces in comments/literals."""
    if text.count(signature) != 1:
        raise ValueError('Expected one pinned definition: ' + signature)
    start = text.index(signature)
    opening = text.index('{', start)
    # The selected pinned functions have ordinary quoted literals, not raw ones.
    tokens = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|'
                        r"'(?:\\.|[^'\\])*'|[{}]")
    depth = 0
    for match in tokens.finditer(text, opening):
        if match.group() == '{':
            depth += 1
        elif match.group() == '}':
            depth -= 1
            if depth == 0:
                return text[start:match.end()]
    raise ValueError('Unterminated pinned definition: ' + signature)


PREFIX = r'''
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <io.h>
using u16=std::uint16_t; using u32=std::uint32_t; using u64=std::uint64_t;
#define CDECL
#define ERROR_LOG(...) ((void)0)
#define INFO_LOG(...) ((void)0)
#define WARN_LOG(...) ((void)0)
enum { CORE_RUNNING_CPU, CORE_STEPPING_CPU, CORE_RUNTIME_ERROR };
int coreState=CORE_RUNNING_CPU, semanticCalls=0, fetches=0, exception=0;
int jitCalls=0, jitCreates=0; u64 ticks=0;
constexpr u32 kBase=@@BASE@@u;
struct MIPSOpcode { u32 encoding; explicit MIPSOpcode(u32 v):encoding(v){} };
struct MockSpace {
    bool valid=true; u32 word=1, payload=0;
    bool IsValid4AlignedAddress(u32 pc) const { return valid && !(pc&3); }
};
MockSpace memory;
struct MIPSState;
namespace MIPSComp {
struct JitInterface {
    virtual ~JitInterface()=default;
    void RunLoopUntil(u64) { ++jitCalls; }
    void RunDowncount() { ++jitCalls; }
    void UpdateFCR31() {}
};
struct IRInterpreterJit: JitInterface {
    explicit IRInterpreterJit(MIPSState*) { ++jitCreates; }
};
inline bool NativeJitRunsMediaEngine() { return true; }
inline JitInterface *CreateNativeJit(MIPSState*) { ++jitCreates; return new JitInterface; }
}
enum class CPUCore { JIT, JIT_IR, IR_INTERPRETER, INTERPRETER };
struct Parameters { CPUCore cpuCore=CPUCore::INTERPRETER; } parameters;
Parameters &PSP_CoreParameter() { return parameters; }
struct MIPSState {
    u32 pc=kBase, nextPC=kBase+64, r[32]{};
    int downcount=0; bool inDelaySlot=false, media=false;
    MockSpace *space=&memory; MIPSComp::JitInterface *jit=nullptr;
    bool IsMediaEngine() const { return media; }
    void ProcessPendingInvalidates() {}
    void InitRegisters() {}
    void Init(); void UpdateCore(CPUCore); void SingleStep(); int RunLoopUntil(u64);
};
enum class DebugCounter { CPUCORE_SWITCHES };
void IncrementDebugCounter(DebugCounter) {}
void UpdateBlockShadowHook(const MIPSComp::JitInterface*) {}
struct MIPSInfo { int cycles=1; };
using Semantic = void (*)(MIPSState*, MIPSOpcode);
struct MIPSInstruction { Semantic interpret; MIPSInfo flags; };
void Sentinel(MIPSState *m, MIPSOpcode) {
    ++semanticCalls; ++m->r[1]; ++m->space->payload; m->pc+=4;
}
const MIPSInstruction sentinel{&Sentinel,{1}};
const MIPSInstruction *MIPSGetInstruction(MIPSOpcode op) {
    return op.encoding==1 ? &sentinel : nullptr;
}
int ExecInstruction(MIPSState *m, MIPSOpcode op) {
    if (op.encoding!=1) return -1;
    Sentinel(m,op); return 1;
}
MIPSOpcode ReadExecutedOp(MockSpace &space,u32) { ++fetches; return MIPSOpcode(space.word); }
enum class ExecExceptionType { JUMP=1, ILLEGAL=2 };
void Core_ExecException(u32,u32,ExecExceptionType kind) {
    exception=(int)kind; coreState=CORE_RUNTIME_ERROR;
}
void ApplyHostRoundingMode(MIPSState*) {}
void RestoreHostRoundingMode() {}
struct Breakpoints {
    bool exec=false, mem=false, reg=false;
    bool HasBreakPoints() const { return exec; }
    bool NeedsBreakCheckAt(u32) const { return exec; }
    void ExecBreakPoint(u32) { coreState=CORE_STEPPING_CPU; }
    bool HasMemChecks() const { return mem; }
    bool HasRegBreakpoints() const { return reg; }
    u32 GetRegBreakpointMask() const { return reg ? 2u : 0u; }
} g_breakpoints;
bool CheckMemBreakpoints(const MIPSState*,const MIPSInstruction*,MIPSOpcode) {
    if (g_breakpoints.mem) coreState=CORE_STEPPING_CPU;
    return g_breakpoints.mem;
}
bool CheckRegBreakpoints(const MIPSState*,const MIPSInstruction*,MIPSOpcode,u32) {
    if (g_breakpoints.reg) coreState=CORE_STEPPING_CPU;
    return g_breakpoints.reg;
}
namespace NativeXmbProfile {
void Instruction(MIPSState*,u32,u32) {}
struct InterpreterScope { explicit InterpreterScope(MIPSState*) {} };
}
namespace CoreTiming {
void Advance(MIPSState*) { ++ticks; }
u64 GetTicks(MIPSState*) { return ticks; }
}
// Keep a duplicate descriptor to inspect the actual report after its fclose.
// All report writes use an anonymous CRT temporary file, never the mock path.
struct Path { explicit Path(const char*) {} explicit Path(const std::string&) {} };
FILE *reportReader=nullptr; int reportOpens=0;
namespace File {
FILE *OpenCFile(const Path&,const char*) {
    ++reportOpens;
    FILE *out=std::tmpfile();
    if (!out) return nullptr;
    const int copy=_dup(_fileno(out));
    if (copy<0) { std::fclose(out); return nullptr; }
    reportReader=_fdopen(copy,"rb");
    if (!reportReader) { _close(copy); std::fclose(out); return nullptr; }
    return out;
}
}
struct ThreadManager { void Teardown() {} } g_threadManager;
'''


NATIVE_MOCK = r'''
namespace NativeXmbAot {
@@RESULT@@;
bool metadataReady=false, available=false, guardFails=false;
u64 instructions=0, totalNativeInstructions=0, unsupportedData=0, codeMisses=0;
static Result Group(MIPSState *m,IRBlockState&,bool) {
    if (guardFails) return {};
    ++instructions; ++m->r[1]; ++m->space->payload; m->pc+=4; --m->downcount;
    return {true,true,false};
}
using Entry=Result (*)(MIPSState*,IRBlockState&,bool);
Entry nativeEntries[2]={nullptr,&Group};
u16 entryPage[1024]{};
const u16 *nativeEntryPages[@@PAGES@@]{};
void PrepareMetadata() {
    metadataReady=true;
    entryPage[0]=available ? 1 : 0;
    nativeEntryPages[0]=entryPage;
}
@@RUN@@
}
'''


MAIN = r'''
int policyLinkProbe();
static int failure(const char *message) { std::fprintf(stderr,"%s\n",message); return 1; }
#define REQUIRE(c,m) do { if (!(c)) return failure(m); } while (false)
int main(int argc,char **argv) {
    if (argc!=2) return failure("one scenario required");
    const std::string scenario=argv[1];
    const bool production=std::string(PspllrCpuPolicy::name)=="aot-only";
    const bool reference=std::string(PspllrCpuPolicy::name)=="reference";
    REQUIRE(policyLinkProbe()==0,"policy namespace must link across translation units");
    MIPSState m;
    if (scenario.find("report-")==0) {
        const bool noEnvironment=scenario.find("noenv")!=std::string::npos;
        const bool coverage=scenario.find("coverage")!=std::string::npos;
        const bool backend=scenario.find("backend")!=std::string::npos;
        REQUIRE(_putenv_s("PSPLLR_CPU_REPORT",noEnvironment ? "" : "mock-report")==0,
                "failed to set process-local report environment");
        if (coverage) {
            PspllrCpuPolicy::rejected=true; PspllrCpuPolicy::rejectedPC=kBase;
            coreState=CORE_RUNTIME_ERROR;
        }
        if (backend) {
            parameters.cpuCore=CPUCore::JIT;
            MIPSComp::JitInterface dummy; m.jit=&dummy;
            m.RunLoopUntil(0); m.jit=nullptr;
            REQUIRE(PspllrCpuPolicy::backendRejected && !PspllrCpuPolicy::rejected &&
                    coreState==CORE_RUNTIME_ERROR && !jitCalls,
                    "backend-only rejection was not retained independently");
        }
        const int result=ReportMainTail();
        REQUIRE(result==((coverage || backend) ? 1 : 0),
                "headless report tail returned success after rejection");
        if (noEnvironment) {
            REQUIRE(!reportReader && reportOpens==0,"report opened a file without a path");
        } else {
            REQUIRE(reportReader && reportOpens==1,"requested terminal report missing");
            REQUIRE(std::fseek(reportReader,0,SEEK_SET)==0,"report seek failed");
            char content[4096]{};
            const auto bytes=std::fread(content,1,sizeof(content)-1,reportReader);
            REQUIRE(bytes>0 && !std::ferror(reportReader),"terminal report unreadable");
            REQUIRE(std::fclose(reportReader)==0,"report reader close failed");
            std::fputs(content,stdout);
        }
        return 0;
    }
    if (scenario=="init" || scenario=="init-me") {
        m.media=scenario=="init-me"; parameters.cpuCore=CPUCore::JIT;
        m.Init();
        REQUIRE(parameters.cpuCore==CPUCore::INTERPRETER && !m.jit && !jitCreates,
                "Init selected a JIT/IR interpreter"); return 0;
    }
    if (scenario=="update") {
        m.UpdateCore(CPUCore::JIT);
        REQUIRE(parameters.cpuCore==CPUCore::INTERPRETER && !m.jit && !jitCreates,
                "UpdateCore selected a JIT/IR interpreter"); return 0;
    }
    if (scenario=="backend" || scenario=="backend-ir") {
        parameters.cpuCore=scenario=="backend" ? CPUCore::JIT : CPUCore::IR_INTERPRETER;
        MIPSComp::JitInterface dummy; m.jit=&dummy;
        m.RunLoopUntil(0);
        REQUIRE(coreState==CORE_RUNTIME_ERROR && !jitCalls && !semanticCalls,
                "altered backend executed"); return 0;
    }
    const bool native=scenario=="native-fast" || scenario=="native-checked";
    const bool guard=scenario=="guard-fast" || scenario=="guard-checked";
    NativeXmbAot::available=native || guard;
    NativeXmbAot::guardFails=guard;
    if (scenario=="delay" || scenario=="state-delay") m.inDelaySlot=true;
    if (scenario=="media") m.media=true;
    if (scenario=="invalid-fast" || scenario=="invalid-checked") memory.valid=false;
    if (scenario=="decode-fast" || scenario=="decode-checked") memory.word=2;
    if (scenario=="breakpoint") g_breakpoints.exec=true;
    if (scenario=="memcheck") g_breakpoints.mem=true;
    if (scenario=="regcheck") g_breakpoints.reg=true;
    if (scenario=="single" || scenario=="delay") MIPS_InterpretSingleStep(&m);
    else if (scenario=="state-delay") m.SingleStep();
    else if (scenario=="direct") MIPSInterpret(&m,MIPSOpcode(1));
    else if (scenario=="trampoline") MIPSInterpretTrampoline(1,&m);
    else if (scenario=="base") InterpretInstruction(&m,&sentinel,MIPSOpcode(1));
    else if (scenario=="media") MIPSInterpret_RunDowncount(&m);
    else if (scenario.find("checked")!=std::string::npos || scenario=="breakpoint" ||
             scenario=="memcheck" || scenario=="regcheck") RunUntilDowncountZeroWithChecks(&m,10);
    else RunUntilDowncountZeroFast(&m);

    if (scenario=="invalid-fast" || scenario=="invalid-checked") {
        REQUIRE(exception==(int)ExecExceptionType::JUMP && !PspllrCpuPolicy::rejected &&
                !semanticCalls && !PspllrCpuPolicy::interpreterDispatches,
                "invalid fetch priority/counter changed"); return 0;
    }
    if (scenario=="breakpoint" || scenario=="memcheck" || scenario=="regcheck") {
        REQUIRE(coreState==CORE_STEPPING_CPU && !PspllrCpuPolicy::rejected &&
                !semanticCalls && !PspllrCpuPolicy::interpreterDispatches,
                "breakpoint priority/counter changed"); return 0;
    }
    if (native && !reference) {
        REQUIRE(m.r[1]==1 && memory.payload==1 && NativeXmbAot::instructions==1 &&
                !semanticCalls && !PspllrCpuPolicy::interpreterDispatches &&
                !PspllrCpuPolicy::rejected,"native path entered interpreter or lost effects");
        return 0;
    }
    if (production) {
        REQUIRE(!semanticCalls && !PspllrCpuPolicy::interpreterDispatches,
                "interpreter entered: original rejection probe failed");
        REQUIRE(coreState==CORE_RUNTIME_ERROR && PspllrCpuPolicy::rejected &&
                PspllrCpuPolicy::rejectedPC==kBase,"missing coverage did not fail closed");
        REQUIRE(m.pc==kBase && m.r[1]==0 && memory.payload==0 && m.downcount==0 &&
                m.nextPC==kBase+64,"rejection changed guest state");
        REQUIRE(m.inDelaySlot==(scenario=="delay" || scenario=="state-delay"),
                "rejection changed delay slot"); return 0;
    }
    if (scenario=="decode-fast" || scenario=="decode-checked") {
        REQUIRE(exception==(int)ExecExceptionType::ILLEGAL && !semanticCalls &&
                !PspllrCpuPolicy::interpreterDispatches,"failed decode counted a dispatch");
        return 0;
    }
    REQUIRE(semanticCalls==1 && PspllrCpuPolicy::interpreterDispatches==1 &&
            m.r[1]==1 && memory.payload==1 && !PspllrCpuPolicy::rejected,
            "explicit capture/reference failed to interpret once");
    if (reference) REQUIRE(!NativeXmbAot::instructions,"reference executed native group");
    return 0;
}
'''


def harness(files, remove_fast_gate=False):
    tables = files['Core/MIPS/MIPSTables.cpp'].decode()
    interpreter = files['Core/MIPS/Interpreter.cpp'].decode()
    state = files['Core/MIPS/MIPS.cpp'].decode()
    aot = files['Core/MIPS/NativeXmbAot.inl'].decode()
    run = definition(aot, 'static Result Run(MIPSState *mips,IRBlockState &block,bool checks) {')
    bounds = re.search(r'pc<(\d+)u \|\| pc>=(\d+)u', run)
    if not bounds:
        raise ValueError('Expected pinned AOT entry-index bounds')
    low, high = map(int, bounds.groups())
    if not 0 < high - low <= 32 * 1024 * 1024 or low & 4095:
        raise ValueError('Unbounded or unaligned native lookup fixture')
    prefix = PREFIX.replace('@@BASE@@', str(low))
    block = definition(tables, 'struct IRBlockState {') + ';\n'
    # Only instruction semantics and whether a block ends are mocked.
    block += 'bool StepIRBlock(IRBlockState&,const MIPSState*,MIPSOpcode,u32) { return true; }\n'
    native = NATIVE_MOCK.replace('@@RESULT@@', definition(aot, 'struct Result {'))
    native = native.replace('@@PAGES@@', str((high - low + 4095) // 4096)).replace('@@RUN@@', run)
    policy = definition(tables, 'namespace PspllrCpuPolicy {')
    signatures = [
        'static bool CheckExecBreakpoints(const MIPSState *mips, u32 pc) {',
        'static inline void InterpretInstruction(MIPSState *mips, const MIPSInstruction *instr, MIPSOpcode op) {',
        'inline int GetInstructionCycleEstimate(const MIPSInstruction *instr) {',
        'void MIPSInterpret(MIPSState *mips, MIPSOpcode op) {',
        'void CDECL MIPSInterpretTrampoline(u32 op, MIPSState *mips) {',
        'static void RunUntilDowncountZeroFast(MIPSState *mips) {',
        'static void RunUntilDowncountZeroWithChecks(MIPSState *mips, u64 globalTicks) {',
        'int MIPSInterpret_RunUntil(MIPSState *mips, u64 globalTicks) {',
        'void MIPSInterpret_RunDowncount(MIPSState *mips) {',
    ]
    bodies = [definition(tables, signature) for signature in signatures]
    if remove_fast_gate:
        gate = '\t\t\tif (!PspllrCpuPolicy::PermitInterpretation(mips)) return;\n'
        fast = 5
        if bodies[fast].count(gate) != 1:
            raise ValueError('Expected one actual fast-loop admission gate')
        bodies[fast] = bodies[fast].replace(gate, '')
    bodies += [definition(interpreter, 'int MIPS_InterpretSingleStep(MIPSState *mips) {')]
    bodies += [definition(state, signature) for signature in (
        'void MIPSState::Init() {', 'void MIPSState::UpdateCore(CPUCore desired) {',
        'void MIPSState::SingleStep() {', 'int MIPSState::RunLoopUntil(u64 globalTicks) {')]
    subscriber = files['Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'].decode()
    declaration = definition(subscriber, 'namespace PspllrCpuPolicy {')
    probe = ('#include <cstdint>\nusing u64=std::uint64_t;using u32=std::uint32_t;\n' +
             declaration + '\nint policyLinkProbe() { return PspllrCpuPolicy::name ? 0 : 1; }\n')
    headless = files['headless/Headless.cpp'].decode()
    report = definition(headless, 'static bool PspllrWriteCpuReport(const char *phase = "exit") {')
    tail_start = headless.rindex('\tg_threadManager.Teardown();')
    tail_end = headless.index('\treturn retval;', tail_start) + len('\treturn retval;')
    tail = ('static int ReportMainTail() { int retval=0;\n' +
            headless[tail_start:tail_end] + '\n}\n')
    return '\n'.join([prefix, block, native, policy, *bodies, report, tail, MAIN]), probe


class NativePolicyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = os.environ.get('PSPLLR_POLICY_DONOR_ROOT')
        if not root:
            raise unittest.SkipTest('Set PSPLLR_POLICY_DONOR_ROOT or --donor-root for native policy integration')
        cls.donor = Path(root).resolve(strict=True)
        cls.files = {name: (cls.donor / name).read_bytes() for name in INPUTS}
        native_run = definition(cls.files['Core/MIPS/NativeXmbAot.inl'].decode(),
                                'static Result Run(MIPSState *mips,IRBlockState &block,bool checks) {')
        bounds = re.search(r'pc<(\d+)u \|\| pc>=(\d+)u', native_run)
        if not bounds:
            raise ValueError('Expected pinned AOT entry-index bounds')
        cls.native_base = int(bounds.group(1))
        cls.compiler = Path(os.environ.get('PSPLLR_POLICY_CXX', str(DEFAULT_CXX))).resolve(strict=True)
        cls.temporary = tempfile.TemporaryDirectory(prefix='pspllr-cpu-policy-')
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.output = Path(cls.temporary.name)
        cls.executables = {}

    def executable(self, policy, negative=False):
        key = policy + ('-missing-fast-gate' if negative else '')
        if key not in self.executables:
            transformed = apply_headless_report(apply_cpu_policy(self.files, policy))
            source, probe = harness(transformed, negative)
            folder = self.output / key
            folder.mkdir()
            cpp, link_cpp, exe = folder / 'policy.cpp', folder / 'link_probe.cpp', folder / 'policy.exe'
            cpp.write_text(source, encoding='utf-8')
            link_cpp.write_text(probe, encoding='utf-8')
            result = subprocess.run([str(self.compiler), '/nologo', '/std:c++17', '/EHsc', '/Od',
                                     str(cpp), str(link_cpp), '/Fe:' + str(exe),
                                     '/link', '/INCREMENTAL:NO'], cwd=folder, capture_output=True,
                                    text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.executables[key] = exe
        return self.executables[key]

    def probe(self, policy, scenario, negative=False):
        exe = self.executable(policy, negative)
        return subprocess.run([str(exe), scenario], cwd=exe.parent, capture_output=True,
                              text=True, encoding='utf-8', errors='replace', timeout=10)

    def check(self, policy, scenarios):
        for scenario in scenarios:
            with self.subTest(policy=policy, scenario=scenario):
                result = self.probe(policy, scenario)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_production_never_interprets_fallback_or_other_entry(self):
        self.check('aot-only', ('fast', 'checked', 'single', 'delay', 'state-delay',
                                'direct', 'trampoline', 'base', 'media',
                                'guard-fast', 'guard-checked', 'decode-fast', 'decode-checked'))

    def test_native_lookup_executes_without_interpreter_dispatch(self):
        for policy in ('aot-only', 'aot-with-residual', 'capture'):
            self.check(policy, ('native-fast', 'native-checked'))

    def test_capture_and_reference_are_explicit_and_count_real_dispatch(self):
        for policy in ('aot-with-residual', 'capture', 'reference'):
            self.check(policy, ('fast', 'checked', 'single', 'delay', 'state-delay',
                                'direct', 'trampoline', 'base', 'media',
                                'decode-fast', 'decode-checked'))
        self.check('reference', ('native-fast', 'native-checked'))

    def test_fetch_and_checked_breakpoint_priority_is_preserved(self):
        for policy in POLICIES:
            self.check(policy, ('invalid-fast', 'invalid-checked', 'breakpoint', 'memcheck', 'regcheck'))

    def test_backend_init_update_and_altered_driver_cannot_select_jit(self):
        for policy in POLICIES:
            self.check(policy, ('init', 'init-me', 'update', 'backend', 'backend-ir'))

    def test_actual_fast_gate_removal_fails_original_interpretation_probe(self):
        result = self.probe('aot-only', 'fast', negative=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('interpreter entered: original rejection probe failed', result.stderr)

    def test_headless_reports_and_exit_status_keep_coverage_and_backend_rejection(self):
        for reason in ('normal', 'coverage', 'backend'):
            for suffix in ('', '-noenv'):
                with self.subTest(reason=reason, report_path=not suffix):
                    result = self.probe('aot-only', 'report-' + reason + suffix)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    if suffix:
                        self.assertEqual(result.stdout, '')
                    else:
                        report = json.loads(result.stdout)
                        self.assertEqual(report['schema'], 'pspllr.cpu-terminal.v2')
                        self.assertEqual(report['owner'], 'PSPLLR')
                        self.assertEqual(report['cpuPolicy'], 'aot-only')
                        self.assertEqual(report['interpreterDispatches'], 0)
                        self.assertIs(report['aotCoverageRejected'], reason == 'coverage')
                        self.assertIs(report['cpuBackendRejected'], reason == 'backend')
                        self.assertEqual(report['aotRejectedPC'],
                                         self.native_base if reason == 'coverage' else 0)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--donor-root', type=Path)
    parser.add_argument('--compiler', type=Path)
    args, remaining = parser.parse_known_args()
    if args.donor_root:
        os.environ['PSPLLR_POLICY_DONOR_ROOT'] = str(args.donor_root)
    if args.compiler:
        os.environ['PSPLLR_POLICY_CXX'] = str(args.compiler)
    unittest.main(argv=[sys.argv[0], *remaining])
