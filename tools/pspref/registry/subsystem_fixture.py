#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the isolated original Registry PRX + HLE-provider fixture."""


def source() -> str:
    return r'''// SPDX-License-Identifier: GPL-3.0-or-later
package jpcsp.trace;

import java.io.File;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import jpcsp.Emulator;
import jpcsp.Memory;
import jpcsp.MemoryMap;
import jpcsp.NIDMapper;
import jpcsp.Processor;
import jpcsp.Allegrex.CpuState;
import jpcsp.Allegrex.compiler.RuntimeContext;
import jpcsp.HLE.HLEModuleFunction;
import jpcsp.HLE.HLEModuleManager;
import jpcsp.HLE.Modules;
import jpcsp.HLE.TPointer;
import jpcsp.HLE.kernel.Managers;
import jpcsp.HLE.kernel.managers.SceUidManager;
import jpcsp.HLE.kernel.types.SceKernelThreadInfo;
import jpcsp.HLE.kernel.types.SceModule;
import jpcsp.format.Elf32EntHeader;
import jpcsp.format.Elf32StubHeader;
import jpcsp.util.Utilities;

/**
 * Executes original Registry exports on a real scheduled Jpcsp PSP thread.
 * Only Registry's exact imported dependency stubs may cross to Jpcsp HLE.
 */
public final class RegistrySubsystemReference {
    private static final String OUTPUT = System.getProperty("psprecomp.registry.output");
    private static final String EXPECTED_SHA = System.getProperty("psprecomp.registry.sha256");
    private static final String MODE = System.getProperty("psprecomp.registry.mode", "scheduled");
    private static final String CASE = System.getProperty("psprecomp.registry.case", "empty-root");
    private static final String CALLER_PROFILE = System.getProperty("psprecomp.registry.caller_profile", "vsh");
    private static final int ORIGINAL_EXPORT_TRACE_LIMIT = Integer.getInteger("psprecomp.registry.trace_limit", 400000).intValue();
    private static final int RETURN = 0x0BADF00C;
    private static final int OPEN_NID = 0x92E41280;
    private static final int CLOSE_NID = 0xFA8A5739;
    private static final int PARAM_SIZE = 0x110;
    private static final int HANDLE_OUTPUT_SENTINEL = 0x5A17C0DE;
    private static final int INSTRUCTION_LIMIT = 1000000;
    private static final int[] ringPc = new int[128];
    private static final int[] ringWord = new int[128];
    private static final Map<Integer, ImportCall> imports = new LinkedHashMap<Integer, ImportCall>();
    private static final List<String> importJson = new ArrayList<String>();
    private static final List<String> callJson = new ArrayList<String>();
    private static final List<String> providerJson = new ArrayList<String>();
    private static final List<String> exportJson = new ArrayList<String>();
    private static final List<String> exportAliasJson = new ArrayList<String>();
    private static final Map<Integer, String> exportLibraryByNid = new LinkedHashMap<Integer, String>();
    private static final List<String> compilerFallbackJson = new ArrayList<String>();
    private static final List<String> operationJson = new ArrayList<String>();
    private static final Map<Integer, OperationMarker> operationCallMarkers = new LinkedHashMap<Integer, OperationMarker>();
    private static final Map<Integer, OperationMarker> operationResumeMarkers = new LinkedHashMap<Integer, OperationMarker>();
    private static final Map<String, Boolean> completedOperations = new LinkedHashMap<String, Boolean>();
    private static final List<OperationPlan> operationPlans = new ArrayList<OperationPlan>();
    private static final Map<Integer, Integer> instructionPages = new LinkedHashMap<Integer, Integer>();
    private static final Map<Integer, Integer> helperWords = new LinkedHashMap<Integer, Integer>();
    private static final Map<Integer, String> helperInstructionEvidence = new LinkedHashMap<Integer, String>();
    private static int ringCount;
    private static int instructions;
    private static boolean executingRegistry;
    private static boolean scheduledFixtureRunning;
    private static boolean scheduledFixtureFinished;
    private static boolean helperGuardRecorded;
    private static long scheduledInstructionCount;
    private static long scheduledStartNanos;
    private static int fixtureThreadUid;
    private static int fixtureThreadEntry;
    private static int helperAddress;
    private static int helperSize;
    private static int helperAllocationSize;
    private static int helperMemoryUid;
    private static int helperTerminalPc;
    private static int helperModuleStartCallPc;
    private static int helperModuleStartResumePc;
    private static int helperOpenCallPc;
    private static int helperOpenResumePc;
    private static int helperCloseCallPc;
    private static int helperCloseResumePc;
    private static int helperFrameSize = 0x180;
    private static int helperParamOffset = 0x10;
    private static int helperOutputOffset = 0x134;
    private static int helperModuleStartResultOffset = 0x14C;
    private static int helperOpenResultOffset = 0x140;
    private static int helperHandleOffset = 0x144;
    private static int helperCloseResultOffset = 0x148;
    private static int helperNoResult = 0xDEADBEEF;
    private static int activeGuestPc = -1;
    private static ImportCall activeGuestImport;
    private static int activeProviderResult;
    private static boolean activeProviderResultSeen;
    private static String activeProviderReturnCpu = "null";
    private static String activeProviderEntryCpu = "null";
    private static final List<String> clockEvents = new ArrayList<String>();
    private static String runtimeThreadJson = "null";
    private static String helperCodeCacheJson = "null";
    private static String helperInstructionPolicyJson = "null";
    private static String moduleStartStateJson = "null";
    private static String openStateJson = "null";
    private static String activeOriginalExport;
    private static int activeOriginalExportInstructionCount;
    private static final StringBuilder activeOriginalExportTrace = new StringBuilder();
    private static final List<String> originalExportTraces = new ArrayList<String>();
    private static boolean originalExportTraceTruncated;
    private static long clockBeforeMicros;
    private static int displayPaintsSuppressed;
    private static int displayStepsSuppressed;
    private static String graphicsJson = "{\"guard\":\"RenderingEngineFactory and VideoEngine initialization are fenced\",\"rejected_calls\":0}";
    private static boolean bridging;
    private static int activeProviderNid;
    private static ImportCall activeImport;
    private static boolean providerEntered;
    private static boolean providerReturned;
    private static int registryMutexUid;
    private static int registryMutexProviderResult = Integer.MIN_VALUE;
    private static int registryVplUid;
    private static int registryVplProviderResult = Integer.MIN_VALUE;
    private static boolean reportWritten;
    private static String error;
    private static String dependencyFailureTrace;
    private static String status = "error";
    private static String threadJson = "null";
    private static String moduleJson = "null";
    private static SceModule registryModule;
    private static SceKernelThreadInfo blockedPriorThread;
    private static SceKernelThreadInfo fixtureThread;
    private static CpuState activeProviderCpu;
    private static int activeProviderCallerUid;
    private static ActiveOperation activeOperation;
    private static boolean registryInitGatePassed;
    private static int operationSuccessCount;
    private static int operationErrorCount;
    private static int operationSkippedCount;

    private static final class ImportCall {
        final int address;
        final int nid;
        final String library;
        final HLEModuleFunction function;
        final int syscall;
        final int target;
        ImportCall(int address, int nid, String library, HLEModuleFunction function, int syscall, int target) {
            this.address = address;
            this.nid = nid;
            this.library = library;
            this.function = function;
            this.syscall = syscall;
            this.target = target;
        }
    }

    private static final class OperationMarker {
        final String label;
        final String kind;
        final int paramOffset;
        final int outputOffset;
        final int mode;
        final String conditionOpenLabel;
        OperationMarker(String label, String kind, int paramOffset, int outputOffset, int mode, String conditionOpenLabel) {
            this.label = label;
            this.kind = kind;
            this.paramOffset = paramOffset;
            this.outputOffset = outputOffset;
            this.mode = mode;
            this.conditionOpenLabel = conditionOpenLabel;
        }
    }

    private static final class OperationPlan {
        final String label;
        final String conditionOpenLabel;
        final int resultOffset;
        OperationPlan(String label, String conditionOpenLabel, int resultOffset) {
            this.label = label;
            this.conditionOpenLabel = conditionOpenLabel;
            this.resultOffset = resultOffset;
        }
    }

    private static final class ActiveOperation {
        final OperationMarker marker;
        final int param;
        final int output;
        final int windowAddress;
        final byte[] paramBefore;
        final byte[] windowBefore;
        final int[] args;
        final CpuState entryCpu;
        final String entryBanks;
        final String calleeSavedBefore;
        final int raBefore;
        final int spBefore;
        final int gpBefore;
        final int callPc;
        ActiveOperation(OperationMarker marker, int param, int output, int windowAddress,
                        byte[] paramBefore, byte[] windowBefore, int[] args, CpuState entryCpu,
                        String entryBanks, String calleeSavedBefore, int raBefore, int spBefore, int gpBefore, int callPc) {
            this.marker = marker;
            this.param = param;
            this.output = output;
            this.windowAddress = windowAddress;
            this.paramBefore = paramBefore;
            this.windowBefore = windowBefore;
            this.args = args;
            this.entryCpu = entryCpu;
            this.entryBanks = entryBanks;
            this.calleeSavedBefore = calleeSavedBefore;
            this.raBefore = raBefore;
            this.spBefore = spBefore;
            this.gpBefore = gpBefore;
            this.callPc = callPc;
        }
    }

    private static final class SchedulerHandoffException extends RuntimeException {
        SchedulerHandoffException(String message) { super(message); }
    }

    private RegistrySubsystemReference() { }

    private static String hex(int value) { return String.format("0x%08x", value); }
    /** Used by the private CompilerContext overlay to retain one-to-one
     * instruction traces for the generated helper and original Registry PRX. */
    public static boolean isTraceBoundGuestCode(int lowestAddress, int highestAddress) {
        long lowest = lowestAddress & 0xFFFFFFFFL;
        long highest = highestAddress & 0xFFFFFFFFL;
        if (helperSize > 0) {
            long helperStart = helperAddress & 0xFFFFFFFFL;
            long helperEnd = helperStart + helperSize - 4L;
            if (lowest <= helperEnd && highest >= helperStart) return true;
        }
        if (registryModule != null && registryModule.text_size > 0) {
            long registryStart = registryModule.text_addr & 0xFFFFFFFFL;
            long registryEnd = registryStart + registryModule.text_size - 1L;
            if (lowest <= registryEnd && highest >= registryStart) return true;
        }
        return false;
    }

    private static void beginOriginalExport(String name) {
        if (activeOriginalExport != null) {
            failScheduled("original Registry export trace nested unexpectedly: " + activeOriginalExport + " -> " + name);
            return;
        }
        activeOriginalExport = name;
        activeOriginalExportInstructionCount = 0;
    }

    private static void finishOriginalExport(String expectedName) {
        if (!expectedName.equals(activeOriginalExport)) {
            failScheduled("original Registry export trace returned from " + expectedName + " while active export is " + activeOriginalExport);
            return;
        }
        originalExportTraces.add("{\"export\":" + json(expectedName) + ",\"instruction_count\":" + activeOriginalExportInstructionCount
            + ",\"trace_truncated\":" + originalExportTraceTruncated + ",\"instructions\":[" + activeOriginalExportTrace + "]}");
        activeOriginalExport = null;
        activeOriginalExportInstructionCount = 0;
        activeOriginalExportTrace.setLength(0);
        originalExportTraceTruncated = false;
    }

    private static String registryInitState(String phase) {
        int dataAddress = registryModule == null || registryModule.nsegment < 2 ? 0 : registryModule.segmentaddr[1];
        if (dataAddress == 0 || !ram(dataAddress, 0x74)) {
            return "{\"phase\":" + json(phase) + ",\"data_segment\":" + json(hex(dataAddress)) + ",\"readable\":false}";
        }
        Memory memory = Memory.getInstance();
        registryMutexUid = memory.read32(dataAddress + 0x6C);
        registryVplUid = memory.read32(dataAddress);
        return "{\"phase\":" + json(phase) + ",\"data_segment\":" + json(hex(dataAddress)) + ",\"readable\":true"
            + ",\"mutex_global_offset\":\"0x6c\",\"mutex_global\":" + json(hex(registryMutexUid))
            + ",\"mutex_provider_result\":" + (registryMutexProviderResult == Integer.MIN_VALUE ? "null" : json(hex(registryMutexProviderResult)))
            + ",\"mutex_matches_provider_result\":" + (registryMutexProviderResult == Integer.MIN_VALUE ? "null" : registryMutexUid == registryMutexProviderResult)
            + ",\"vpl_global_offset\":\"0x0\",\"vpl_global\":" + json(hex(registryVplUid))
            + ",\"vpl_provider_result\":" + (registryVplProviderResult == Integer.MIN_VALUE ? "null" : json(hex(registryVplProviderResult)))
            + ",\"vpl_matches_provider_result\":" + (registryVplProviderResult == Integer.MIN_VALUE ? "null" : registryVplUid == registryVplProviderResult)
            + ",\"initialized_global\":" + json(hex(memory.read32(dataAddress + 0x10))) + "}";
    }

    private static String registryInitWitnessJson(int moduleStartResult) {
        String state = registryInitState("pre_open_gate");
        boolean mutexLive = registryMutexUid > 0 && SceUidManager.hasUidPurpose(registryMutexUid, "ThreadMan-Mutex");
        boolean vplLive = registryVplUid > 0 && SceUidManager.hasUidPurpose(registryVplUid, "ThreadMan-Vpl");
        boolean mutexReady = registryMutexProviderResult > 0
            && registryMutexUid == registryMutexProviderResult && mutexLive;
        boolean vplReady = registryVplProviderResult > 0
            && registryVplUid == registryVplProviderResult && vplLive;
        return "{\"module_start_result\":" + json(hex(moduleStartResult))
            + ",\"mutex_global\":" + json(hex(registryMutexUid))
            + ",\"mutex_provider_result\":" + (registryMutexProviderResult == Integer.MIN_VALUE ? "null" : json(hex(registryMutexProviderResult)))
            + ",\"mutex_live_uid_purpose\":" + mutexLive + ",\"mutex_ready\":" + mutexReady
            + ",\"vpl_global\":" + json(hex(registryVplUid))
            + ",\"vpl_provider_result\":" + (registryVplProviderResult == Integer.MIN_VALUE ? "null" : json(hex(registryVplProviderResult)))
            + ",\"vpl_live_uid_purpose\":" + vplLive + ",\"vpl_ready\":" + vplReady
            + ",\"module_state\":" + state + "}";
    }

    private static void recordOriginalExportInstruction(int pc, int opcode, int memoryWord, String instructionClass) {
        ++activeOriginalExportInstructionCount;
        if (activeOriginalExportTrace.length() >= ORIGINAL_EXPORT_TRACE_LIMIT) {
            originalExportTraceTruncated = true;
            return;
        }
        if (activeOriginalExportTrace.length() != 0) activeOriginalExportTrace.append(',');
        CpuState cpu = Emulator.getProcessor().cpu;
        activeOriginalExportTrace.append("{\"pc\":").append(json(hex(pc)))
            .append(",\"opcode\":").append(json(hex(opcode)))
            .append(",\"memory_word\":").append(json(hex(memoryWord)))
            .append(",\"instruction_class\":").append(json(instructionClass))
            .append(",\"v0\":").append(json(hex(cpu._v0)))
            .append(",\"a0\":").append(json(hex(cpu.getRegister(4))))
            .append(",\"a1\":").append(json(hex(cpu.getRegister(5))))
            .append(",\"a2\":").append(json(hex(cpu.getRegister(6))))
            .append(",\"a3\":").append(json(hex(cpu.getRegister(7))))
            .append(",\"ra\":").append(json(hex(cpu._ra)))
            .append(",\"k1\":").append(json(hex(cpu._k1))).append('}');
    }
    private static String currentThreadStateJson() {
        SceKernelThreadInfo thread = Modules.ThreadManForUserModule.getCurrentThread();
        if (thread == null) return "null";
        return "{\"uid\":" + json(hex(thread.uid)) + ",\"status\":" + json(hex(thread.status))
            + ",\"status_name\":" + json(thread.getStatusName()) + "}";
    }
    private static String cpuStateJson(CpuState cpu) {
        return "{\"pc\":" + json(hex(cpu.pc)) + ",\"npc\":" + json(hex(cpu.npc))
            + ",\"ra\":" + json(hex(cpu._ra)) + ",\"sp\":" + json(hex(cpu._sp))
            + ",\"gp\":" + json(hex(cpu._gp)) + ",\"k1\":" + json(hex(cpu._k1)) + "}";
    }
    /** Capture the compiled block's cached CpuState separately from scheduler-selected banks. */
    private static String executionBanksJson(CpuState compiledCpu) {
        Processor processor = Emulator.getProcessor();
        CpuState processorCpu = processor == null ? null : processor.cpu;
        CpuState runtimeCpu = RuntimeContext.cpu;
        CpuState fixtureCpu = fixtureThread == null ? null : fixtureThread.cpuContext;
        Thread javaThread = Thread.currentThread();
        jpcsp.Allegrex.compiler.RuntimeThread runtimeThread = RuntimeContext.getRuntimeThread();
        SceKernelThreadInfo owner = runtimeThread == null ? null : runtimeThread.getThreadInfo();
        SceKernelThreadInfo selected = Modules.ThreadManForUserModule.getCurrentThread();
        return "{\"java_thread_class\":" + json(javaThread.getClass().getName())
            + ",\"java_thread_name\":" + json(javaThread.getName())
            + ",\"java_thread_identity\":" + System.identityHashCode(javaThread)
            + ",\"runtime_thread_owner_uid\":" + json(owner == null ? "null" : hex(owner.uid))
            + ",\"selected_thread_uid\":" + json(selected == null ? "null" : hex(selected.uid))
            + ",\"compiled_cpu_identity\":" + (compiledCpu == null ? "null" : Integer.toString(System.identityHashCode(compiledCpu)))
            + ",\"compiled_cpu\":" + (compiledCpu == null ? "null" : cpuStateJson(compiledCpu))
            + ",\"runtime_cpu_identity\":" + (runtimeCpu == null ? "null" : Integer.toString(System.identityHashCode(runtimeCpu)))
            + ",\"runtime_cpu\":" + (runtimeCpu == null ? "null" : cpuStateJson(runtimeCpu))
            + ",\"processor_cpu_identity\":" + (processorCpu == null ? "null" : Integer.toString(System.identityHashCode(processorCpu)))
            + ",\"processor_cpu\":" + (processorCpu == null ? "null" : cpuStateJson(processorCpu))
            + ",\"fixture_thread_cpu_identity\":" + (fixtureCpu == null ? "null" : Integer.toString(System.identityHashCode(fixtureCpu)))
            + ",\"fixture_thread_cpu\":" + (fixtureCpu == null ? "null" : cpuStateJson(fixtureCpu)) + "}";
    }
    private static String json(String value) {
        if (value == null) return "null";
        return "\"" + value.replace("\\", "\\\\").replace("\"", "\\\"")
            .replace("\r", "\\r").replace("\n", "\\n").replace("\t", "\\t") + "\"";
    }
    private static boolean ram(int address, int length) {
        long physical = address & 0x1FFFFFFFL;
        return physical >= 0x08000000L && physical + length <= 0x0A000000L;
    }
    private static boolean userRam(int address, int length) {
        long physical = address & 0x1FFFFFFFL;
        return physical >= 0x08800000L && physical + length <= 0x0A000000L;
    }
    private static boolean stackPointerInRange(int pointer, int stackAddress, int stackSize) {
        long value = pointer & 0xFFFFFFFFL;
        long start = stackAddress & 0xFFFFFFFFL;
        long end = start + (stackSize & 0xFFFFFFFFL);
        return value >= start && value <= end;
    }
    private static boolean callerStackWindow(int address, int length) {
        if (fixtureThread == null || length <= 0 || !ram(address, length)) return false;
        long start = fixtureThread.getStackAddr() & 0xFFFFFFFFL;
        long end = start + (fixtureThread.stackSize & 0xFFFFFFFFL);
        long windowStart = address & 0xFFFFFFFFL;
        long windowEnd = windowStart + (length & 0xFFFFFFFFL);
        return windowStart >= start && windowEnd <= end;
    }
    private static boolean callerMemoryWindow(int address, int length) {
        return "vsh-created-worker".equals(CALLER_PROFILE)
            ? callerStackWindow(address, length) : userRam(address, length);
    }
    private static boolean registryText(int address) {
        long start = registryModule.text_addr & 0x1FFFFFFFL;
        long end = start + (registryModule.text_size & 0xFFFFFFFFL);
        long pc = address & 0x1FFFFFFFL;
        return pc >= start && pc < end;
    }
    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        java.io.FileInputStream input = new java.io.FileInputStream(file);
        try {
            byte[] buffer = new byte[65536];
            int count;
            while ((count = input.read(buffer)) >= 0) if (count != 0) digest.update(buffer, 0, count);
        } finally { input.close(); }
        StringBuilder result = new StringBuilder();
        for (byte value : digest.digest()) result.append(String.format("%02x", value & 0xFF));
        return result.toString();
    }

    private static int mipsI(int opcode, int rs, int rt, int immediate) {
        return (opcode << 26) | (rs << 21) | (rt << 16) | (immediate & 0xFFFF);
    }
    private static int mipsR(int rs, int rt, int rd, int shift, int function) {
        return (rs << 21) | (rt << 16) | (rd << 11) | (shift << 6) | function;
    }
    private static int emit(List<Integer> words, int word) {
        words.add(word);
        return words.size() - 1;
    }
    private static void emitAddress(List<Integer> words, int register, int address) {
        emit(words, mipsI(15, 0, register, address >>> 16)); // lui
        emit(words, mipsI(13, register, register, address)); // ori
    }
    private static void patchBranch(List<Integer> words, int at, int opcode, int rs, int rt, int target) {
        int displacement = target - at - 1;
        if (displacement < -32768 || displacement > 32767) throw new IllegalStateException("fixture branch target is out of range");
        words.set(at, mipsI(opcode, rs, rt, displacement));
    }
    private static int[] makeHelper(int address, int moduleStart, int open, int close) {
        List<Integer> words = new ArrayList<Integer>();
        emit(words, mipsI(9, 29, 29, -helperFrameSize)); // addiu sp,sp,-frame
        emit(words, mipsI(43, 29, 31, 0x17C)); // sw ra,0x17c(sp)
        emit(words, mipsI(43, 29, 28, 0x178)); // sw gp,0x178(sp)
        emit(words, mipsI(9, 29, 8, helperParamOffset)); // addiu t0,sp,param
        emit(words, mipsI(9, 0, 9, PARAM_SIZE / 4)); // 68 words
        int zeroLoop = words.size();
        emit(words, mipsI(43, 8, 0, 0)); // sw zero,0(t0)
        emit(words, mipsI(9, 8, 8, 4)); // addiu t0,t0,4
        emit(words, mipsI(9, 9, 9, -1)); // addiu t1,t1,-1
        int zeroBranch = emit(words, 0);
        emit(words, 0); // branch delay slot
        patchBranch(words, zeroBranch, 5, 9, 0, zeroLoop); // bne t1,zero,zeroLoop
        emit(words, mipsI(9, 29, 8, helperParamOffset)); // addiu t0,sp,param
        emit(words, mipsI(9, 0, 9, 1)); // addiu t1,zero,1
        emit(words, mipsI(43, 8, 9, 0)); // type=1
        emit(words, mipsI(43, 8, 9, 0x108)); // unknown1=1
        emit(words, mipsI(43, 8, 9, 0x10C)); // unknown2=1
        emit(words, mipsI(9, 29, 8, helperOutputOffset));
        emit(words, mipsI(15, 0, 9, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 9, 9, HANDLE_OUTPUT_SENTINEL & 0xFFFF));
        emit(words, mipsI(43, 8, 9, 0)); // output-word sentinel
        emit(words, mipsI(15, 0, 9, 0xDEAD));
        emit(words, mipsI(13, 9, 9, 0xBEEF)); // sentinel
        emit(words, mipsI(43, 29, 9, helperModuleStartResultOffset));
        emit(words, mipsI(43, 29, 9, helperOpenResultOffset));
        emit(words, mipsI(43, 29, 9, helperHandleOffset));
        emit(words, mipsI(43, 29, 9, helperCloseResultOffset));

        emitAddress(words, 25, moduleStart); // t9=original module_start
        helperModuleStartCallPc = address + words.size() * 4;
        emit(words, mipsR(25, 0, 31, 0, 9)); // jalr ra,t9
        emit(words, 0);
        helperModuleStartResumePc = address + words.size() * 4;
        emit(words, mipsI(43, 29, 2, helperModuleStartResultOffset)); // sw v0,module result
        int skipOpenBranch = emit(words, 0);
        emit(words, 0);

        emit(words, mipsI(9, 29, 4, helperParamOffset)); // a0=RegParam
        emit(words, mipsI(9, 0, 5, 2)); // a1=mode 2
        emit(words, mipsI(9, 29, 6, helperOutputOffset)); // a2=output handle pointer
        emitAddress(words, 25, open);
        helperOpenCallPc = address + words.size() * 4;
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        helperOpenResumePc = address + words.size() * 4;
        emit(words, mipsI(43, 29, 2, helperOpenResultOffset));
        emit(words, mipsI(35, 29, 8, helperOutputOffset)); // lw t0,output(sp)
        emit(words, mipsI(43, 29, 8, helperHandleOffset));
        int skipCloseOnError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(15, 0, 9, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 9, 9, HANDLE_OUTPUT_SENTINEL & 0xFFFF));
        int skipCloseOnUnwrittenOutput = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(9, 8, 4, 0)); // move a0,t0
        emitAddress(words, 25, close);
        helperCloseCallPc = address + words.size() * 4;
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        helperCloseResumePc = address + words.size() * 4;
        emit(words, mipsI(43, 29, 2, helperCloseResultOffset));

        int terminalIndex = words.size();
        patchBranch(words, skipOpenBranch, 5, 2, 0, terminalIndex);
        patchBranch(words, skipCloseOnError, 5, 2, 0, terminalIndex);
        patchBranch(words, skipCloseOnUnwrittenOutput, 4, 8, 9, terminalIndex);
        helperTerminalPc = address + terminalIndex * 4;
        emit(words, (2 << 26) | ((helperTerminalPc >>> 2) & 0x03FFFFFF)); // j terminal
        emit(words, 0);
        helperSize = words.size() * 4;
        int[] result = new int[words.size()];
        helperWords.clear();
        for (int index = 0; index < words.size(); ++index) {
            result[index] = words.get(index);
            helperWords.put(address + index * 4, result[index]);
        }
        return result;
    }

    private static int[] makeHandleLifetimeHelper(int address, int moduleStart, int open, int close) {
        final int frameSize = 0xA00;
        final int moduleResultOffset = 0x838;
        final int resultBase = 0x840;
        final int[] paramOffsets = new int[] { 0x10, 0x160, 0x2B0, 0x400, 0x550, 0x6A0 };
        final String[] openLabels = new String[] { "open_a", "open_b", "open_d", "open_e", "open_c", "invalid_mode_open" };
        final int[] openResultOffsets = new int[openLabels.length];
        final int[] modes = new int[] { 2, 2, 2, 2, 2, 0x7FFFFFFF };
        Map<String, Integer> resultOffsets = new LinkedHashMap<String, Integer>();
        for (int i = 0; i < openLabels.length; ++i) {
            openResultOffsets[i] = resultBase + i * 4;
            resultOffsets.put(openLabels[i], Integer.valueOf(openResultOffsets[i]));
        }

        helperFrameSize = frameSize;
        helperParamOffset = paramOffsets[0];
        helperOutputOffset = paramOffsets[0] + 0x124;
        helperModuleStartResultOffset = moduleResultOffset;
        helperOpenCallPc = helperOpenResumePc = helperCloseCallPc = helperCloseResumePc = -1;
        helperModuleStartCallPc = helperModuleStartResumePc = -1;
        operationCallMarkers.clear();
        operationResumeMarkers.clear();
        operationPlans.clear();
        completedOperations.clear();
        operationJson.clear();
        operationSuccessCount = 0;
        operationErrorCount = 0;
        operationSkippedCount = 0;
        registryInitGatePassed = false;

        List<Integer> words = new ArrayList<Integer>();
        emit(words, mipsI(9, 29, 29, -frameSize));
        emit(words, mipsI(43, 29, 31, frameSize - 8));
        emit(words, mipsI(43, 29, 28, frameSize - 4));
        emit(words, mipsI(9, 29, 8, 0));
        emit(words, mipsI(9, 0, 9, 0x200));
        int zeroLoop = words.size();
        emit(words, mipsI(43, 8, 0, 0));
        emit(words, mipsI(9, 8, 8, 4));
        emit(words, mipsI(9, 9, 9, -1));
        int zeroBranch = emit(words, 0);
        emit(words, 0);
        patchBranch(words, zeroBranch, 5, 9, 0, zeroLoop);

        for (int i = 0; i < paramOffsets.length; ++i) {
            emit(words, mipsI(9, 29, 8, paramOffsets[i]));
            emit(words, mipsI(9, 0, 9, 1));
            emit(words, mipsI(43, 8, 9, 0));
            emit(words, mipsI(43, 8, 9, 0x108));
            emit(words, mipsI(43, 8, 9, 0x10C));
        }

        emitAddress(words, 25, moduleStart);
        helperModuleStartCallPc = address + words.size() * 4;
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        helperModuleStartResumePc = address + words.size() * 4;
        emit(words, mipsI(43, 29, 2, moduleResultOffset));
        int skipOperationsOnInitError = emit(words, 0);
        emit(words, 0);

        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.open_a", paramOffsets[0], 2, openResultOffsets[0], false);
        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.open_b", paramOffsets[1], 2, openResultOffsets[1], false);
        emitConditionalCloseOperation(words, address, close, "original.sceRegCloseRegistry.close_b", "open_b", openResultOffsets[1]);
        emitConditionalCloseOperation(words, address, close, "original.sceRegCloseRegistry.close_a", "open_a", openResultOffsets[0]);
        emitConditionalCloseOperation(words, address, close, "original.sceRegCloseRegistry.double_close_a", "open_a", openResultOffsets[0]);
        emitCloseImmediateOperation(words, address, close, "original.sceRegCloseRegistry.forged_7fffffff", 0x7FFFFFFF);

        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.open_d", paramOffsets[2], 2, openResultOffsets[2], false);
        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.open_e", paramOffsets[3], 2, openResultOffsets[3], false);
        emitConditionalCloseOperation(words, address, close, "original.sceRegCloseRegistry.close_d", "open_d", openResultOffsets[2]);
        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.open_c", paramOffsets[4], 2, openResultOffsets[4], false);
        emitConditionalCloseOperation(words, address, close,
            "original.sceRegCloseRegistry.stale_d_while_e_and_c_live", "open_d", openResultOffsets[2]);
        emitConditionalCloseOperation(words, address, close, "original.sceRegCloseRegistry.close_c", "open_c", openResultOffsets[4]);
        emitConditionalCloseOperation(words, address, close, "original.sceRegCloseRegistry.close_e", "open_e", openResultOffsets[3]);

        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.invalid_mode_7fffffff",
            paramOffsets[5], 0x7FFFFFFF, openResultOffsets[5], true);
        emitConditionalCloseOperation(words, address, close,
            "original.sceRegCloseRegistry.invalid_mode_value_after_success", "invalid_mode_open", openResultOffsets[5]);

        int terminalIndex = words.size();
        patchBranch(words, skipOperationsOnInitError, 5, 2, 0, terminalIndex);
        helperTerminalPc = address + terminalIndex * 4;
        emit(words, (2 << 26) | ((helperTerminalPc >>> 2) & 0x03FFFFFF));
        emit(words, 0);
        helperSize = words.size() * 4;
        int[] result = new int[words.size()];
        helperWords.clear();
        for (int index = 0; index < words.size(); ++index) {
            result[index] = words.get(index);
            helperWords.put(address + index * 4, result[index]);
        }
        return result;
    }

    private static void emitOpenOperation(List<Integer> words, int address, int open, String label,
                                          int paramOffset, int mode, int resultOffset, boolean invalidMode) {
        emit(words, mipsI(9, 29, 8, paramOffset));
        emit(words, mipsI(9, 0, 9, 1));
        emit(words, mipsI(43, 8, 9, 0));
        emit(words, mipsI(43, 8, 9, 0x108));
        emit(words, mipsI(43, 8, 9, 0x10C));
        emit(words, mipsI(9, 29, 4, paramOffset));
        if (mode >= Short.MIN_VALUE && mode <= Short.MAX_VALUE) emit(words, mipsI(9, 0, 5, mode));
        else emitAddress(words, 5, mode);
        emit(words, mipsI(9, 29, 6, paramOffset + 0x124));
        emit(words, mipsI(9, 0, 7, 0));
        emitAddress(words, 25, open);
        emit(words, mipsI(15, 0, 8, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 8, 8, HANDLE_OUTPUT_SENTINEL));
        emit(words, mipsI(9, 29, 9, paramOffset + 0x124));
        emit(words, mipsI(43, 9, 8, 0));
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "open", paramOffset, paramOffset + 0x124, mode, null);
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, null, resultOffset);
    }

    private static void emitConditionalCloseOperation(List<Integer> words, int address, int close,
                                                       String label, String conditionOpenLabel, int conditionResultOffset) {
        emit(words, mipsI(35, 29, 8, conditionResultOffset));
        int skip = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 4, 0));
        // a0 is loaded from the named Open's output slot after fixing its offset below.
        String openLabel = conditionOpenLabel;
        int outputOffset = outputOffsetForOpen(openLabel);
        words.set(words.size() - 1, mipsI(35, 29, 4, outputOffset));
        emitCloseCall(words, address, close, label, conditionOpenLabel);
        int afterCall = words.size();
        patchBranch(words, skip, 5, 8, 0, afterCall);
        operationPlansAdd(label, conditionOpenLabel, conditionResultOffset);
    }

    private static int outputOffsetForOpen(String openLabel) {
        if ("open_a".equals(openLabel)) return 0x10 + 0x124;
        if ("open_b".equals(openLabel)) return 0x160 + 0x124;
        if ("open_d".equals(openLabel)) return 0x2B0 + 0x124;
        if ("open_e".equals(openLabel)) return 0x400 + 0x124;
        if ("open_c".equals(openLabel)) return 0x550 + 0x124;
        if ("invalid_mode_open".equals(openLabel)) return 0x6A0 + 0x124;
        throw new IllegalArgumentException("No Registry output slot for " + openLabel);
    }

    private static void emitCloseImmediateOperation(List<Integer> words, int address, int close, String label, int handle) {
        emitAddress(words, 4, handle);
        emitCloseCall(words, address, close, label, null);
        operationPlansAdd(label, null, -1);
    }

    private static void emitCloseCall(List<Integer> words, int address, int close, String label, String conditionOpenLabel) {
        emitAddress(words, 25, close);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "close", -1, -1, -1, conditionOpenLabel);
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, 0); // hash-bound marker instruction; conditional skips target the following word.
    }

    private static void operationPlansAdd(String label, String conditionOpenLabel, int resultOffset) {
        operationPlans.add(new OperationPlan(label, conditionOpenLabel, resultOffset));
    }

    private static void writeWords(int address, int[] words) {
        for (int index = 0; index < words.length; ++index) Memory.getInstance().write32(address + index * 4, words[index]);
    }

    private static SceModule findRegistryModule() {
        for (SceModule module : Managers.modules.values()) {
            if (module.modname != null && module.modname.toLowerCase().contains("registry")
                    && module.pspfilename != null && module.pspfilename.toLowerCase().endsWith("registry.prx")) return module;
        }
        return null;
    }

    private static void resolveImports() {
        NIDMapper nidMapper = NIDMapper.getInstance();
        Memory memory = Memory.getInstance();
        int headerAddress = registryModule.stub_top;
        int headerEnd = registryModule.stub_top + registryModule.stub_size;
        for (int headerIndex = 0; headerAddress < headerEnd; ++headerIndex) {
            Elf32StubHeader header = new Elf32StubHeader(memory, headerAddress);
            if (header.getSize() <= 0) throw new IllegalStateException("invalid Registry import header size");
            String library = Memory.isAddressGood(header.getOffsetModuleName())
                ? Utilities.readStringNZ(header.getOffsetModuleName(), 64) : registryModule.modname;
            if (!("ThreadManForKernel".equals(library) || "SysclibForKernel".equals(library)
                    || "IoFileMgrForKernel".equals(library) || "sceSysEventForKernel".equals(library)
                    || "sceSuspendForKernel".equals(library) || "UtilsForKernel".equals(library))) {
                throw new IllegalStateException("undeclared Registry dependency library: " + library);
            }
            int count = header.getImports();
            int nidAddress = (int) header.getOffsetNid();
            int textAddress = (int) header.getOffsetText();
            if (count < 0 || count > 1000 || !ram(nidAddress, count * 4) || !ram(textAddress, count * 8)) {
                throw new IllegalStateException("invalid Registry import table " + library);
            }
            for (int index = 0; index < count; ++index) {
            int address = textAddress + index * 8;
            int nid = memory.internalRead32(nidAddress + index * 4);
            HLEModuleFunction function = HLEModuleManager.getInstance().getFunctionFromNID(nid);
            if (function == null || function.isUnimplemented()) {
                throw new IllegalStateException("no implemented pinned HLE provider for " + library + "[" + hex(nid) + "]");
            }
            if (function.getModuleName().toLowerCase().contains("registry")
                    || function.getFunctionName().toLowerCase().contains("registry")) {
                throw new IllegalStateException("tested Registry HLE function rejected: " + function);
            }
            int first = memory.internalRead32(address);
            int second = memory.internalRead32(address + 4);
            int syscall = function.getSyscallCode();
            int target = 0;
            int encodedSyscall = -1;
            if (first == 0x03E00008) {
                if ((second & 0x3F) != 0x0C) throw new IllegalStateException("dependency stub is not JR/ syscall at " + hex(address));
                encodedSyscall = (second >>> 6) & 0x000FFFFF;
                if (encodedSyscall != syscall || nidMapper.getNidBySyscall(encodedSyscall) != nid) {
                    throw new IllegalStateException("dependency syscall/NID mismatch at " + hex(address));
                }
            } else if ((first >>> 26) == 2 && second == 0) {
                target = ((address + 4) & 0xF0000000) | ((first & 0x03FFFFFF) << 2);
                if (nidMapper.getNidByAddress(target) != nid) {
                    throw new IllegalStateException("dependency jump target is not the registered HLE provider at " + hex(address));
                }
                encodedSyscall = syscall;
            } else {
                throw new IllegalStateException("unrecognized fixed import stub at " + hex(address) + " words=" + hex(first) + "," + hex(second));
            }
            int syscallDispatchTarget = encodedSyscall < 0 ? 0 : nidMapper.getAddressBySyscall(encodedSyscall);
            ImportCall call = new ImportCall(address, nid, library, function, encodedSyscall, target);
            if (imports.put(address, call) != null) throw new IllegalStateException("duplicate imported stub address");
            importJson.add("{\"library\":" + json(library) + ",\"nid\":" + json(hex(nid))
                + ",\"stub\":" + json(hex(address)) + ",\"stub_words\":[" + json(hex(first)) + "," + json(hex(second))
                + "],\"provider_module\":" + json(function.getModuleName()) + ",\"method\":" + json(function.getFunctionName())
                + ",\"syscall\":" + json(hex(encodedSyscall)) + ",\"registered_target\":" + (target == 0 ? "null" : json(hex(target)))
                + ",\"syscall_dispatch_target_before_fixture_policy\":" + (syscallDispatchTarget == 0 ? "null" : json(hex(syscallDispatchTarget))) + "}");
            }
            headerAddress += header.getSize() * 4;
        }
        if (imports.size() != 29) throw new IllegalStateException("expected 29 pinned Registry imports, observed " + imports.size());
    }

    private static int export(int nid, String name) {
        Memory memory = Memory.getInstance();
        long end = (registryModule.ent_top & 0xFFFFFFFFL) + (registryModule.ent_size & 0xFFFFFFFFL);
        if (!ram(registryModule.ent_top, registryModule.ent_size) || registryModule.ent_size <= 0 || end > 0x0A000000L) {
            throw new IllegalStateException("original Registry export table is outside guest RAM");
        }
        int headerAddress = registryModule.ent_top;
        int address = 0;
        String exportLibrary = null;
        int exportVersion = 0;
        while ((headerAddress & 0xFFFFFFFFL) < end) {
            if (!ram(headerAddress, Elf32EntHeader.sizeof())) throw new IllegalStateException("truncated Registry export header");
            Elf32EntHeader header = new Elf32EntHeader(memory, headerAddress);
            int headerSize = header.getSize() > 4 ? header.getSize() * 4 : Elf32EntHeader.sizeof();
            if (headerSize <= 0 || (headerAddress & 0xFFFFFFFFL) + headerSize > end) {
                throw new IllegalStateException("invalid Registry export header size");
            }
            String library = Memory.isAddressGood(header.getOffsetModuleName())
                ? Utilities.readStringNZ(header.getOffsetModuleName(), 64) : registryModule.modname;
            int functions = header.getFunctionCount();
            int variables = header.getVariableCount();
            long tableWords = (long) functions + variables;
            int nids = header.getOffsetResident();
            int functionAddress = nids + (int) (tableWords * 4L);
            if (functions < 0 || variables < 0 || tableWords > 8192 || !ram(nids, (int) (tableWords * 4L))
                    || !ram(functionAddress, functions * 4)) {
                throw new IllegalStateException("invalid Registry export NID/address table: " + library);
            }
            for (int index = 0; index < functions; ++index) {
                if (memory.internalRead32(nids + index * 4) == nid) {
                    address = memory.internalRead32(functionAddress + index * 4);
                    exportLibrary = library;
                    exportVersion = header.getVersion();
                    break;
                }
            }
            if (address != 0) break;
            headerAddress += headerSize;
        }
        if (address == 0 || !registryText(address)) throw new IllegalStateException("original Registry export missing/outside text: " + name);
        if (Managers.modules.getModuleByAddress(address) != registryModule) throw new IllegalStateException("export owner is not the loaded original Registry PRX: " + name);
        exportLibraryByNid.put(Integer.valueOf(nid), exportLibrary);
        recordExportAliases(nid, name, address);
        exportJson.add("{\"name\":" + json(name) + ",\"library\":" + json(exportLibrary)
            + ",\"version\":" + json(hex(exportVersion)) + ",\"nid\":" + json(hex(nid))
            + ",\"address\":" + json(hex(address)) + ",\"owner\":" + json(registryModule.modname) + "}");
        return address;
    }

    private static void recordExportAliases(int nid, String name, int selectedAddress) {
        Memory memory = Memory.getInstance();
        long end = (registryModule.ent_top & 0xFFFFFFFFL) + (registryModule.ent_size & 0xFFFFFFFFL);
        int headerAddress = registryModule.ent_top;
        int matches = 0;
        while ((headerAddress & 0xFFFFFFFFL) < end) {
            if (!ram(headerAddress, Elf32EntHeader.sizeof())) throw new IllegalStateException("truncated Registry export alias header");
            Elf32EntHeader header = new Elf32EntHeader(memory, headerAddress);
            int headerSize = header.getSize() > 4 ? header.getSize() * 4 : Elf32EntHeader.sizeof();
            if (headerSize <= 0 || (headerAddress & 0xFFFFFFFFL) + headerSize > end) {
                throw new IllegalStateException("invalid Registry export alias header size");
            }
            String library = Memory.isAddressGood(header.getOffsetModuleName())
                ? Utilities.readStringNZ(header.getOffsetModuleName(), 64) : registryModule.modname;
            int functions = header.getFunctionCount();
            int variables = header.getVariableCount();
            long tableWords = (long) functions + variables;
            int nids = header.getOffsetResident();
            int functionAddress = nids + (int) (tableWords * 4L);
            if (functions < 0 || variables < 0 || tableWords > 8192 || !ram(nids, (int) (tableWords * 4L))
                    || !ram(functionAddress, functions * 4)) {
                throw new IllegalStateException("invalid Registry export alias NID/address table: " + library);
            }
            for (int index = 0; index < functions; ++index) {
                if (memory.internalRead32(nids + index * 4) == nid) {
                    int aliasAddress = memory.internalRead32(functionAddress + index * 4);
                    ++matches;
                    exportAliasJson.add("{\"name\":" + json(name) + ",\"library\":" + json(library)
                        + ",\"version\":" + json(hex(header.getVersion())) + ",\"nid\":" + json(hex(nid))
                        + ",\"address\":" + json(hex(aliasAddress)) + ",\"selected_address\":"
                        + json(hex(selectedAddress)) + ",\"owner\":" + json(registryModule.modname) + "}");
                }
            }
            headerAddress += headerSize;
        }
        if (matches == 0) throw new IllegalStateException("selected Registry export absent from complete alias scan: " + name);
    }

    private static void providerEvent(String phase, int nid, int result, CpuState compiledCpu) {
        if (bridging) {
            if (activeImport == null) throw new IllegalStateException("import bridge lost its active NID mapping");
            if (activeProviderNid != nid || activeImport.nid != nid) {
                throw new IllegalStateException("undeclared nested HLE provider during Registry import bridge: " + hex(nid));
            }
            CpuState cpu = Emulator.getProcessor().cpu;
            if (phase.equals("enter")) {
                if (providerEntered) throw new IllegalStateException("duplicate provider enter for " + activeImport.function.getFunctionName());
                providerEntered = true;
                activeProviderCpu = compiledCpu;
                activeProviderReturnRa = compiledCpu == null ? 0 : compiledCpu._ra;
                activeProviderCallerUid = Modules.ThreadManForUserModule.getCurrentThreadID();
                activeProviderResultSeen = false;
                providerJson.add("{\"phase\":\"enter\",\"library\":" + json(activeImport.library)
                    + ",\"method\":" + json(activeImport.function.getFunctionName()) + ",\"nid\":" + json(hex(nid))
                    + ",\"stub\":" + json(hex(activeImport.address)) + ",\"syscall\":" + json(hex(activeImport.syscall))
                    + ",\"a0\":" + json(hex(cpu.getRegister(4))) + ",\"a1\":" + json(hex(cpu.getRegister(5)))
                    + ",\"a2\":" + json(hex(cpu.getRegister(6))) + ",\"a3\":" + json(hex(cpu.getRegister(7)))
                    + ",\"sp\":" + json(hex(cpu._sp)) + ",\"gp\":" + json(hex(cpu._gp))
                    + ",\"k1\":" + json(hex(cpu._k1)) + ",\"provider_pc\":" + json(hex(cpu.pc))
                    + ",\"provider_npc\":" + json(hex(cpu.npc)) + ",\"provider_ra\":" + json(hex(cpu._ra))
                    + ",\"execution_banks\":" + executionBanksJson(compiledCpu)
                    + ",\"thread\":" + currentThreadStateJson() + "}");
            } else {
                if (!providerEntered || providerReturned) throw new IllegalStateException("provider return without one matching enter");
                providerReturned = true;
                activeProviderResult = result;
                activeProviderResultSeen = true;
                if (nid == 0xB7D098C6) registryMutexProviderResult = result;
                if (nid == 0x56C039B5) registryVplProviderResult = result;
                providerJson.add("{\"phase\":\"return\",\"library\":" + json(activeImport.library)
                    + ",\"method\":" + json(activeImport.function.getFunctionName()) + ",\"nid\":" + json(hex(nid))
                    + ",\"stub\":" + json(hex(activeImport.address)) + ",\"result\":" + json(hex(result))
                    + ",\"provider_pc\":" + json(hex(cpu.pc)) + ",\"provider_npc\":" + json(hex(cpu.npc))
                    + ",\"provider_ra\":" + json(hex(cpu._ra)) + ",\"execution_banks\":" + executionBanksJson(compiledCpu)
                    + ",\"compiled_result_in_caller_bank\":" + (compiledCpu != null && compiledCpu._v0 == result)
                    + ",\"thread\":" + currentThreadStateJson() + "}");
                if (scheduledFixtureRunning && (compiledCpu == null || compiledCpu._v0 != result)) {
                    failScheduled("CompilerContext.storeReturnValue did not place the provider result in the compiled caller CPU bank for " + hex(nid));
                }
            }
            return;
        }
        if (!scheduledFixtureRunning) return;
        ImportCall call = activeGuestImport;
        if (call == null || call.nid != nid) {
            failScheduled("HLE provider call did not originate at an exact registered Registry import stub: " + hex(nid));
            return;
        }
        CpuState cpu = compiledCpu;
        int currentUid = Modules.ThreadManForUserModule.getCurrentThreadID();
        jpcsp.Allegrex.compiler.RuntimeThread runtimeThread = RuntimeContext.getRuntimeThread();
        SceKernelThreadInfo runtimeOwner = runtimeThread == null ? null : runtimeThread.getThreadInfo();
        int runtimeOwnerUid = runtimeOwner == null ? 0 : runtimeOwner.uid;
        if (cpu == null || (phase.equals("enter") && (currentUid != fixtureThreadUid || runtimeOwnerUid != fixtureThreadUid))) {
            failScheduled("declared HLE provider entered outside the scheduled Registry fixture PSP thread: " + hex(nid)
                + " selected UID=" + hex(currentUid) + " RuntimeThread owner UID=" + hex(runtimeOwnerUid));
            return;
        }
        if (phase.equals("enter")) {
            if (activeProviderNid != 0) {
                failScheduled("nested compiled guest provider call while one Registry import is active");
                return;
            }
            activeProviderNid = nid;
            activeProviderResultSeen = false;
            activeProviderReturnRa = cpu._ra;
            activeProviderSavedContextSeen = false;
            activeProviderCpu = compiledCpu;
            activeProviderCallerUid = currentUid;
            activeProviderEntryCpu = cpuStateJson(compiledCpu);
            providerJson.add("{\"phase\":\"enter\",\"execution\":\"scheduled-runtime-thread\",\"library\":" + json(call.library)
                + ",\"original_export\":" + json(activeOriginalExport)
                + ",\"method\":" + json(call.function.getFunctionName()) + ",\"nid\":" + json(hex(nid))
                + ",\"stub\":" + json(hex(call.address)) + ",\"guest_pc\":" + json(hex(activeGuestPc))
                + ",\"a0\":" + json(hex(cpu.getRegister(4))) + ",\"a1\":" + json(hex(cpu.getRegister(5)))
                + ",\"a2\":" + json(hex(cpu.getRegister(6))) + ",\"a3\":" + json(hex(cpu.getRegister(7)))
                + ",\"sp\":" + json(hex(cpu._sp)) + ",\"gp\":" + json(hex(cpu._gp))
                + ",\"k1\":" + json(hex(cpu._k1)) + ",\"cpu_identity\":" + System.identityHashCode(cpu)
                + ",\"cpu\":" + cpuStateJson(cpu) + ",\"execution_banks\":" + executionBanksJson(compiledCpu)
                + ",\"thread\":" + currentThreadStateJson() + "}");
        } else {
            if (activeProviderNid != nid || activeProviderResultSeen) {
                failScheduled("provider return did not match its one registered import entry: " + hex(nid));
                return;
            }
            activeProviderResult = result;
            activeProviderResultSeen = true;
            activeProviderReturnCpu = cpuStateJson(cpu);
            if (nid == 0xB7D098C6) registryMutexProviderResult = result;
            if (nid == 0x56C039B5) registryVplProviderResult = result;
            boolean sameCpu = compiledCpu == activeProviderCpu;
            boolean sameThread = runtimeOwnerUid == activeProviderCallerUid && runtimeOwnerUid == fixtureThreadUid;
            providerJson.add("{\"phase\":\"return_before_postSyscall\",\"library\":" + json(call.library)
                + ",\"original_export\":" + json(activeOriginalExport)
                + ",\"method\":" + json(call.function.getFunctionName()) + ",\"nid\":" + json(hex(nid))
                + ",\"stub\":" + json(hex(call.address)) + ",\"result\":" + json(hex(result))
                + ",\"v0\":" + json(hex(cpu._v0)) + ",\"cpu_identity\":" + System.identityHashCode(cpu)
                + ",\"entry_cpu\":" + activeProviderEntryCpu + ",\"cpu\":" + activeProviderReturnCpu
                + ",\"same_cpu_object_as_entry\":" + sameCpu + ",\"same_caller_thread_as_entry\":" + sameThread
                + ",\"selected_uid_differs_from_caller\":" + (currentUid != activeProviderCallerUid)
                + ",\"runtime_thread_owner_uid\":" + json(hex(runtimeOwnerUid))
                + ",\"compiled_result_in_caller_bank\":" + (compiledCpu != null && compiledCpu._v0 == result)
                + ",\"execution_banks\":" + executionBanksJson(compiledCpu)
                + ",\"thread\":" + currentThreadStateJson() + "}");
            if (!sameCpu || !sameThread) {
                failScheduled("compiled provider result was not stored in the owning Registry RuntimeThread CPU bank before postSyscall: " + hex(nid));
                return;
            }
            if (compiledCpu._v0 != result) failScheduled("CompilerContext.storeReturnValue did not leave the provider result in its captured caller CPU bank before postSyscall");
        }
    }

    /** Called from the pinned Jpcsp CompilerContext immediately around the actual HLE provider method. */
    public static void providerEnter(int nid, CpuState compiledCpu) { providerEvent("enter", nid, 0, compiledCpu); }
    public static void providerReturn(int nid, CpuState compiledCpu, int result) { providerEvent("return", nid, result, compiledCpu); }

    /** Records the outcome at the exact imported syscall instruction, including dispatch-gate skips. */
    public static synchronized void recordDeclaredSyscallOutcome(int instructionAddress, int nid, CpuState compiledCpu, int result) {
        if (!"scheduled".equals(MODE) || !scheduledFixtureRunning || activeOriginalExport == null) return;
        ImportCall call = imports.get(instructionAddress - 4);
        if (call == null || call.address + 4 != instructionAddress || call.nid != nid) return;
        boolean providerInvoked = activeProviderNid == nid && activeProviderResultSeen;
        if (providerInvoked && activeProviderResult != result) {
            failScheduled("declared dependency result changed before original syscall post-processing at " + hex(instructionAddress));
            return;
        }
        boolean insideInterrupt = jpcsp.HLE.kernel.managers.IntrManager.getInstance().isInsideInterrupt();
        boolean dispatchEnabled = Modules.ThreadManForUserModule.isDispatchThreadEnabled();
        boolean interruptsEnabled = Emulator.getProcessor().isInterruptsEnabled();
        callJson.add("{\"case\":\"declared_registry_syscall_outcome\",\"original_export\":" + json(activeOriginalExport)
            + ",\"instruction\":" + json(hex(instructionAddress)) + ",\"stub\":" + json(hex(call.address))
            + ",\"library\":" + json(call.library) + ",\"method\":" + json(call.function.getFunctionName())
            + ",\"nid\":" + json(hex(nid)) + ",\"provider_invoked\":" + providerInvoked
            + ",\"result\":" + json(hex(result)) + ",\"inside_interrupt\":" + insideInterrupt
            + ",\"check_inside_interrupt\":" + call.function.checkInsideInterrupt()
            + ",\"dispatch_thread_enabled\":" + dispatchEnabled
            + ",\"check_dispatch_thread_enabled\":" + call.function.checkDispatchThreadEnabled()
            + ",\"interrupts_enabled\":" + interruptsEnabled
            + ",\"cpu\":" + cpuStateJson(Emulator.getProcessor().cpu)
            + ",\"compiled_cpu_has_result\":" + (compiledCpu != null && compiledCpu._v0 == result)
            + ",\"execution_banks\":" + executionBanksJson(compiledCpu)
            + ",\"thread\":" + currentThreadStateJson() + "}");
    }

    private static int activeProviderReturnRa;
    private static boolean activeProviderSavedContextSeen;
    private static String activeProviderSavedContext = "null";

    /** Called after the compiled syscall's postSyscall scheduling path returns. */
    public static void afterSyscallResume(int nid, CpuState compiledCpu) {
        if (!scheduledFixtureRunning) return;
        if (activeProviderNid == 0 || activeProviderNid != nid || !activeProviderResultSeen) {
            failScheduled("compiled syscall resumed without a matching provider return: " + hex(nid));
            return;
        }
        Processor processor = Emulator.getProcessor();
        CpuState cpu = compiledCpu;
        CpuState runtimeCpu = RuntimeContext.cpu;
        CpuState processorCpu = processor.cpu;
        SceKernelThreadInfo current = Modules.ThreadManForUserModule.getCurrentThread();
        int currentUid = current == null ? 0 : current.uid;
        CpuState saved = fixtureThread == null ? null : fixtureThread.cpuContext;
        int savedV0 = saved == null ? 0 : saved._v0;
        boolean currentChild = currentUid == fixtureThreadUid;
        boolean currentResultMatches = cpu != null && cpu._v0 == activeProviderResult;
        boolean savedResultMatches = saved != null && saved._v0 == activeProviderResult;
        boolean savedRaMatches = saved != null && saved._ra == activeProviderReturnRa;
        boolean sameCpuObject = cpu == activeProviderCpu;
        boolean currentIsSavedChildCpu = saved == cpu && processorCpu == cpu && runtimeCpu == cpu;
        jpcsp.Allegrex.compiler.RuntimeThread runtimeThread = RuntimeContext.getRuntimeThread();
        SceKernelThreadInfo runtimeOwner = runtimeThread == null ? null : runtimeThread.getThreadInfo();
        int runtimeOwnerUid = runtimeOwner == null ? 0 : runtimeOwner.uid;
        int cpuRa = cpu == null ? 0 : cpu._ra;
        providerJson.add("{\"phase\":\"after_postSyscall_resume\",\"nid\":" + json(hex(nid))
            + ",\"original_export\":" + json(activeOriginalExport)
            + ",\"result\":" + json(hex(activeProviderResult)) + ",\"current_uid\":" + json(hex(currentUid))
            + ",\"current_is_fixture_thread\":" + currentChild + ",\"current_cpu_identity\":" + (cpu == null ? "null" : Integer.toString(System.identityHashCode(cpu)))
            + ",\"current_cpu\":" + (cpu == null ? "null" : cpuStateJson(cpu))
            + ",\"current_v0\":" + (cpu == null ? "null" : json(hex(cpu._v0)))
            + ",\"execution_banks\":" + executionBanksJson(cpu)
            + ",\"runtime_thread_owner_uid\":" + json(hex(runtimeOwnerUid))
            + ",\"runtime_cpu_is_compiled_cpu\":" + (runtimeCpu == cpu)
            + ",\"processor_cpu_is_compiled_cpu\":" + (processorCpu == cpu)
            + ",\"same_cpu_object_as_provider_entry\":" + sameCpuObject
            + ",\"current_cpu_is_saved_child_context\":" + currentIsSavedChildCpu
            + ",\"saved_context\":" + (saved == null ? "null" : cpuStateJson(saved))
            + ",\"saved_v0\":" + json(hex(savedV0)) + ",\"saved_context_seen_during_switch\":" + activeProviderSavedContextSeen
            + ",\"saved_context_at_switch\":" + activeProviderSavedContext
            + ",\"saved_ra_matches\":" + savedRaMatches
            + ",\"caller_ra_before_provider\":" + json(hex(activeProviderReturnRa))
            + ",\"ra_preserved\":" + (cpuRa == activeProviderReturnRa)
            + ",\"current_result_matches\":" + currentResultMatches
            + ",\"saved_result_matches\":" + savedResultMatches + "}");
        if (!currentChild || runtimeOwnerUid != fixtureThreadUid || !currentResultMatches || !sameCpuObject || !currentIsSavedChildCpu || cpuRa != activeProviderReturnRa
                || (activeProviderSavedContextSeen && (!savedResultMatches || !savedRaMatches))) {
            failScheduled("postSyscall did not resume the calling PSP thread with its provider result and return address intact: " + hex(nid));
            return;
        }
        activeProviderNid = 0;
        activeProviderResultSeen = false;
        activeGuestImport = null;
        activeProviderCpu = null;
    }

    /** Injected immediately after ThreadMan saves a PSP context during a switch. */
    public static void threadContextSaved(SceKernelThreadInfo thread) {
        if (!scheduledFixtureRunning || thread == null || thread.uid != fixtureThreadUid || activeProviderNid == 0) return;
        activeProviderSavedContext = cpuStateJson(thread.cpuContext);
        String phase = activeProviderResultSeen ? "child_context_saved_after_provider_result" : "child_context_saved_before_provider_result";
        if (activeProviderResultSeen) activeProviderSavedContextSeen = true;
        providerJson.add("{\"phase\":" + json(phase) + ",\"uid\":" + json(hex(thread.uid))
            + ",\"nid\":" + json(hex(activeProviderNid)) + ",\"provider_result_seen\":" + activeProviderResultSeen
            + ",\"saved_context\":" + activeProviderSavedContext
            + ",\"execution_banks\":" + executionBanksJson(thread.cpuContext) + "}");
    }

    /** Injected after ThreadMan restores a PSP context during a switch. */
    public static void threadContextRestored(SceKernelThreadInfo thread) {
        if (!scheduledFixtureRunning || thread == null || thread.uid != fixtureThreadUid) return;
        providerJson.add("{\"phase\":\"child_context_restored\",\"uid\":" + json(hex(thread.uid))
            + ",\"saved_context\":" + cpuStateJson(thread.cpuContext)
            + ",\"execution_banks\":" + executionBanksJson(thread.cpuContext) + "}");
    }

    private static ImportCall importForGuestPc(int pc) {
        ImportCall exact = imports.get(pc);
        if (exact != null) return exact;
        ImportCall delay = imports.get(pc - 4);
        if (delay != null && delay.address + 4 == pc) return delay;
        for (ImportCall call : imports.values()) if (call.target != 0 && call.target == pc) return call;
        return null;
    }

    /**
     * The pinned CompilerContext prefers a guest NID overwrite over an HLE provider.
     * This fixture explicitly selects the already validated HLE dependency only for
     * an exact Registry import syscall stub, preserving normal postSyscall behavior.
     */
    public static synchronized boolean useDeclaredHleProvider(int instructionAddress, int syscall, int mappedTarget) {
        if (!("scheduled".equals(MODE) && scheduledFixtureRunning)
                && !("handoff-safe-negative".equals(MODE) && bridging)) return false;
        ImportCall call = imports.get(instructionAddress - 4);
        if (call == null || call.address + 4 != instructionAddress) return false;
        NIDMapper nidMapper = NIDMapper.getInstance();
        int mappedNid = nidMapper.getNidBySyscall(syscall);
        HLEModuleFunction syscallFunction = HLEModuleManager.getInstance().getFunctionFromSyscallCode(syscall);
        if (call.syscall != syscall || mappedNid != call.nid || call.function.getNid() != call.nid
                || syscallFunction == null || syscallFunction.isUnimplemented()
                || syscallFunction.getNid() != call.nid
                || !syscallFunction.getFunctionName().equals(call.function.getFunctionName())
                || !syscallFunction.getModuleName().equals(call.function.getModuleName())) {
            throw new IllegalStateException("declared Registry dependency syscall/NID/provider mismatch at " + hex(instructionAddress)
                + " (import NID=" + hex(call.nid) + ", syscall NID=" + hex(mappedNid) + ", syscall=" + hex(syscall) + ")");
        }
        SceModule syscallOwner = Managers.modules.getModuleByAddress(instructionAddress);
        String syscallOwnerPath = syscallOwner == null ? null : syscallOwner.pspfilename;
        int requiredFirmware = syscallFunction.getFirmwareVersion();
        int runtimeFirmware = RuntimeContext.firmwareVersion;
        boolean firmwareCheckWaived = requiredFirmware >= 999
            || instructionAddress < MemoryMap.START_USERSPACE
            || (syscallOwnerPath != null && syscallOwnerPath.startsWith("flash0:"));
        callJson.add("{\"case\":\"declared_registry_import_uses_pinned_hle_dependency\",\"instruction\":"
            + json(hex(instructionAddress)) + ",\"stub\":" + json(hex(call.address))
            + ",\"library\":" + json(call.library) + ",\"nid\":" + json(hex(call.nid))
            + ",\"syscall\":" + json(hex(syscall))
            + ",\"guest_overwrite_target_before_policy\":" + (mappedTarget == 0 ? "null" : json(hex(mappedTarget)))
            + ",\"selected_provider_module\":" + json(syscallFunction.getModuleName())
            + ",\"selected_provider_method\":" + json(syscallFunction.getFunctionName())
            + ",\"runtime_firmware_version\":" + runtimeFirmware
            + ",\"emulator_firmware_version\":" + Emulator.getInstance().getFirmwareVersion()
            + ",\"required_firmware_version\":" + requiredFirmware
            + ",\"firmware_check_waived\":" + firmwareCheckWaived
            + ",\"owning_module_name\":" + json(syscallOwner == null ? null : syscallOwner.modname)
            + ",\"owning_module_path\":" + json(syscallOwnerPath)
            + ",\"check_inside_interrupt\":" + syscallFunction.checkInsideInterrupt()
            + ",\"check_dispatch_thread_enabled\":" + syscallFunction.checkDispatchThreadEnabled() + "}");
        return true;
    }

    /**
     * The pinned compiler's optional HLE debug-argument logger analyzes local-variable
     * tables and throws for providers compiled without one. Suppress only that logging
     * code-generation at an exact, validated Registry dependency syscall; the syscall
     * still compiles to and invokes its pinned provider normally.
     */
    public static synchronized boolean skipDeclaredImportLogging(int instructionAddress, int nid) {
        if (!("scheduled".equals(MODE) && scheduledFixtureRunning)
                && !("handoff-safe-negative".equals(MODE) && bridging)) return false;
        ImportCall call = imports.get(instructionAddress - 4);
        if (call == null || call.address + 4 != instructionAddress || call.nid != nid
                || call.function.getNid() != nid) return false;
        callJson.add("{\"case\":\"declared_import_debug_logging_codegen_skipped\",\"stub\":"
            + json(hex(call.address)) + ",\"syscall_instruction\":" + json(hex(instructionAddress))
            + ",\"library\":" + json(call.library) + ",\"nid\":" + json(hex(nid))
            + ",\"provider\":" + json(call.function.getModuleName() + "." + call.function.getFunctionName())
            + ",\"reason\":\"pinned ClassAnalyzer derives parameter count from LocalVariableTable; observed provider class has no locals for the instance method\"}");
        return true;
    }

    /** Per-instruction guard inserted by the pinned CompilerContext overlay. */
    public static synchronized void compiledInstruction(int pc, int opcode, String instructionClass) {
        if (!scheduledFixtureRunning || scheduledFixtureFinished) return;
        if (runtimeThreadJson.equals("null")) {
            Thread runtimeThread = Thread.currentThread();
            runtimeThreadJson = "{\"class\":" + json(runtimeThread.getClass().getName())
                + ",\"name\":" + json(runtimeThread.getName()) + ",\"java_thread_id\":" + runtimeThread.getId()
                + ",\"current_psp_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}";
            if (!"jpcsp.Allegrex.compiler.RuntimeThread".equals(runtimeThread.getClass().getName())) {
                failScheduled("Registry guest instructions did not execute on the pinned Jpcsp RuntimeThread: " + runtimeThread.getClass().getName());
                return;
            }
        }
        if (++scheduledInstructionCount > INSTRUCTION_LIMIT) {
            failScheduled("compiled Registry fixture instruction budget exceeded");
            return;
        }
        int slot = ringCount++ & 127;
        ringPc[slot] = pc;
        ringWord[slot] = opcode;
        activeGuestPc = pc;
        if (pc == helperModuleStartCallPc) beginOriginalExport("original.module_start");
        if (pc == helperModuleStartResumePc) {
            finishOriginalExport("original.module_start");
            moduleStartStateJson = registryInitState("after_module_start");
        }
        if (pc == helperOpenCallPc) {
            int moduleStartResult = Memory.getInstance().read32(Emulator.getProcessor().cpu._sp + helperModuleStartResultOffset);
            String witness = registryInitWitnessJson(moduleStartResult);
            callJson.add("{\"case\":\"registry_module_init_gate_before_open\",\"witness\":" + witness + "}");
            if (moduleStartResult != 0 || !registryInitWitnessReady(moduleStartResult)) {
                failScheduled("original Registry module_start did not establish live provider mutex/VPL UIDs; Open was not called");
                return;
            }
            beginOriginalExport("original.sceRegOpenRegistry.empty_root_mode2");
        }
        if (pc == helperOpenResumePc) {
            finishOriginalExport("original.sceRegOpenRegistry.empty_root_mode2");
            openStateJson = registryInitState("after_open");
        }
        if (pc == helperCloseCallPc) beginOriginalExport("original.sceRegCloseRegistry");
        if (pc == helperCloseResumePc) finishOriginalExport("original.sceRegCloseRegistry");
        ImportCall imported = importForGuestPc(pc);
        if (helperWords.containsKey(pc)) {
            int expectedWord = helperWords.get(pc).intValue();
            int memoryWord = Memory.getInstance().read32(pc);
            if (!helperInstructionEvidence.containsKey(pc)) {
                helperInstructionEvidence.put(pc, "{\"pc\":" + json(hex(pc)) + ",\"instruction_class\":" + json(instructionClass)
                    + ",\"expected_word\":" + json(hex(expectedWord)) + ",\"compiled_opcode\":" + json(hex(opcode))
                    + ",\"memory_word_at_guard\":" + json(hex(memoryWord)) + "}");
            }
            if (!helperGuardRecorded) {
                helperGuardRecorded = true;
                callJson.add("{\"case\":\"first_hash_bound_helper_instruction\",\"pc\":" + json(hex(pc))
                    + ",\"instruction_class\":" + json(instructionClass) + ",\"expected_word\":" + json(hex(expectedWord)) + ",\"compiled_opcode\":" + json(hex(opcode))
                    + ",\"memory_word_at_guard\":" + json(hex(memoryWord)) + ",\"allocation_uid\":" + json(hex(helperMemoryUid))
                    + ",\"allocation_start\":" + json(hex(helperAddress)) + ",\"allocation_size\":" + json(hex(helperSize)) + "}");
            }
            if (expectedWord != opcode || expectedWord != memoryWord) {
                failScheduled("fixture MIPS helper differs from its hash-bound instruction at " + hex(pc)
                    + " (compiled=" + hex(opcode) + ", memory=" + hex(memoryWord) + ", expected=" + hex(expectedWord) + ")");
                return;
            }
            handleLifetimeOperationMarker(pc);
            if (pc == helperTerminalPc) finishScheduledOperation();
            return;
        }
        if (registryText(pc)) {
            int memoryWord = Memory.getInstance().read32(pc);
            if (!isGuestInstructionClass(instructionClass)) {
                failScheduled("original Registry trace encountered an unwitnessed compiler instruction class at " + hex(pc) + ": " + instructionClass);
                return;
            }
            if (memoryWord != opcode) {
                failScheduled("original Registry compiled opcode differs from loaded PRX memory at " + hex(pc)
                    + " (compiled=" + hex(opcode) + ", memory=" + hex(memoryWord) + ")");
                return;
            }
            if (activeOriginalExport != null) recordOriginalExportInstruction(pc, opcode, memoryWord, instructionClass);
            int major = opcode >>> 26;
            if ((opcode & 0xFC00003F) == 0x0000000C || major == 63) {
                if (imported == null || !(pc == imported.address + 4 || pc == imported.address)) {
                    failScheduled("undeclared syscall/emulator opcode inside original Registry text at " + hex(pc));
                    return;
                }
            }
            activeGuestImport = imported;
            return;
        }
        if (imported != null && (pc == imported.address || pc == imported.address + 4)) {
            int major = opcode >>> 26;
            if (pc == imported.address && opcode != 0x03E00008 && major != 2) {
                failScheduled("registered imported stub opcode changed at " + hex(pc));
                return;
            }
            if (pc == imported.address + 4 && (opcode & 0xFC00003F) != 0x0000000C && major != 63) {
                failScheduled("registered imported syscall/delay instruction changed at " + hex(pc));
                return;
            }
            activeGuestImport = imported;
            return;
        }
        if (imported != null && imported.target != 0 && imported.target == pc) {
            activeGuestImport = imported;
            return;
        }
        failScheduled("scheduled guest execution escaped original Registry text and the hash-bound fixture helper at " + hex(pc));
    }

    private static boolean isGuestInstructionClass(String instructionClass) {
        return "jpcsp.Allegrex.compiler.CodeInstruction".equals(instructionClass)
            || "jpcsp.Allegrex.compiler.nativeCode.NativeCodeInstruction".equals(instructionClass)
            || "jpcsp.Allegrex.compiler.nativeCode.HookCodeInstruction".equals(instructionClass);
    }

    private static boolean registryInitWitnessReady(int moduleStartResult) {
        if (moduleStartResult != 0) return false;
        return registryMutexUid > 0 && registryMutexProviderResult > 0
            && registryMutexUid == registryMutexProviderResult
            && SceUidManager.hasUidPurpose(registryMutexUid, "ThreadMan-Mutex")
            && registryVplUid > 0 && registryVplProviderResult > 0
            && registryVplUid == registryVplProviderResult
            && SceUidManager.hasUidPurpose(registryVplUid, "ThreadMan-Vpl");
    }

    /** Called by the pinned Compiler when it substitutes InterpretExecutable for a compiled block. */
    public static synchronized void compilerFallback(int address, jpcsp.Allegrex.compiler.CompilerContext lastContext,
            boolean forcedInterpreter, String failure) {
        if (!scheduledFixtureRunning) return;
        int low = lastContext == null || lastContext.getCodeBlock() == null ? 0 : lastContext.getCodeBlock().getLowestAddress();
        int high = lastContext == null || lastContext.getCodeBlock() == null ? 0 : lastContext.getCodeBlock().getHighestAddress();
        boolean relevant = registryText(address) || imports.containsKey(address) || importForGuestPc(address) != null
            || (low != 0 && registryText(low)) || (low != 0 && imports.containsKey(low));
        if (!relevant) return;
        String owner = null;
        SceModule module = Managers.modules.getModuleByAddress(address);
        if (module != null) owner = module.modname;
        compilerFallbackJson.add("{\"address\":" + json(hex(address)) + ",\"block_low\":" + json(hex(low))
            + ",\"block_high\":" + json(hex(high)) + ",\"forced_interpreter\":" + forcedInterpreter
            + ",\"failure\":" + json(failure) + ",\"owner\":" + json(owner)
            + ",\"thread_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
    }

    /** Called after the normal emulator loop resumes the nominal Jpcsp clock. */
    public static void clockResumed() {
        if (!scheduledFixtureRunning) return;
        clockEvents.add("{\"phase\":\"emulator_run_clock_resume\",\"paused\":" + Emulator.getClock().isPaused()
            + ",\"microtime\":" + Emulator.getClock().microTime()
            + ",\"current_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
    }

    /** A CPU-only Registry fixture must never initialize the renderer or a shared GL context. */
    public static void rejectGraphicsInitialization(String callsite) {
        if (!"scheduled".equals(MODE)) return;
        StringWriter trace = new StringWriter();
        new Exception("renderer initialization rejected at " + callsite).printStackTrace(new PrintWriter(trace));
        graphicsJson = "{\"rejected_callsite\":" + json(callsite) + ",\"rejected_calls\":1,\"stack\":" + json(trace.toString()) + "}";
        failScheduled("renderer initialization is forbidden in the CPU-only Registry scheduler fixture at " + callsite);
    }

    /** Omit only host presentation while the CPU-only Registry contract is active. */
    public static boolean suppressDisplayForCpuFixture() {
        return "scheduled".equals(MODE) && scheduledFixtureRunning && !scheduledFixtureFinished;
    }
    public static void recordDisplayPaintSuppressed() {
        displayPaintsSuppressed++;
        updateGraphicsJson();
    }
    public static void recordDisplayStepSuppressed() {
        displayStepsSuppressed++;
        updateGraphicsJson();
    }
    private static void updateGraphicsJson() {
        graphicsJson = "{\"host_presentation_suppressed\":true"
            + ",\"awt_gl_canvas_paint_calls_suppressed\":" + displayPaintsSuppressed
            + ",\"sce_display_step_calls_suppressed\":" + displayStepsSuppressed
            + ",\"scope\":\"AWTGLCanvas_sceDisplay.paint(Graphics) skips render(); sceDisplay.step skips presentation dirty flags, lastUpdate and AsyncDisplayThread.display()\""
            + ",\"renderer_factory_and_VideoEngine_start_still_fenced\":true,\"rejected_calls\":0}";
    }

    private static void bridge(Processor processor, ImportCall call, int instructionPc) {
        if (bridging || call.address == 0 || call.function.getNid() != call.nid) {
            throw new IllegalStateException("recursive or invalid Registry import bridge");
        }
        CpuState entryCpu = processor.cpu;
        int callerThread = Modules.ThreadManForUserModule.getCurrentThreadID();
        String beforeCpu = cpuStateJson(entryCpu);
        String beforeThread = currentThreadStateJson();
        int caller = entryCpu._ra;
        int a0 = entryCpu.getRegister(4), a1 = entryCpu.getRegister(5), a2 = entryCpu.getRegister(6), a3 = entryCpu.getRegister(7);
        activeImport = call;
        activeProviderNid = call.nid;
        activeProviderCpu = null;
        activeProviderCallerUid = callerThread;
        activeProviderReturnRa = caller;
        activeProviderResultSeen = false;
        activeProviderSavedContextSeen = false;
        activeProviderSavedContext = "null";
        providerEntered = false;
        providerReturned = false;
        activeProviderResult = Integer.MIN_VALUE;
        bridging = true;
        try {
            RuntimeContext.call(call.address);
            if (!providerEntered || !providerReturned) throw new IllegalStateException("compiled HLE bridge did not witness provider call and return: " + call.function.getFunctionName());
            int result = activeProviderResult;
            CpuState providerExitCpuObject = processor.cpu;
            int providerExitThreadId = Modules.ThreadManForUserModule.getCurrentThreadID();
            String providerExitCpu = cpuStateJson(providerExitCpuObject);
            String providerExitThread = currentThreadStateJson();
            boolean cpuObjectSwitched = providerExitCpuObject != entryCpu;
            boolean threadSwitched = providerExitThreadId != callerThread;
            callJson.add("{\"library\":" + json(call.library) + ",\"method\":" + json(call.function.getFunctionName())
                + ",\"nid\":" + json(hex(call.nid)) + ",\"stub\":" + json(hex(call.address))
                + ",\"syscall\":" + json(hex(call.syscall)) + ",\"args\":[" + json(hex(a0)) + "," + json(hex(a1))
                + "," + json(hex(a2)) + "," + json(hex(a3)) + "],\"instruction_pc\":" + json(hex(instructionPc))
                + ",\"caller_ra\":" + json(hex(caller)) + ",\"before_cpu\":" + beforeCpu
                + ",\"before_thread\":" + beforeThread + ",\"provider_exit_cpu\":" + providerExitCpu
                + ",\"provider_exit_thread\":" + providerExitThread + ",\"provider_result\":" + json(hex(result))
                + ",\"cpu_object_switched\":" + cpuObjectSwitched + ",\"thread_switched\":" + threadSwitched + "}");
            if (cpuObjectSwitched || threadSwitched) {
                String reason = "pinned HLE provider switched execution context at " + call.function.getFunctionName()
                    + " (caller UID " + hex(callerThread) + ", current UID " + hex(providerExitThreadId)
                    + ", CPU object changed " + cpuObjectSwitched + ")";
                callJson.add("{\"case\":\"bridge_scheduler_handoff\",\"method\":" + json(call.function.getFunctionName())
                    + ",\"nid\":" + json(hex(call.nid)) + ",\"caller_thread_uid\":" + json(hex(callerThread))
                    + ",\"current_thread_uid\":" + json(hex(providerExitThreadId))
                    + ",\"caller_cpu_identity\":" + System.identityHashCode(entryCpu)
                    + ",\"current_cpu_identity\":" + System.identityHashCode(providerExitCpuObject)
                    + ",\"cpu_object_switched\":" + cpuObjectSwitched + ",\"thread_switched\":" + threadSwitched
                    + ",\"provider_result\":" + json(hex(result)) + ",\"provider_exit_cpu\":" + providerExitCpu
                    + ",\"provider_exit_thread\":" + providerExitThread + ",\"reason\":" + json(reason) + "}");
                throw new SchedulerHandoffException(reason);
            }
            entryCpu._ra = caller;
            entryCpu.pc = caller;
            entryCpu.npc = caller + 4;
            callJson.add("{\"case\":" + json("bridge_resume." + call.function.getFunctionName())
                + ",\"stub\":" + json(hex(call.address)) + ",\"syscall\":" + json(hex(call.syscall))
                + ",\"resume_cpu\":" + cpuStateJson(entryCpu) + ",\"resume_thread\":" + currentThreadStateJson() + "}");
        } catch (SchedulerHandoffException failure) {
            StringWriter trace = new StringWriter();
            failure.printStackTrace(new PrintWriter(trace));
            dependencyFailureTrace = trace.toString();
            throw failure;
        } catch (Throwable failure) {
            StringWriter trace = new StringWriter();
            failure.printStackTrace(new PrintWriter(trace));
            dependencyFailureTrace = trace.toString();
            throw new IllegalStateException("HLE dependency failed at " + hex(call.address) + " " + call.library + "[" + hex(call.nid) + "]", failure);
        } finally {
            bridging = false;
            activeProviderNid = 0;
            activeImport = null;
        }
    }

    /** Called before each interpreter instruction. Returns true only for a bridged import stub. */
    public static boolean beforeInstruction(Processor processor, int pc, int opcode) {
        if (scheduledFixtureRunning && !executingRegistry) {
            guardScheduledInterpreterInstruction(pc, opcode, "Processor.interpret");
            return false;
        }
        int slot = ringCount++ & 127;
        ringPc[slot] = pc;
        ringWord[slot] = opcode;
        if (!executingRegistry) return false;
        if (bridging) throw new IllegalStateException("HLE dependency attempted undeclared guest instruction fetch at " + hex(pc));
        ImportCall call = imports.get(pc);
        if (call != null) {
            if (opcode != 0x03E00008 && (opcode >>> 26) != 2) throw new IllegalStateException("registered import stub changed during execution at " + hex(pc));
            bridge(processor, call, pc);
            return true;
        }
        if (!registryText(pc)) throw new IllegalStateException("original Registry execution escaped fenced PRX text at " + hex(pc));
        if (++instructions > INSTRUCTION_LIMIT) throw new IllegalStateException("Registry instruction budget exceeded");
        int physical = pc & 0x1FFFFFFF;
        int major = opcode >>> 26;
        if ((opcode & 0xFC00003F) == 0x0000000C || major == 63) {
            throw new IllegalStateException("undeclared syscall/emulator opcode inside original Registry text at " + hex(pc));
        }
        int page = physical & ~0xFFF;
        Integer prior = instructionPages.get(page);
        instructionPages.put(page, prior == null ? 1 : prior + 1);
        return false;
    }

    /** Covers InterpretExecutable's direct simple-block loop and CachedInterpreter, which bypass Processor.interpret. */
    public static synchronized boolean beforeInterpretedInstruction(int pc, int opcode, String instructionClass, String path) {
        if (scheduledFixtureRunning && !executingRegistry) {
            guardScheduledInterpreterInstruction(pc, opcode, path + ":" + instructionClass);
            return false;
        }
        if (executingRegistry) return beforeInstruction(Emulator.getProcessor(), pc, opcode);
        return false;
    }

    private static void guardScheduledInterpreterInstruction(int pc, int opcode, String path) {
        if (scheduledFixtureFinished) throw new IllegalStateException("interpreter continued after the Registry fixture had stopped");
        Thread runtimeThread = Thread.currentThread();
        int currentUid = Modules.ThreadManForUserModule.getCurrentThreadID();
        if (!"jpcsp.Allegrex.compiler.RuntimeThread".equals(runtimeThread.getClass().getName())
                || currentUid != fixtureThreadUid) {
            failScheduled("unrelated or non-RuntimeThread interpreter fetch during the Registry fixture at " + hex(pc)
                + " (path=" + path + ", java_thread=" + runtimeThread.getClass().getName()
                + ", psp_uid=" + hex(currentUid) + ")");
            throw new IllegalStateException("Registry interpreter fence rejected execution at " + hex(pc));
        }
        if (++scheduledInstructionCount > INSTRUCTION_LIMIT) {
            failScheduled("interpreted Registry fixture instruction budget exceeded");
            throw new IllegalStateException("Registry interpreter instruction budget exceeded");
        }
        int slot = ringCount++ & 127;
        ringPc[slot] = pc;
        ringWord[slot] = opcode;
        activeGuestPc = pc;

        if (helperWords.containsKey(pc)) {
            int expectedWord = helperWords.get(pc).intValue();
            int memoryWord = Memory.getInstance().read32(pc);
            if (expectedWord != opcode || expectedWord != memoryWord) {
                failScheduled("hash-bound helper interpreter opcode mismatch at " + hex(pc)
                    + " (decoded=" + hex(opcode) + ", memory=" + hex(memoryWord) + ", expected=" + hex(expectedWord) + ")");
                throw new IllegalStateException("Registry helper interpreter fence rejected execution at " + hex(pc));
            }
            if (!helperInstructionEvidence.containsKey(pc)) {
                helperInstructionEvidence.put(pc, "{\"pc\":" + json(hex(pc)) + ",\"path\":" + json(path)
                    + ",\"instruction_class\":" + json(instructionClassFromPath(path))
                    + ",\"expected_word\":" + json(hex(expectedWord)) + ",\"interpreted_opcode\":" + json(hex(opcode))
                    + ",\"memory_word_at_guard\":" + json(hex(memoryWord)) + "}");
            }
            handleLifetimeOperationMarker(pc);
            if (pc == helperModuleStartCallPc) beginOriginalExport("original.module_start");
            if (pc == helperModuleStartResumePc) {
                finishOriginalExport("original.module_start");
                moduleStartStateJson = registryInitState("after_module_start");
            }
            if (pc == helperOpenCallPc) {
                int moduleStartResult = Memory.getInstance().read32(Emulator.getProcessor().cpu._sp + helperModuleStartResultOffset);
                String witness = registryInitWitnessJson(moduleStartResult);
                callJson.add("{\"case\":\"registry_module_init_gate_before_open\",\"witness\":" + witness + "}");
                if (moduleStartResult != 0 || !registryInitWitnessReady(moduleStartResult)) {
                    failScheduled("original Registry module_start did not establish live provider mutex/VPL UIDs; Open was not called");
                    throw new IllegalStateException("Registry initialization gate rejected Open");
                }
                beginOriginalExport("original.sceRegOpenRegistry.empty_root_mode2");
            }
            if (pc == helperOpenResumePc) {
                finishOriginalExport("original.sceRegOpenRegistry.empty_root_mode2");
                openStateJson = registryInitState("after_open");
            }
            if (pc == helperCloseCallPc) beginOriginalExport("original.sceRegCloseRegistry");
            if (pc == helperCloseResumePc) finishOriginalExport("original.sceRegCloseRegistry");
            if (pc == helperTerminalPc) finishScheduledOperation();
            return;
        }

        ImportCall imported = importForGuestPc(pc);
        if (imported != null) {
            compilerFallbackJson.add("{\"interpreter_import_rejection\":true,\"pc\":" + json(hex(pc))
                + ",\"stub\":" + json(hex(imported.address)) + ",\"library\":" + json(imported.library)
                + ",\"nid\":" + json(hex(imported.nid)) + ",\"path\":" + json(path)
                + ",\"syscall_dispatch\":\"pinned HLE SyscallHandler.interpreted path uses unsupportedSyscall; provider is not invoked\"}");
            failScheduled("Registry declared import reached interpreter instead of the compiled exact-provider path: "
                + imported.library + "[" + hex(imported.nid) + "] at " + hex(pc));
            throw new IllegalStateException("interpreted HLE import rejected at " + hex(pc));
        }
        if (registryText(pc)) {
            int memoryWord = Memory.getInstance().read32(pc);
            if (activeOriginalExport == null) {
                failScheduled("original Registry PRX instruction ran outside a declared export: " + hex(pc));
                throw new IllegalStateException("Registry export fence rejected execution at " + hex(pc));
            }
            if (memoryWord != opcode) {
                failScheduled("original Registry interpreter opcode differs from loaded PRX memory at " + hex(pc)
                    + " (decoded=" + hex(opcode) + ", memory=" + hex(memoryWord) + ")");
                throw new IllegalStateException("Registry memory fence rejected execution at " + hex(pc));
            }
            int major = opcode >>> 26;
            if ((opcode & 0xFC00003F) == 0x0000000C || major == 63) {
                failScheduled("undeclared syscall/emulator opcode in interpreted original Registry text at " + hex(pc));
                throw new IllegalStateException("Registry interpreter syscall fence rejected execution at " + hex(pc));
            }
            recordOriginalExportInstruction(pc, opcode, memoryWord, path + ":" + instructionClassFromPath(path));
            int physical = pc & 0x1FFFFFFF;
            int page = physical & ~0xFFF;
            Integer prior = instructionPages.get(page);
            instructionPages.put(page, prior == null ? 1 : prior + 1);
            return;
        }
        failScheduled("interpreter fetch escaped original Registry text and the hash-bound fixture helper at " + hex(pc)
            + " (path=" + path + ")");
        throw new IllegalStateException("Registry interpreter fence rejected execution at " + hex(pc));
    }

    private static String instructionClassFromPath(String path) {
        int separator = path.indexOf(':');
        return separator < 0 ? path : path.substring(separator + 1);
    }

    private static String pageJson() {
        StringBuilder out = new StringBuilder();
        for (Map.Entry<Integer, Integer> entry : instructionPages.entrySet()) {
            if (out.length() != 0) out.append(',');
            out.append(json(hex(entry.getKey()))).append(':').append(entry.getValue());
        }
        return out.toString();
    }

    private static String ringJson() {
        StringBuilder out = new StringBuilder();
        int count = Math.min(ringCount, ringPc.length);
        for (int i = 0; i < count; ++i) {
            if (i != 0) out.append(',');
            int slot = (ringCount - count + i) & 127;
            out.append('[').append(json(hex(ringPc[slot]))).append(',').append(json(hex(ringWord[slot]))).append(']');
        }
        return out.toString();
    }

    private static int callExport(String label, int entry, int... args) {
        Processor processor = Emulator.getProcessor();
        CpuState entryCpu = processor.cpu;
        CpuState saved = new CpuState(entryCpu);
        int savedStatus = processor.cp0.getStatus();
        int callerThread = Modules.ThreadManForUserModule.getCurrentThreadID();
        instructions = 0;
        instructionPages.clear();
        entryCpu.pc = entry;
        entryCpu.npc = entry + 4;
        entryCpu._ra = RETURN;
        entryCpu._gp = registryModule.gp_value;
        entryCpu._t9 = entry;
        for (int index = 0; index < 4; ++index) entryCpu.setRegister(4 + index, index < args.length ? args[index] : 0);
        executingRegistry = true;
        int result;
        try {
            int steps = 0;
            while (true) {
                int currentThread = Modules.ThreadManForUserModule.getCurrentThreadID();
                if (processor.cpu != entryCpu || currentThread != callerThread) {
                    String reason = "Registry export lost its scheduled caller before returning: " + label
                        + " (caller UID " + hex(callerThread) + ", current UID " + hex(currentThread)
                        + ", CPU object changed " + (processor.cpu != entryCpu) + ")";
                    callJson.add("{\"case\":\"export_scheduler_handoff\",\"label\":" + json(label)
                        + ",\"caller_thread_uid\":" + json(hex(callerThread))
                        + ",\"current_thread_uid\":" + json(hex(currentThread))
                        + ",\"caller_cpu_identity\":" + System.identityHashCode(entryCpu)
                        + ",\"current_cpu_identity\":" + System.identityHashCode(processor.cpu)
                        + ",\"reason\":" + json(reason) + "}");
                    throw new SchedulerHandoffException(reason);
                }
                if (entryCpu.pc == RETURN) break;
                if (++steps > INSTRUCTION_LIMIT * 2) throw new IllegalStateException("Registry call did not return to fixture continuation: " + label);
                processor.step();
            }
            result = entryCpu._v0;
            if (processor.cp0.getStatus() != savedStatus) throw new IllegalStateException("Registry call changed interrupt status: " + label);
            callJson.add("{\"case\":" + json(label) + ",\"entry\":" + json(hex(entry))
                + ",\"args\":[" + joinArgs(args) + "],\"result\":" + json(hex(result))
                + ",\"instructions\":" + instructions + ",\"pages\":{" + pageJson() + "}}");
        } finally {
            executingRegistry = false;
            int currentThread = Modules.ThreadManForUserModule.getCurrentThreadID();
            if (processor.cpu == entryCpu && currentThread == callerThread) {
                entryCpu.copy(saved);
            } else {
                String reason = "saved CPU snapshot not restored because the export caller is no longer current";
                callJson.add("{\"case\":\"export_snapshot_restore_skipped\",\"label\":" + json(label)
                    + ",\"caller_thread_uid\":" + json(hex(callerThread))
                    + ",\"current_thread_uid\":" + json(hex(currentThread))
                    + ",\"caller_cpu_identity\":" + System.identityHashCode(entryCpu)
                    + ",\"current_cpu_identity\":" + System.identityHashCode(processor.cpu)
                    + ",\"reason\":" + json(reason) + "}");
            }
        }
        return result;
    }

    private static String joinArgs(int[] args) {
        StringBuilder out = new StringBuilder();
        for (int i = 0; i < args.length; ++i) { if (i != 0) out.append(','); out.append(json(hex(args[i]))); }
        return out.toString();
    }

    private static void writeWord(int address, int value) { Memory.getInstance().write32(address, value); }
    private static void writeBytes(int address, byte[] bytes) {
        for (int i = 0; i < bytes.length; ++i) Memory.getInstance().write8(address + i, bytes[i]);
    }
    private static byte[] readBytes(int address, int length) {
        byte[] result = new byte[length];
        for (int i = 0; i < length; ++i) result[i] = (byte) Memory.getInstance().read8(address + i);
        return result;
    }
    private static boolean sameBytes(int address, byte[] expected) {
        for (int i = 0; i < expected.length; ++i) if ((byte) Memory.getInstance().read8(address + i) != expected[i]) return false;
        return true;
    }

    private static String bytesHex(byte[] bytes) {
        StringBuilder out = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) out.append(String.format("%02x", value & 0xFF));
        return out.toString();
    }

    private static String bytesHex(byte[] bytes, int offset, int length) {
        byte[] slice = new byte[length];
        System.arraycopy(bytes, offset, slice, 0, length);
        return bytesHex(slice);
    }

    private static int[] calleeSavedWords(CpuState cpu) {
        return new int[] { cpu.getRegister(16), cpu.getRegister(17), cpu.getRegister(18), cpu.getRegister(19),
            cpu.getRegister(20), cpu.getRegister(21), cpu.getRegister(22), cpu.getRegister(23), cpu.getRegister(30) };
    }

    private static String calleeSavedJson(int[] values) {
        String[] names = new String[] { "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8_fp" };
        StringBuilder out = new StringBuilder("{");
        for (int i = 0; i < values.length; ++i) {
            if (i != 0) out.append(',');
            out.append(json(names[i])).append(':').append(json(hex(values[i])));
        }
        return out.append('}').toString();
    }

    private static boolean sameWords(int[] left, int[] right) {
        if (left.length != right.length) return false;
        for (int i = 0; i < left.length; ++i) if (left[i] != right[i]) return false;
        return true;
    }

    private static CpuState operationCpu(String phase, String label) {
        CpuState cpu = RuntimeContext.cpu;
        jpcsp.Allegrex.compiler.RuntimeThread runtimeThread = RuntimeContext.getRuntimeThread();
        SceKernelThreadInfo owner = runtimeThread == null ? null : runtimeThread.getThreadInfo();
        int currentUid = Modules.ThreadManForUserModule.getCurrentThreadID();
        if (cpu == null || owner == null || owner.uid != fixtureThreadUid || currentUid != fixtureThreadUid) {
            failScheduled("Registry operation witness lost its scheduled VSH RuntimeThread at " + phase + " for " + label
                + " (owner=" + (owner == null ? "null" : hex(owner.uid)) + ", selected=" + hex(currentUid)
                + ", execution_banks=" + executionBanksJson(cpu) + ")");
            return null;
        }
        return cpu;
    }

    private static boolean beginOperation(OperationMarker marker, int pc) {
        if (!registryInitGatePassed && "open".equals(marker.kind)) {
            CpuState gateCpu = operationCpu("module-init-gate", marker.label);
            if (gateCpu == null) return false;
            int moduleResult = Memory.getInstance().read32(gateCpu._sp + helperModuleStartResultOffset);
            String witness = registryInitWitnessJson(moduleResult);
            callJson.add("{\"case\":\"registry_module_init_gate_before_open\",\"operation\":" + json(marker.label)
                + ",\"witness\":" + witness + "}");
            if (moduleResult != 0 || !registryInitWitnessReady(moduleResult)) {
                failScheduled("original Registry module_start did not establish live provider mutex/VPL UIDs; Open was not called");
                return false;
            }
            registryInitGatePassed = true;
        }
        if (activeOperation != null) {
            failScheduled("nested Registry operation witness at " + hex(pc) + " while " + activeOperation.marker.label + " is active");
            return false;
        }
        CpuState cpu = operationCpu("entry", marker.label);
        if (cpu == null) return false;
        int[] args = new int[] { cpu.getRegister(4), cpu.getRegister(5), cpu.getRegister(6), cpu.getRegister(7) };
        int param = -1;
        int output = -1;
        int windowAddress = -1;
        byte[] paramBefore = null;
        byte[] windowBefore = null;
        if ("open".equals(marker.kind)) {
            param = args[0];
            output = args[2];
            if (param != cpu._sp + marker.paramOffset || output != param + 0x124 || args[1] != marker.mode
                    || !callerMemoryWindow(param - 16, 0x148)) {
                failScheduled("Registry Open helper arguments do not match the authored RegParam/output layout at " + marker.label);
                return false;
            }
            windowAddress = param - 16;
            paramBefore = readBytes(param, PARAM_SIZE);
            windowBefore = readBytes(windowAddress, 0x148);
        } else {
            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;
            int observedParamOffset = outputOffsetForOpen(observationBuffer) - 0x124;
            windowAddress = cpu._sp + observedParamOffset - 16;
            if (!callerMemoryWindow(windowAddress, 0x148)) {
                failScheduled("Registry Close observation window is outside the authored caller RAM at " + marker.label);
                return false;
            }
            windowBefore = readBytes(windowAddress, 0x148);
        }
        activeOperation = new ActiveOperation(marker, param, output, windowAddress, paramBefore, windowBefore,
            args, cpu, executionBanksJson(cpu), calleeSavedJson(calleeSavedWords(cpu)), cpu._ra, cpu._sp, cpu._gp, pc);
        beginOriginalExport(marker.label);
        return true;
    }

    private static void finishOperation(OperationMarker marker, int pc) {
        if (activeOperation == null || activeOperation.marker != marker) {
            failScheduled("Registry operation returned without its matching entry witness at " + hex(pc) + " for " + marker.label);
            return;
        }
        CpuState cpu = operationCpu("return", marker.label);
        if (cpu == null) return;
        ActiveOperation active = activeOperation;
        final int expectedContinuation = active.callPc + 8;
        if (pc != expectedContinuation || cpu._ra != expectedContinuation) {
            failScheduled("Registry export did not return to its authored JALR continuation: " + marker.label);
            return;
        }
        int result = cpu._v0;
        int instructionCount = activeOriginalExportInstructionCount;
        boolean traceTruncated = originalExportTraceTruncated;
        finishOriginalExport(marker.label);
        int[] savedAfter = calleeSavedWords(cpu);
        String calleeAfter = calleeSavedJson(savedAfter);
        boolean calleePreserved = active.calleeSavedBefore.equals(calleeAfter);
        String inputJson = "null";
        String outputJson = "null";
        String guardsJson = "null";
        if ("open".equals(marker.kind)) {
            byte[] paramAfter = readBytes(active.param, PARAM_SIZE);
            byte[] windowAfter = readBytes(active.windowAddress, 0x148);
            int outputBefore = Memory.getInstance().read32(active.output);
            // The pre-call word is retained from the exact helper buffer snapshot.
            int outputBeforeSnapshot = ((active.windowBefore[0x134] & 0xFF))
                | ((active.windowBefore[0x135] & 0xFF) << 8)
                | ((active.windowBefore[0x136] & 0xFF) << 16)
                | ((active.windowBefore[0x137] & 0xFF) << 24);
            inputJson = "{\"param_address\":" + json(hex(active.param)) + ",\"param_size\":" + PARAM_SIZE
                + ",\"before_hex\":" + json(bytesHex(active.paramBefore))
                + ",\"after_hex\":" + json(bytesHex(paramAfter)) + "}";
            outputJson = "{\"address\":" + json(hex(active.output))
                + ",\"before_word\":" + json(hex(outputBeforeSnapshot))
                + ",\"after_word\":" + json(hex(outputBefore))
                + ",\"changed\":" + (outputBefore != outputBeforeSnapshot) + "}";
            guardsJson = "{\"window_address\":" + json(hex(active.windowAddress)) + ",\"window_length\":328"
                + ",\"before_hex\":" + json(bytesHex(active.windowBefore))
                + ",\"after_hex\":" + json(bytesHex(windowAfter))
                + ",\"param_offset\":16,\"output_offset\":308"
                + ",\"leading_before_hex\":" + json(bytesHex(active.windowBefore, 0, 16))
                + ",\"leading_after_hex\":" + json(bytesHex(windowAfter, 0, 16))
                + ",\"trailing_before_hex\":" + json(bytesHex(active.windowBefore, 0x138, 16))
                + ",\"trailing_after_hex\":" + json(bytesHex(windowAfter, 0x138, 16)) + "}";
        } else {
            byte[] windowAfter = readBytes(active.windowAddress, 0x148);
            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;
            guardsJson = "{\"observation_buffer\":" + json(observationBuffer)
                + ",\"window_address\":" + json(hex(active.windowAddress)) + ",\"window_length\":328"
                + ",\"before_hex\":" + json(bytesHex(active.windowBefore))
                + ",\"after_hex\":" + json(bytesHex(windowAfter))
                + ",\"param_offset\":16,\"output_offset\":308"
                + ",\"leading_before_hex\":" + json(bytesHex(active.windowBefore, 0, 16))
                + ",\"leading_after_hex\":" + json(bytesHex(windowAfter, 0, 16))
                + ",\"trailing_before_hex\":" + json(bytesHex(active.windowBefore, 0x138, 16))
                + ",\"trailing_after_hex\":" + json(bytesHex(windowAfter, 0x138, 16)) + "}";
        }
        boolean sameCpuObject = active.entryCpu == cpu;
        String witness = "{\"instruction_count\":" + instructionCount + ",\"trace_truncated\":" + traceTruncated
            + ",\"call_pc\":" + json(hex(active.callPc)) + ",\"continuation_pc\":" + json(hex(expectedContinuation))
            + ",\"actual_resume_pc\":" + json(hex(pc)) + ",\"cpu_pc_observed\":" + json(hex(cpu.pc))
            + ",\"entry_ra\":" + json(hex(active.raBefore)) + ",\"return_ra\":" + json(hex(cpu._ra))
            + ",\"entry_sp\":" + json(hex(active.spBefore)) + ",\"return_sp\":" + json(hex(cpu._sp))
            + ",\"entry_gp\":" + json(hex(active.gpBefore)) + ",\"return_gp\":" + json(hex(cpu._gp))
            + ",\"entry_cpu_identity\":" + System.identityHashCode(active.entryCpu)
            + ",\"return_cpu_identity\":" + System.identityHashCode(cpu)
            + ",\"same_cpu_object\":" + sameCpuObject
            + ",\"callee_saved_before\":" + active.calleeSavedBefore
            + ",\"callee_saved_after\":" + calleeAfter
            + ",\"callee_saved_preserved\":" + calleePreserved
            + ",\"execution_banks_entry\":" + active.entryBanks
            + ",\"execution_banks_return\":" + executionBanksJson(cpu) + "}";
        String record = "{\"case\":" + json(marker.label)
            + ",\"export\":" + json("open".equals(marker.kind) ? "sceRegOpenRegistry" : "sceRegCloseRegistry")
            + ",\"library\":" + json(exportLibraryByNid.get(Integer.valueOf("open".equals(marker.kind) ? OPEN_NID : CLOSE_NID))) + ",\"nid\":"
            + json(hex("open".equals(marker.kind) ? OPEN_NID : CLOSE_NID))
            + ",\"args\":[" + joinArgs(active.args) + "]"
            + ",\"result\":" + json(hex(result)) + ",\"result_kind\":" + json(result == 0 ? "success" : "error")
            + ",\"complete\":true,\"input\":" + inputJson + ",\"output\":" + outputJson
            + ",\"guards\":" + guardsJson + ",\"witness\":" + witness + "}";
        operationJson.add(record);
        completedOperations.put(marker.label, Boolean.TRUE);
        if (result == 0) ++operationSuccessCount; else ++operationErrorCount;
        activeOperation = null;
        if ("open".equals(marker.kind)) openStateJson = registryInitState("after_" + marker.label);
    }

    private static boolean finalizeOperationPlan(int sp) {
        for (OperationPlan plan : operationPlans) {
            if (completedOperations.containsKey(plan.label)) continue;
            if (plan.conditionOpenLabel != null && plan.resultOffset >= 0) {
                int conditionResult = Memory.getInstance().read32(sp + plan.resultOffset);
                if (conditionResult != 0) {
                    operationJson.add("{\"case\":" + json(plan.label) + ",\"executed\":false,\"complete\":true"
                        + ",\"skipped_because\":" + json(plan.conditionOpenLabel + " returned " + hex(conditionResult))
                        + ",\"result\":null}");
                    ++operationSkippedCount;
                    continue;
                }
            }
            error = "scheduled helper completed without a required original Registry operation witness: " + plan.label;
            return false;
        }
        return activeOperation == null;
    }

    private static void handleLifetimeOperationMarker(int pc) {
        if (!"handle-lifetime".equals(CASE)) return;
        OperationMarker call = operationCallMarkers.get(Integer.valueOf(pc));
        if (call != null) {
            beginOperation(call, pc);
            return;
        }
        OperationMarker resume = operationResumeMarkers.get(Integer.valueOf(pc));
        if (resume != null) finishOperation(resume, pc);
    }

    private static String helperSha256(int[] words) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        for (int word : words) {
            digest.update((byte) word);
            digest.update((byte) (word >>> 8));
            digest.update((byte) (word >>> 16));
            digest.update((byte) (word >>> 24));
        }
        StringBuilder result = new StringBuilder();
        for (byte value : digest.digest()) result.append(String.format("%02x", value & 0xFF));
        return result.toString();
    }

    private static void runScheduledFixtureSetup() throws Exception {
        File loaded = new File(registryModule.pspfilename);
        String inputSha = sha256(loaded);
        if (!inputSha.equalsIgnoreCase(EXPECTED_SHA)) throw new IllegalStateException("loaded Registry PRX hash mismatch: " + inputSha);
        if (registryModule.text_size <= 0 || !ram(registryModule.text_addr, registryModule.text_size)) throw new IllegalStateException("original Registry text range is not valid guest RAM");
        if (!RuntimeContext.initialise()) throw new IllegalStateException("pinned Jpcsp RuntimeContext is disabled; HLE import bridge cannot execute");
        resolveImports();
        int openEntry = export(OPEN_NID, "sceRegOpenRegistry");
        int closeEntry = export(CLOSE_NID, "sceRegCloseRegistry");
        int moduleStart = registryModule.module_start_func;
        if (!registryText(moduleStart)) throw new IllegalStateException("original Registry module_start is outside the module text range");

        blockedPriorThread = Modules.ThreadManForUserModule.getCurrentThread();
        if (blockedPriorThread == null) throw new IllegalStateException("ThreadMan has no loader thread to block through its public sleep API");
        int priorThreadId = blockedPriorThread.uid;
        int priorPriority = blockedPriorThread.currentPriority;
        CpuState priorCpu = Emulator.getProcessor().cpu;
        if (priorCpu._gp != registryModule.gp_value) {
            throw new IllegalStateException("loaded Registry's current PSP caller GP is not the LoadCore Registry module GP: "
                + hex(priorCpu._gp) + " versus " + hex(registryModule.gp_value));
        }

        helperAllocationSize = "handle-lifetime".equals(CASE) ? 0x1000 : 0x400;
        int memoryUid = Modules.SysMemUserForUserModule.sceKernelAllocPartitionMemory(
            jpcsp.HLE.modules.SysMemUserForUser.USER_PARTITION_ID, "RegistryFixtureCode",
            jpcsp.HLE.modules.SysMemUserForUser.PSP_SMEM_Low, helperAllocationSize, 0);
        if (memoryUid <= 0) throw new IllegalStateException("public user-partition SysMem allocation failed: " + hex(memoryUid));
        helperMemoryUid = memoryUid;
        helperAddress = Modules.SysMemUserForUserModule.sceKernelGetBlockHeadAddr(memoryUid);
        if (!userRam(helperAddress, helperAllocationSize) || (helperAddress & 3) != 0) throw new IllegalStateException("fixture helper block is not aligned PSP user RAM");
        int[] code = "handle-lifetime".equals(CASE)
            ? makeHandleLifetimeHelper(helperAddress, moduleStart, openEntry, closeEntry)
            : makeHelper(helperAddress, moduleStart, openEntry, closeEntry);
        if (code.length * 4 > helperAllocationSize)
            throw new IllegalStateException("authored helper exceeds its SysMem allocation");
        writeWords(helperAddress, code);
        for (int index = 0; index < code.length; ++index) {
            if (Memory.getInstance().read32(helperAddress + index * 4) != code[index]) {
                throw new IllegalStateException("fixture helper write verification failed at " + hex(helperAddress + index * 4));
            }
        }
        RuntimeContext.removeCodeBlocks(helperAddress, code.length * 4);
        helperCodeCacheJson = "{\"api\":\"pinned RuntimeContext.removeCodeBlocks\",\"range_start\":" + json(hex(helperAddress))
            + ",\"range_size\":" + json(hex(code.length * 4)) + ",\"write_readback_verified\":true"
            + ",\"source_limit\":\"removes overlapping codeBlocks entries but does not clear fastExecutableLookup\"}";
        helperInstructionPolicyJson = "{\"source\":\"CompilerContext.optimizeSequence\",\"effect\":\"skipped only for code blocks overlapping the generated helper or original Registry PRX text\"}";
        String helperHash = helperSha256(code);

        if (!("vsh".equals(CALLER_PROFILE) || "vsh-created-worker".equals(CALLER_PROFILE))) {
            throw new IllegalArgumentException("unknown Registry caller profile: " + CALLER_PROFILE);
        }
        int requestedAttr = "vsh-created-worker".equals(CALLER_PROFILE) ? 0x00104000
            : SceKernelThreadInfo.PSP_THREAD_ATTR_VSH;
        int childId = Modules.ThreadManForUserModule.sceKernelCreateThread(
            "registry-vsh-reference", helperAddress, 0x10, 0x8000,
            requestedAttr, 0);
        if (childId <= 0) throw new IllegalStateException("sceKernelCreateThread failed: " + hex(childId));
        fixtureThreadUid = childId;
        int sleepResult = Modules.ThreadManForUserModule.sceKernelSleepThread();
        int afterSleepUid = Modules.ThreadManForUserModule.getCurrentThreadID();
        if (sleepResult != 0 || !blockedPriorThread.isWaiting() || afterSleepUid == priorThreadId) {
            throw new IllegalStateException("public sceKernelSleepThread did not leave the prior loader thread blocked: result="
                + hex(sleepResult) + " status=" + hex(blockedPriorThread.status) + " current=" + hex(afterSleepUid));
        }
        int startResult = Modules.ThreadManForUserModule.sceKernelStartThread(childId, 0, TPointer.NULL);
        if (startResult != 0) throw new IllegalStateException("sceKernelStartThread failed: " + hex(startResult));
        fixtureThread = Modules.ThreadManForUserModule.getCurrentThread();
        int selectedUidAfterStart = Modules.ThreadManForUserModule.getCurrentThreadID();
        int stackAddress = fixtureThread == null ? 0 : fixtureThread.getStackAddr();
        int stackSize = fixtureThread == null ? 0 : fixtureThread.stackSize;
        CpuState childContextCpu = fixtureThread == null ? null : fixtureThread.cpuContext;
        Processor selectedProcessor = Emulator.getProcessor();
        CpuState selectedCpu = selectedProcessor == null ? null : selectedProcessor.cpu;
        boolean childPresent = fixtureThread != null;
        boolean childUidMatches = childPresent && fixtureThread.uid == childId;
        boolean selectedUidMatches = selectedUidAfterStart == childId;
        boolean childContextPresent = childContextCpu != null;
        boolean childStackInPspRam = childPresent && ram(stackAddress, stackSize);
        boolean childStackInUserRam = childPresent && userRam(stackAddress, stackSize);
        boolean childGpMatches = childContextPresent && childContextCpu._gp == registryModule.gp_value;
        boolean childSpInStack = childContextPresent && childStackInPspRam
            && stackPointerInRange(childContextCpu._sp, stackAddress, stackSize);
        String stackMemoryDomain = !childPresent ? "unavailable"
            : childStackInUserRam ? "user_psp_ram"
            : childStackInPspRam ? "non_user_psp_ram" : "outside_psp_ram";
        threadJson = "{\"created_by\":\"ThreadManForUser.sceKernelCreateThread\",\"started_by\":\"ThreadManForUser.sceKernelStartThread\""
            + ",\"caller_profile\":" + json(CALLER_PROFILE) + ",\"requested_attr\":" + json(hex(requestedAttr))
            + ",\"prior_thread_uid\":" + json(hex(priorThreadId)) + ",\"prior_priority\":" + priorPriority
            + ",\"prior_status_after_sleep\":" + json(hex(blockedPriorThread.status))
            + ",\"prior_wait_type_after_sleep\":" + json(hex(blockedPriorThread.waitType))
            + ",\"prior_sleep_result\":" + json(hex(sleepResult)) + ",\"current_uid_after_parent_sleep\":" + json(hex(afterSleepUid))
            + ",\"uid\":" + (childPresent ? json(hex(fixtureThread.uid)) : "null")
            + ",\"current_uid\":" + json(hex(selectedUidAfterStart))
            + ",\"priority\":" + (childPresent ? Integer.toString(fixtureThread.currentPriority) : "null")
            + ",\"attr\":" + (childPresent ? json(hex(fixtureThread.attr)) : "null")
            + ",\"resulting_attr\":" + (childPresent ? json(hex(fixtureThread.attr)) : "null")
            + ",\"user_mode\":" + (childPresent ? Boolean.toString(fixtureThread.isUserMode()) : "null")
            + ",\"entry\":" + json(hex(helperAddress))
            + ",\"gp\":" + (childContextPresent ? json(hex(childContextCpu._gp)) : "null")
            + ",\"k1\":" + (childContextPresent ? json(hex(childContextCpu._k1)) : "null")
            + ",\"thread_context_sp\":" + (childContextPresent ? json(hex(childContextCpu._sp)) : "null")
            + ",\"selected_cpu_phase\":\"pre-RunEmu observation only\""
            + ",\"selected_cpu_identity\":" + (selectedCpu == null ? "null" : Integer.toString(System.identityHashCode(selectedCpu)))
            + ",\"selected_cpu_gp\":" + (selectedCpu == null ? "null" : json(hex(selectedCpu._gp)))
            + ",\"selected_cpu_k1\":" + (selectedCpu == null ? "null" : json(hex(selectedCpu._k1)))
            + ",\"selected_cpu_sp\":" + (selectedCpu == null ? "null" : json(hex(selectedCpu._sp)))
            + ",\"stack_start\":" + (childPresent ? json(hex(stackAddress)) : "null")
            + ",\"stack_size\":" + (childPresent ? json(hex(stackSize)) : "null")
            + ",\"stack_memory_domain\":" + json(stackMemoryDomain)
            + ",\"created_with_user_mem_uid\":" + json(hex(memoryUid)) + ",\"helper_start\":" + json(hex(helperAddress))
            + ",\"helper_size\":" + json(hex(helperSize)) + ",\"helper_allocation_size\":" + json(hex(helperAllocationSize))
            + ",\"helper_sha256\":" + json(helperHash) + ",\"helper_terminal_pc\":" + json(hex(helperTerminalPc))
            + ",\"setup_invariants\":{\"child_present\":" + childPresent
            + ",\"child_uid_matches_created_uid\":" + childUidMatches
            + ",\"selected_uid_matches_created_uid\":" + selectedUidMatches
            + ",\"thread_context_present\":" + childContextPresent
            + ",\"stack_in_psp_ram\":" + childStackInPspRam
            + ",\"thread_gp_matches_registry\":" + childGpMatches
            + ",\"thread_sp_inside_stack\":" + childSpInStack + "}}";
        if (fixtureThread == null || fixtureThread.uid != childId) {
            throw new IllegalStateException("ThreadMan did not naturally schedule the VSH fixture child after start");
        }
        if ("vsh-created-worker".equals(CALLER_PROFILE) && !selectedUidMatches) {
            throw new IllegalStateException("ThreadMan current UID does not match the scheduled worker caller");
        }
        if ("vsh".equals(CALLER_PROFILE)) {
            if (fixtureThread.attr != SceKernelThreadInfo.PSP_THREAD_ATTR_VSH
                    || !fixtureThread.isUserMode() || fixtureThread.cpuContext._k1 != 0x00100000
                    || fixtureThread.cpuContext._gp != registryModule.gp_value
                    || !userRam(stackAddress, stackSize)) {
                throw new IllegalStateException("scheduled VSH fixture child does not match the pinned user-thread role, GP, K1, and stack contract");
            }
        } else if (!childContextPresent || !childStackInPspRam || !childGpMatches || !childSpInStack) {
            throw new IllegalStateException("scheduled worker saved CPU context/GP/SP does not match its created user stack and LoadCore Registry GP");
        }

        clockBeforeMicros = Emulator.getClock().microTime();
        clockEvents.add("{\"phase\":\"before_emulator_run\",\"paused\":" + Emulator.getClock().isPaused()
            + ",\"microtime\":" + clockBeforeMicros + ",\"current_uid\":"
            + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
        scheduledStartNanos = System.nanoTime();
        scheduledFixtureRunning = true;
        Thread watchdog = new Thread(new Runnable() {
            @Override public void run() {
                try { Thread.sleep(20000); }
                catch (InterruptedException ignored) { return; }
                if (!scheduledFixtureFinished) failScheduled("20-second bounded RuntimeThread/scheduler fixture deadline expired");
            }
        }, "Registry-fixture-watchdog");
        watchdog.setDaemon(true);
        watchdog.start();
        // Start Jpcsp's normal scheduler/runtime path only after the loader PSP
        // thread is asleep and the isolated VSH child is the sole non-idle PSP
        // thread eligible to run.
        Emulator.getInstance().RunEmu();
    }

    private static void finishScheduledOperation() {
        if (scheduledFixtureFinished) return;
        if ("handle-lifetime".equals(CASE)) {
            CpuState cpu = RuntimeContext.cpu;
            if (cpu == null) {
                error = "Registry handle-lifetime terminal fence has no RuntimeContext CpuState";
            }
            int sp = cpu == null ? 0 : cpu._sp;
            int moduleResult = cpu == null ? helperNoResult
                : Memory.getInstance().read32(sp + helperModuleStartResultOffset);
            boolean plansComplete = cpu != null && finalizeOperationPlan(sp);
            boolean operationComplete = moduleResult == 0 && registryInitGatePassed && plansComplete;
            if (!operationComplete && error == null) error = "original Registry handle-lifetime helper did not capture every required call/conditional outcome";
            status = operationComplete ? "complete" : "error";
            callJson.add("{\"case\":\"original.module_start\",\"entry\":" + json(hex(registryModule.module_start_func))
                + ",\"result\":" + json(hex(moduleResult)) + "}");
            callJson.add("{\"case\":\"registry_operation_summary\",\"case_name\":\"handle-lifetime\""
                + ",\"module_start_result\":" + json(hex(moduleResult))
                + ",\"init_gate_passed\":" + registryInitGatePassed
                + ",\"planned_operations\":" + operationPlans.size()
                + ",\"captured_operations\":" + (operationSuccessCount + operationErrorCount)
                + ",\"positive_success_observations\":" + operationSuccessCount
                + ",\"error_observations\":" + operationErrorCount
                + ",\"conditional_operations_skipped\":" + operationSkippedCount
                + ",\"all_operation_results_captured\":" + plansComplete
                + ",\"errors_are_observations_only\":true"
                + ",\"registry_mutex_uid\":" + json(hex(registryMutexUid))
                + ",\"cleanup_skipped_reason\":\"original Registry module_stop export is absent; provider-domain cleanup is process-scoped\""
                + ",\"operation_failure\":" + json(error) + "}");
            clockEvents.add("{\"phase\":\"fixture_terminal\",\"paused\":" + Emulator.getClock().isPaused()
                + ",\"microtime\":" + Emulator.getClock().microTime() + ",\"elapsed_micros\":"
                + ((System.nanoTime() - scheduledStartNanos) / 1000L) + ",\"current_uid\":"
                + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
            scheduledFixtureFinished = true;
            updateGraphicsJson();
            writeReport();
            System.exit(operationComplete ? 0 : 2);
            return;
        }
        int sp = Emulator.getProcessor().cpu._sp;
        int moduleResult = Memory.getInstance().read32(sp + helperModuleStartResultOffset);
        int openResult = Memory.getInstance().read32(sp + helperOpenResultOffset);
        int handle = Memory.getInstance().read32(sp + helperHandleOffset);
        int closeResult = Memory.getInstance().read32(sp + helperCloseResultOffset);
        boolean openCalled = openResult != helperNoResult;
        boolean closeCalled = closeResult != helperNoResult;
        boolean outputWritten = handle != HANDLE_OUTPUT_SENTINEL;
        boolean operationComplete = moduleResult == 0 && openCalled && openResult == 0
            && outputWritten && closeCalled && closeResult == 0;
        status = operationComplete ? "complete" : "error";
        if (!operationComplete) {
            error = openCalled && openResult == 0 && !outputWritten
                ? "original sceRegOpenRegistry returned success without changing the output word; Close was skipped because no numeric handle was returned"
                : "original Registry helper reached its terminal fence without a complete module_start/Open/Close sequence";
        }
        callJson.add("{\"case\":\"original.module_start\",\"entry\":" + json(hex(registryModule.module_start_func))
            + ",\"result\":" + json(hex(moduleResult)) + "}");
        callJson.add("{\"case\":\"original.sceRegOpenRegistry.empty_root_mode2\",\"entry\":" + json(hex(exportAddress(OPEN_NID)))
            + ",\"param\":" + json(hex(sp + helperParamOffset)) + ",\"mode\":2,\"output\":" + json(hex(sp + helperOutputOffset))
            + ",\"result\":" + (openCalled ? json(hex(openResult)) : "null")
            + ",\"output_word_before\":" + json(hex(HANDLE_OUTPUT_SENTINEL))
            + ",\"output_word_after\":" + (openCalled ? json(hex(handle)) : "null")
            + ",\"output_written\":" + (openCalled && outputWritten)
            + ",\"handle\":" + (openCalled && outputWritten ? json(hex(handle)) : "null") + "}");
        if (closeCalled) callJson.add("{\"case\":\"original.sceRegCloseRegistry\",\"entry\":"
            + json(hex(exportAddress(CLOSE_NID))) + ",\"handle\":" + json(hex(handle)) + ",\"result\":" + json(hex(closeResult)) + "}");
        callJson.add("{\"case\":\"registry_operation_summary\",\"module_start_result\":" + json(hex(moduleResult))
            + ",\"open_result\":" + (openCalled ? json(hex(openResult)) : "null")
            + ",\"handle_output_written\":" + (openCalled && outputWritten)
            + ",\"handle\":" + (openCalled && outputWritten ? json(hex(handle)) : "null")
            + ",\"close_result\":" + (closeCalled ? json(hex(closeResult)) : "null")
            + ",\"registry_mutex_uid\":" + json(hex(registryMutexUid))
            + ",\"registered_import_cleanup_result\":null"
            + ",\"cleanup_skipped_reason\":\"original Registry module_stop export is absent; provider-domain cleanup is process-scoped\""
            + ",\"operation_failure\":" + json(error) + "}");
        clockEvents.add("{\"phase\":\"fixture_terminal\",\"paused\":" + Emulator.getClock().isPaused()
            + ",\"microtime\":" + Emulator.getClock().microTime() + ",\"elapsed_micros\":"
            + ((System.nanoTime() - scheduledStartNanos) / 1000L) + ",\"current_uid\":"
            + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
        scheduledFixtureFinished = true;
        updateGraphicsJson();
        writeReport();
        System.exit(operationComplete ? 0 : 2);
    }

    private static synchronized void failScheduled(String reason) {
        if (scheduledFixtureFinished) return;
        scheduledFixtureFinished = true;
        status = "error";
        error = reason;
        callJson.add("{\"case\":\"scheduled_fixture_rejected\",\"reason\":" + json(reason)
            + ",\"current_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID()))
            + ",\"cpu\":" + cpuStateJson(Emulator.getProcessor().cpu) + "}");
        writeReport();
        System.exit(2);
    }

    private static int exportAddress(int nid) {
        for (String value : exportJson) {
            if (value.contains(json(hex(nid)))) {
                int marker = value.indexOf("\"address\":");
                if (marker >= 0) {
                    int begin = value.indexOf('"', marker + 10) + 1;
                    int end = value.indexOf('"', begin);
                    return (int) Long.parseLong(value.substring(begin + 2, end), 16);
                }
            }
        }
        throw new IllegalStateException("Registry export address was not recorded for " + hex(nid));
    }

    private static void runHandoffNegativeFixture() throws Exception {
        File loaded = new File(registryModule.pspfilename);
        String inputSha = sha256(loaded);
        if (!inputSha.equalsIgnoreCase(EXPECTED_SHA)) throw new IllegalStateException("loaded Registry PRX hash mismatch: " + inputSha);
        if (registryModule.text_size <= 0 || !ram(registryModule.text_addr, registryModule.text_size)) throw new IllegalStateException("original Registry text range is not valid guest RAM");
        if (!RuntimeContext.initialise()) throw new IllegalStateException("pinned Jpcsp RuntimeContext is disabled; HLE import bridge cannot execute");
        resolveImports();
        int openEntry = export(OPEN_NID, "sceRegOpenRegistry");
        int closeEntry = export(CLOSE_NID, "sceRegCloseRegistry");
        SceKernelThreadInfo priorThread = Modules.ThreadManForUserModule.getCurrentThread();
        if (priorThread == null) throw new IllegalStateException("Jpcsp ThreadMan has no scheduled PSP caller thread after Loader initialization");
        int priorThreadId = priorThread.uid;
        int rootPriority = priorThread.currentPriority;
        int threadEntry = registryModule.module_start_func;
        if (!registryText(threadEntry)) throw new IllegalStateException("original Registry module_start is outside the module text range");

        // Use public ThreadMan calls. The new child is a real PSP user thread,
        // receives a normal user-partition stack and is scheduled by Jpcsp.
        int childId = Modules.ThreadManForUserModule.sceKernelCreateThread(
            "registry-reference", threadEntry, 0x10, 0x8000,
            SceKernelThreadInfo.PSP_THREAD_ATTR_USER, 0);
        if (childId <= 0) throw new IllegalStateException("sceKernelCreateThread failed: " + hex(childId));
        int startResult = Modules.ThreadManForUserModule.sceKernelStartThread(childId, 0, TPointer.NULL);
        if (startResult != 0) throw new IllegalStateException("sceKernelStartThread failed: " + hex(startResult));
        SceKernelThreadInfo child = Modules.ThreadManForUserModule.getCurrentThread();
        if (child == null || child.uid != childId) throw new IllegalStateException("ThreadMan did not schedule the created Registry PSP thread");
        if ((child.cpuContext._gp != registryModule.gp_value) || !userRam(child.getStackAddr(), child.stackSize)) {
            throw new IllegalStateException("scheduled thread GP/stack do not match Loader module metadata and user partition");
        }
        Processor processor = Emulator.getProcessor();
        CpuState cpu = processor.cpu;
        final CpuState fixtureCallerCpu = cpu;
        final int fixtureCallerThread = childId;
        int initialSp = cpu._sp;
        threadJson = "{\"created_by\":\"ThreadManForUser.sceKernelCreateThread\",\"started_by\":\"ThreadManForUser.sceKernelStartThread\""
            + ",\"prior_thread_uid\":" + json(hex(priorThreadId)) + ",\"prior_priority\":" + rootPriority
            + ",\"uid\":" + json(hex(childId)) + ",\"current_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID()))
            + ",\"priority\":" + child.currentPriority + ",\"attr\":" + json(hex(child.attr))
            + ",\"entry\":" + json(hex(threadEntry)) + ",\"gp\":" + json(hex(child.cpuContext._gp))
            + ",\"cpu_sp\":" + json(hex(initialSp)) + ",\"thread_context_sp\":" + json(hex(child.cpuContext._sp))
            + ",\"stack_start\":" + json(hex(child.getStackAddr())) + ",\"stack_size\":" + json(hex(child.stackSize)) + "}";

        if (initialSp < child.getStackAddr() + 0x400 || !userRam(initialSp - 0x400, 0x400)) {
            throw new IllegalStateException("scheduled Registry caller stack frame below SP is outside PSP user RAM");
        }
        int param = (initialSp - 0x300) & ~0xF;
        // The reached VSH request places its writable handle word at RegParam + 0x124.
        int output = param + 0x124;
        int stackStart = child.getStackAddr();
        long stackEnd = (long) stackStart + child.stackSize;
        if (!userRam(param, PARAM_SIZE) || !userRam(output, 4) || (param & 3) != 0 || param < stackStart || (long) output + 4 > stackEnd) {
            throw new IllegalStateException("RegParam/output do not fit in the scheduled HLE thread's user stack");
        }
        byte[] savedBuffers = readBytes(param, output + 4 - param);
        byte[] request = new byte[PARAM_SIZE];
        request[0] = 1;
        request[264] = 1;
        request[268] = 1;
        writeBytes(param, request);
        writeWord(output, HANDLE_OUTPUT_SENTINEL);

        int moduleStartResult = Integer.MIN_VALUE;
        int openResult = Integer.MIN_VALUE;
        int handle = 0;
        int closeResult = Integer.MIN_VALUE;
        int cleanupResult = Integer.MIN_VALUE;
        String operationFailure = null;
        String cleanupSkippedReason = null;
        String bufferRestoreSkippedReason = null;
        try {
            try {
                moduleStartResult = callExport("original.module_start", threadEntry);
                moduleStartStateJson = registryInitState("after_module_start");
                if (moduleStartResult == 0) {
                    openResult = callExport("original.sceRegOpenRegistry.empty_root_mode2", openEntry, param, 2, output);
                    handle = Memory.getInstance().read32(output);
                    if (openResult == 0 && handle != HANDLE_OUTPUT_SENTINEL) closeResult = callExport("original.sceRegCloseRegistry", closeEntry, handle);
                }
            } catch (Throwable failure) {
                operationFailure = failure.toString();
            }
            if (registryMutexUid > 0) {
                int cleanupThread = Modules.ThreadManForUserModule.getCurrentThreadID();
                if (processor.cpu != fixtureCallerCpu || cleanupThread != fixtureCallerThread) {
                    cleanupSkippedReason = "cleanup skipped because fixture caller UID " + hex(fixtureCallerThread)
                        + " is not current (current UID " + hex(cleanupThread) + ", CPU object changed "
                        + (processor.cpu != fixtureCallerCpu) + ")";
                    callJson.add("{\"case\":\"cleanup_skipped\",\"mutex_uid\":" + json(hex(registryMutexUid))
                        + ",\"caller_thread_uid\":" + json(hex(fixtureCallerThread))
                        + ",\"current_thread_uid\":" + json(hex(cleanupThread))
                        + ",\"caller_cpu_identity\":" + System.identityHashCode(fixtureCallerCpu)
                        + ",\"current_cpu_identity\":" + System.identityHashCode(processor.cpu)
                        + ",\"reason\":" + json(cleanupSkippedReason) + "}");
                } else {
                    ImportCall deleteMutex = null;
                    for (ImportCall call : imports.values()) if (call.nid == 0xF8170FBE) deleteMutex = call;
                    if (deleteMutex == null) throw new IllegalStateException("pinned Registry DeleteMutex import missing");
                    try {
                        cleanupResult = callExport("fixture.cleanup_registry_mutex_via_registered_import",
                            deleteMutex.address, registryMutexUid);
                    } catch (Throwable cleanupFailure) {
                        if (operationFailure == null) operationFailure = "cleanup: " + cleanupFailure.toString();
                        else operationFailure += "; cleanup: " + cleanupFailure.toString();
                    }
                }
            }
        } finally {
            int currentThread = Modules.ThreadManForUserModule.getCurrentThreadID();
            if (processor.cpu == fixtureCallerCpu && currentThread == fixtureCallerThread) {
                writeBytes(param, savedBuffers);
                if (!sameBytes(param, savedBuffers)) throw new IllegalStateException("Registry fixture failed to restore its PSP stack buffers");
            } else {
                bufferRestoreSkippedReason = "stack buffer restore skipped because fixture caller UID "
                    + hex(fixtureCallerThread) + " is not current (current UID " + hex(currentThread)
                    + ", CPU object changed " + (processor.cpu != fixtureCallerCpu) + ")";
                callJson.add("{\"case\":\"fixture_buffers_restore_skipped\",\"caller_thread_uid\":"
                    + json(hex(fixtureCallerThread)) + ",\"current_thread_uid\":" + json(hex(currentThread))
                    + ",\"caller_cpu_identity\":" + System.identityHashCode(fixtureCallerCpu)
                    + ",\"current_cpu_identity\":" + System.identityHashCode(processor.cpu)
                    + ",\"reason\":" + json(bufferRestoreSkippedReason) + "}");
            }
        }
        boolean completedCall = moduleStartResult == 0 && openResult != Integer.MIN_VALUE;
        boolean clean = cleanupResult == 0 && (openResult != 0 || (handle != HANDLE_OUTPUT_SENTINEL && closeResult == 0));
        status = completedCall && clean && operationFailure == null ? "complete" : "error";
        if (operationFailure != null) error = operationFailure;
        callJson.add("{\"case\":\"registry_operation_summary\",\"module_start_result\":" + json(hex(moduleStartResult))
            + ",\"open_result\":" + (openResult == Integer.MIN_VALUE ? "null" : json(hex(openResult)))
            + ",\"handle\":" + (openResult == Integer.MIN_VALUE ? "null" : json(hex(handle)))
            + ",\"close_result\":" + (closeResult == Integer.MIN_VALUE ? "null" : json(hex(closeResult)))
            + ",\"registry_mutex_uid\":" + json(hex(registryMutexUid))
            + ",\"registered_import_cleanup_result\":" + (cleanupResult == Integer.MIN_VALUE ? "null" : json(hex(cleanupResult)))
            + ",\"cleanup_skipped_reason\":" + json(cleanupSkippedReason)
            + ",\"buffers_restored\":" + (bufferRestoreSkippedReason == null)
            + ",\"buffer_restore_skipped_reason\":" + json(bufferRestoreSkippedReason)
            + ",\"operation_failure\":" + json(operationFailure) + "}");
    }

    private static String join(List<String> values) {
        StringBuilder out = new StringBuilder();
        for (String value : values) { if (out.length() != 0) out.append(','); out.append(value); }
        return out.toString();
    }

    private static void writeReport() {
        if (reportWritten || OUTPUT == null) return;
        reportWritten = true;
        try {
            File target = new File(OUTPUT);
            target.getParentFile().mkdirs();
            PrintWriter writer = new PrintWriter(target, "UTF-8");
            String execution = "scheduled".equals(MODE)
                ? "original-registry-prx-on-pinned-jpcsp-runtime-thread+exact-hle-import-dependencies"
                : "original-registry-prx-interpreted-with-guarded-compiled-hle-import-bridges";
            writer.println("{\"schema\":\"psprecomp.registry.subsystem-reference.v1\",\"execution\":" + json(execution));
            writer.println(",\"qualification\":\"Registry LLE with HLE dependencies; not original ThreadMan or LLE boot qualification\"");
            writer.println(",\"status\":" + json(status) + ",\"error\":" + json(error));
            writer.println(",\"dependency_failure_trace\":" + json(dependencyFailureTrace));
            writer.println(",\"mode\":" + json(MODE) + ",\"case\":" + json(CASE)
                + ",\"caller_profile\":" + json(CALLER_PROFILE)
                + ",\"original_export_trace_character_limit\":" + ORIGINAL_EXPORT_TRACE_LIMIT
                + ",\"module\":" + moduleJson + ",\"scheduled_thread\":" + threadJson
                + ",\"runtime_thread\":" + runtimeThreadJson + ",\"helper_code_cache\":" + helperCodeCacheJson
                + ",\"helper_instruction_policy\":" + helperInstructionPolicyJson
                + ",\"module_start_state\":" + moduleStartStateJson + ",\"open_state\":" + openStateJson);
            writer.println(",\"original_exports\":[" + join(exportJson) + "],\"original_export_aliases\":[" + join(exportAliasJson)
                + "],\"imports\":[" + join(importJson) + "],\"provider_calls\":[" + join(providerJson) + "]");
            writer.println(",\"registry_calls\":[" + join(callJson) + "],\"registry_operations\":[" + join(operationJson)
                + "],\"instruction_pages\":{" + pageJson() + "}");
            writer.println(",\"scheduled_guest_instructions\":" + scheduledInstructionCount
                + ",\"clock_events\":[" + join(clockEvents) + "],\"graphics\":" + graphicsJson
                + ",\"compiler_fallbacks\":[" + join(compilerFallbackJson) + "]"
                + ",\"helper_instructions\":[" + join(new ArrayList<String>(helperInstructionEvidence.values())) + "]"
                + ",\"original_export_traces\":[" + join(originalExportTraces) + "]"
                + ",\"last_instructions\":[" + ringJson() + "]}");
            writer.close();
        } catch (Exception writeError) {
            error = "report_write: " + writeError.toString();
        }
    }

    public static void main(String[] args) {
        if (args.length != 1 || !"--serializer-smoke".equals(args[0])) {
            throw new IllegalArgumentException("Only --serializer-smoke is supported as a direct entry point");
        }
        status = "complete";
        error = "smoke \"quoted\" value";
        moduleJson = "{\"name\":" + json("serializer \"smoke\"") + "}";
        threadJson = "{\"uid\":\"0x00000001\"}";
        providerEnter(0, null);
        providerReturn(0, null, 0);
        afterSyscallResume(0, null);
        recordDeclaredSyscallOutcome(0, 0, null, 0);
        importJson.add("{\"library\":\"ThreadManForKernel\",\"nid\":\"0x12345678\"}");
        providerJson.add("{\"phase\":\"return\",\"result\":\"0x00000000\"}");
        callJson.add("{\"case\":\"smoke\",\"result\":\"0x00000000\"}");
        writeReport();
    }

    /** Called from the isolated MainGUI entry point after loading only the original Registry PRX. */
    public static void afterLoad() {
        if (OUTPUT == null) return;
        try {
            registryModule = findRegistryModule();
            if (registryModule == null) throw new IllegalStateException("Loader did not load the pinned Registry PRX as the application");
            moduleJson = "{\"name\":" + json(registryModule.modname) + ",\"path\":" + json(registryModule.pspfilename)
                + ",\"text_start\":" + json(hex(registryModule.text_addr)) + ",\"text_size\":" + json(hex(registryModule.text_size))
                + ",\"module_start\":" + json(hex(registryModule.module_start_func)) + ",\"module_stop\":" + json(hex(registryModule.module_stop_func))
                + ",\"gp\":" + json(hex(registryModule.gp_value)) + "}";
            if ("handoff-safe-negative".equals(MODE)) {
                runHandoffNegativeFixture();
                writeReport();
                System.exit("complete".equals(status) ? 0 : 2);
                return;
            }
            if (!"scheduled".equals(MODE)) throw new IllegalArgumentException("unknown Registry fixture mode: " + MODE);
            if (!("empty-root".equals(CASE) || "handle-lifetime".equals(CASE))) {
                throw new IllegalArgumentException("unknown Registry fixture case: " + CASE);
            }
            runScheduledFixtureSetup();
            return;
        } catch (Throwable failure) {
            error = failure.toString();
            status = "error";
            writeReport();
            System.exit(2);
        }
    }
}
'''
