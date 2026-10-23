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
import jpcsp.NIDMapper;
import jpcsp.Processor;
import jpcsp.Allegrex.CpuState;
import jpcsp.Allegrex.compiler.RuntimeContext;
import jpcsp.HLE.HLEModuleFunction;
import jpcsp.HLE.HLEModuleManager;
import jpcsp.HLE.Modules;
import jpcsp.HLE.TPointer;
import jpcsp.HLE.kernel.Managers;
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
    private static final int RETURN = 0x0BADF00C;
    private static final int OPEN_NID = 0x92E41280;
    private static final int CLOSE_NID = 0xFA8A5739;
    private static final int PARAM_SIZE = 0x110;
    private static final int INSTRUCTION_LIMIT = 1000000;
    private static final int[] ringPc = new int[128];
    private static final int[] ringWord = new int[128];
    private static final Map<Integer, ImportCall> imports = new LinkedHashMap<Integer, ImportCall>();
    private static final List<String> importJson = new ArrayList<String>();
    private static final List<String> callJson = new ArrayList<String>();
    private static final List<String> providerJson = new ArrayList<String>();
    private static final List<String> exportJson = new ArrayList<String>();
    private static final Map<Integer, Integer> instructionPages = new LinkedHashMap<Integer, Integer>();
    private static int ringCount;
    private static int instructions;
    private static boolean executingRegistry;
    private static boolean bridging;
    private static int activeProviderNid;
    private static ImportCall activeImport;
    private static boolean providerEntered;
    private static boolean providerReturned;
    private static int activeProviderResult;
    private static int registryMutexUid;
    private static boolean reportWritten;
    private static String error;
    private static String dependencyFailureTrace;
    private static String status = "error";
    private static String threadJson = "null";
    private static String moduleJson = "null";
    private static SceModule registryModule;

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

    private static final class SchedulerHandoffException extends RuntimeException {
        SchedulerHandoffException(String message) { super(message); }
    }

    private RegistrySubsystemReference() { }

    private static String hex(int value) { return String.format("0x%08x", value); }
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
            ImportCall call = new ImportCall(address, nid, library, function, encodedSyscall, target);
            if (imports.put(address, call) != null) throw new IllegalStateException("duplicate imported stub address");
            importJson.add("{\"library\":" + json(library) + ",\"nid\":" + json(hex(nid))
                + ",\"stub\":" + json(hex(address)) + ",\"stub_words\":[" + json(hex(first)) + "," + json(hex(second))
                + "],\"provider_module\":" + json(function.getModuleName()) + ",\"method\":" + json(function.getFunctionName())
                + ",\"syscall\":" + json(hex(encodedSyscall)) + ",\"registered_target\":" + (target == 0 ? "null" : json(hex(target))) + "}");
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
        exportJson.add("{\"name\":" + json(name) + ",\"library\":" + json(exportLibrary)
            + ",\"version\":" + json(hex(exportVersion)) + ",\"nid\":" + json(hex(nid))
            + ",\"address\":" + json(hex(address)) + ",\"owner\":" + json(registryModule.modname) + "}");
        return address;
    }

    private static void providerEvent(String phase, int nid, int result) {
        if (activeImport == null || !bridging) return;
        if (activeProviderNid != nid || activeImport.nid != nid) {
            throw new IllegalStateException("undeclared nested HLE provider during Registry import bridge: " + hex(nid));
        }
        CpuState cpu = Emulator.getProcessor().cpu;
        if (phase.equals("enter")) {
            if (providerEntered) throw new IllegalStateException("duplicate provider enter for " + activeImport.function.getFunctionName());
            providerEntered = true;
            providerJson.add("{\"phase\":\"enter\",\"library\":" + json(activeImport.library)
                + ",\"method\":" + json(activeImport.function.getFunctionName()) + ",\"nid\":" + json(hex(nid))
                + ",\"stub\":" + json(hex(activeImport.address)) + ",\"syscall\":" + json(hex(activeImport.syscall))
                + ",\"a0\":" + json(hex(cpu.getRegister(4))) + ",\"a1\":" + json(hex(cpu.getRegister(5)))
                + ",\"a2\":" + json(hex(cpu.getRegister(6))) + ",\"a3\":" + json(hex(cpu.getRegister(7)))
                + ",\"sp\":" + json(hex(cpu._sp)) + ",\"gp\":" + json(hex(cpu._gp))
                + ",\"k1\":" + json(hex(cpu._k1)) + ",\"provider_pc\":" + json(hex(cpu.pc))
                + ",\"provider_npc\":" + json(hex(cpu.npc)) + ",\"provider_ra\":" + json(hex(cpu._ra))
                + ",\"thread\":" + currentThreadStateJson() + "}");
        } else {
            if (!providerEntered || providerReturned) throw new IllegalStateException("provider return without one matching enter");
            providerReturned = true;
            activeProviderResult = result;
            if (nid == 0xB7D098C6 && result > 0) registryMutexUid = result;
            providerJson.add("{\"phase\":\"return\",\"library\":" + json(activeImport.library)
                + ",\"method\":" + json(activeImport.function.getFunctionName()) + ",\"nid\":" + json(hex(nid))
                + ",\"stub\":" + json(hex(activeImport.address)) + ",\"result\":" + json(hex(result))
                + ",\"provider_pc\":" + json(hex(cpu.pc)) + ",\"provider_npc\":" + json(hex(cpu.npc))
                + ",\"provider_ra\":" + json(hex(cpu._ra)) + ",\"thread\":" + currentThreadStateJson() + "}");
        }
    }

    /** Called from the pinned Jpcsp CompilerContext immediately around the actual HLE provider method. */
    public static void providerEnter(int nid) { providerEvent("enter", nid, 0); }
    public static void providerReturn(int nid, int result) { providerEvent("return", nid, result); }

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

    private static void runFixture() throws Exception {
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
        int output = param + 0x120;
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
        writeWord(output, 0);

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
                if (moduleStartResult == 0) {
                    openResult = callExport("original.sceRegOpenRegistry.empty_root_read_only", openEntry, param, 2, output);
                    handle = Memory.getInstance().read32(output);
                    if (openResult == 0 && handle > 0) closeResult = callExport("original.sceRegCloseRegistry", closeEntry, handle);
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
        boolean clean = cleanupResult == 0 && (openResult != 0 || (handle > 0 && closeResult == 0));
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
            writer.println("{\"schema\":\"psprecomp.registry.subsystem-reference.v1\",\"execution\":\"original-registry-prx+explicit-jpcsp-hle-dependency-bridge\"");
            writer.println(",\"qualification\":\"Registry LLE with HLE dependencies; not original ThreadMan or LLE boot qualification\"");
            writer.println(",\"status\":" + json(status) + ",\"error\":" + json(error));
            writer.println(",\"dependency_failure_trace\":" + json(dependencyFailureTrace));
            writer.println(",\"module\":" + moduleJson + ",\"scheduled_thread\":" + threadJson);
            writer.println(",\"original_exports\":[" + join(exportJson) + "],\"imports\":[" + join(importJson) + "],\"provider_calls\":[" + join(providerJson) + "]");
            writer.println(",\"registry_calls\":[" + join(callJson) + "],\"instruction_pages\":{" + pageJson() + "}");
            writer.println(",\"last_instructions\":[" + ringJson() + "]}");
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
            runFixture();
        } catch (Throwable failure) {
            error = failure.toString();
            status = "error";
        } finally {
            writeReport();
            System.exit("complete".equals(status) ? 0 : 2);
        }
    }
}
'''
