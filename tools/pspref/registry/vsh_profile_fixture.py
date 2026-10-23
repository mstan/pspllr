#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate a bounded live-export sceReg open/close observer."""
from pathlib import Path


def source() -> str:
    path = Path(__file__).resolve().parents[1] / 'sysmem' / 'SysMemContractReference.java'
    text = path.read_text(encoding='utf-8')
    text = text.replace('SysMemContractReference', 'VshProfileContractReference')
    text = text.replace('private static final int LIMIT = 1000000;',
                        'private static final int LIMIT = 1000000;\n'
                        '    private static final int GET_USER_LEVEL = 0xF6427665;\n'
                        '    private static final int SYNTHETIC_KERNEL_EXPORT_K1 = 0x00100000;\n'
                        '    private static final int ASSERTION_PC = 0x88021574;\n'
                        '    private static String activeCallName;\n'
                        '    private static int activeCallNid;\n'
                        '    private static String assertionWitness;\n'
                        '    private static final boolean INSPECT_ONLY = "1".equals(System.getenv("PSPREF_REGISTRY_INSPECT"));\n'
                        '    private static boolean armed;\n'
                        '    private static String armedAt;\n'
                        '    private static String liveHandoff;\n'
                        '    private static String liveContext;\n'
                        '    private static int liveOutputBefore;\n'
                        '    private static String firstOpenCapture;\n'
                        '    private static String firstOpenMismatchReason;\n'
                        '    private static boolean firstOpenReportWritten;\n'
                        '    private static String fixtureOutcome;\n'
                        '    private static boolean operationComplete;\n'
                        '    private static boolean lastCloseFailed;\n'
                        '    private static boolean requestInjected;\n'
                        '    private static int ignoredOpenCalls;\n'
                        '    private static String lastIgnoredOpenCall;\n'
                        '    private static int liveLoadCoreBase;\n'
                        '    private static final Map<Integer, Integer> exportGps = new LinkedHashMap<Integer, Integer>();\n'
                        '    private static final Map<Integer, String> exportOwners = new LinkedHashMap<Integer, String>();\n'
                        '    private static final Map<Integer, int[]> exportWords = new LinkedHashMap<Integer, int[]>();')
    text = text.replace('int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST };',
                        'int[] wanted = { 0x92E41280, 0xFA8A5739, GET_USER_LEVEL };')
    text = text.replace('if (!ram(library, 36))', 'if (!ram(library, 80))')
    text = text.replace('if (nid != target) continue;',
                        'if (nid != target) continue;\n'
                        '                            if (!isOriginalLibrary(memory, memory.internalRead32(library + 68), target)) continue;')
    text = text.replace('throw new IllegalStateException("SysMem exports missing");',
                        'throw new IllegalStateException("required original exports missing");\n'
                        '        liveLoadCoreBase = base;\n'
                        '        resolveOwners();')
    marker = '    private static int call(String name, int nid, int... arguments) {'
    owner_helper = '''    private static String moduleName(Memory memory, int address) {
        StringBuilder name = new StringBuilder();
        for (int index = 0; index < 27; ++index) {
            int value = memory.read8(address + index) & 0xFF;
            if (value == 0) break;
            if (value < 0x20 || value > 0x7E) return "<invalid>";
            name.append((char) value);
        }
        return name.toString();
    }

    private static void resolveOwners() {
        Memory memory = Memory.getInstance();
        if (!ram(liveLoadCoreBase, 528)) throw new IllegalStateException("LoadCore module list unavailable");
        int module = memory.internalRead32(liveLoadCoreBase + 524);
        for (int depth = 0; module != 0 && depth < 256; ++depth) {
            if (!ram(module, 128)) throw new IllegalStateException("invalid registered module record");
            int text = memory.internalRead32(module + 108) & 0x1FFFFFFF;
            int size = memory.internalRead32(module + 112);
            int next = memory.internalRead32(module);
            if (size > 0 && size <= 0x02000000) {
                for (Map.Entry<Integer, Integer> entry : exports.entrySet()) {
                    long end = (long) text + size;
                    int physicalEntry = entry.getValue() & 0x1FFFFFFF;
                    if (text <= physicalEntry && (long) physicalEntry < end) {
                        int gp = memory.internalRead32(module + 104);
                        Integer prior = exportGps.put(entry.getKey(), gp);
                        if (prior != null) throw new IllegalStateException("ambiguous sceReg export owner");
                        exportOwners.put(entry.getKey(), moduleName(memory, module + 8));
                        int[] words = new int[32];
                        if (!ram(entry.getValue(), words.length * 4)) throw new IllegalStateException("export prologue outside guest RAM");
                        for (int index = 0; index < words.length; ++index) {
                            words[index] = memory.internalRead32(entry.getValue() + index * 4);
                        }
                        exportWords.put(entry.getKey(), words);
                    }
                }
            }
            module = next;
        }
        if (exportGps.size() != exports.size()) throw new IllegalStateException("sceReg export owner not found in LoadCore");
    }

'''
    if text.count(marker) != 1:
        raise ValueError('Registry call anchor changed')
    text = text.replace(marker, owner_helper + marker)
    marker = '    private static void resolve() throws Exception {'
    helper = '''    private static boolean isOriginalLibrary(Memory memory, int address, int nid) {
        String expected = nid == GET_USER_LEVEL ? "ThreadManForKernel" : "sceReg";
        if (!ram(address, expected.length() + 1)) return false;
        for (int index = 0; index < expected.length(); ++index) {
            if (memory.read8(address + index) != expected.charAt(index)) return false;
        }
        return memory.read8(address + expected.length()) == 0;
    }

'''
    if text.count(marker) != 1:
        raise ValueError('Registry export resolver anchor changed')
    text = text.replace(marker, helper + marker)
    begin = text.index('    private static void run() throws Exception {')
    end = text.index('    public static void boundary(', begin)
    body = '''    private static void run() throws Exception {
        Processor processor = Emulator.getProcessor();
        CpuState cpu = processor.cpu;
        boundarySp = cpu._sp;
        boundaryK1 = cpu._k1;
        resolve();
    }

'''
    text = text[:begin] + body + text[end:]
    text = text.replace('psprecomp.sysmem.reference.v1', 'psprecomp.registry.reference.v1')
    text = text.replace('live-open-close-replay', 'synthetic-vsh-open-close')
    text = text.replace('live_handoff', 'fixture_handoff')
    text = text.replace('live_context', 'fixture_context')
    text = text.replace('registry_exports', 'resolved_exports')
    marker = '    public static void boundary(int address, String name) {'
    export_json = '''    private static String exportJson() {
        StringBuilder json = new StringBuilder();
        for (Map.Entry<Integer, Integer> entry : exports.entrySet()) {
            if (json.length() != 0) json.append(',');
            int nid = entry.getKey();
            int[] words = exportWords.get(nid);
            Integer gp = exportGps.get(nid);
            String owner = exportOwners.get(nid);
            json.append("{\\\"nid\\\":\\\"").append(hex(nid))
                .append("\\\",\\\"entry\\\":\\\"").append(hex(entry.getValue()))
                .append("\\\",\\\"owner\\\":");
            if (owner == null) json.append("null");
            else json.append("\\\"").append(jsonString(owner)).append("\\\"");
            json.append(",\\\"gp\\\":");
            if (gp == null) json.append("null");
            else json.append("\\\"").append(hex(gp)).append("\\\"");
            json.append(",\\\"entry_words\\\":[");
            for (int index = 0; words != null && index < words.length; ++index) {
                if (index != 0) json.append(',');
                json.append("\\\"").append(hex(words[index])).append("\\\"");
            }
            json.append("]}");
        }
        return json.toString();
    }

'''
    if text.count(marker) != 1:
        raise ValueError('Registry boundary anchor changed')
    text = text.replace(marker, export_json + marker)
    text = text.replace('CpuState saved = new CpuState(cpu);',
                        'Integer moduleGp = exportGps.get(nid);\n'
                        '        if (moduleGp == null || moduleGp.intValue() == 0) throw new IllegalStateException("original export GP unavailable");\n'
                        '        cpu._gp = moduleGp.intValue();\n'
                        '        CpuState saved = new CpuState(cpu);')
    text = text.replace('        cpu.pc = exports.get(nid);',
                        '        activeCallName = name;\n'
                        '        activeCallNid = nid;\n'
                        '        cpu.pc = exports.get(nid);')
    text = text.replace('            executing = false;\n            cpu.copy(saved);',
                        '            executing = false;\n            cpu.copy(saved);\n'
                        '            activeCallName = null;\n'
                        '            activeCallNid = 0;')
    instruction_marker = '    private static void resolve() throws Exception {'
    original_instruction_start = text.index('    /** Called at actual interpreter fetches, including branch delay slots. */')
    original_instruction_end = text.index(instruction_marker, original_instruction_start)
    text = text[:original_instruction_start] + text[original_instruction_end:]
    text = text.replace(instruction_marker, helper + instruction_marker)
    instruction_witness = r'''    private static String wordsWindow(int address, int beforeWords, int afterWords) {
        int start = address - beforeWords * 4;
        int count = beforeWords + afterWords + 1;
        if ((start & 3) != 0 || !ram(start, count * 4)) return "null";
        Memory memory = Memory.getInstance();
        StringBuilder json = new StringBuilder("{\"start\":\"").append(hex(start)).append("\",\"words\":[");
        for (int index = 0; index < count; ++index) {
            if (index != 0) json.append(',');
            json.append('"').append(hex(memory.internalRead32(start + index * 4))).append('"');
        }
        return json.append("]}").toString();
    }

    private static String captureAssertionWitness(Processor processor, int pc, int opcode) {
        CpuState cpu = processor.cpu;
        Memory memory = Memory.getInstance();
        StringBuilder json = new StringBuilder("{\"pc\":\"").append(hex(pc))
            .append("\",\"opcode\":\"").append(hex(opcode))
            .append("\",\"active_call\":\"").append(jsonString(activeCallName == null ? "" : activeCallName))
            .append("\",\"active_nid\":\"").append(hex(activeCallNid))
            .append("\",\"instructions_in_call\":").append(instructions + 1)
            .append(",\"pc_state\":\"").append(hex(cpu.pc)).append("\",\"npc_state\":\"").append(hex(cpu.npc))
            .append("\",\"sp\":\"").append(hex(cpu._sp)).append("\",\"gp\":\"").append(hex(cpu._gp))
            .append("\",\"k1\":\"").append(hex(cpu._k1)).append("\",\"t9\":\"").append(hex(cpu._t9))
            .append("\",\"ra\":\"").append(hex(cpu._ra)).append("\",\"gpr\":{");
        for (int register = 0; register < 32; ++register) {
            if (register != 0) json.append(',');
            json.append("\"r").append(register).append("\":\"")
                .append(hex(cpu.getRegister(register))).append('"');
        }
        int stackStart = cpu._sp - 64;
        json.append("},\"stack_128\":");
        if (ram(stackStart, 128)) {
            json.append("{\"start\":\"").append(hex(stackStart)).append("\",\"words\":[");
            for (int index = 0; index < 32; ++index) {
                if (index != 0) json.append(',');
                json.append('"').append(hex(memory.internalRead32(stackStart + index * 4))).append('"');
            }
            json.append("]}");
        } else {
            json.append("{\"start\":\"").append(hex(stackStart)).append("\",\"valid\":false}");
        }
        json.append(",\"ring_last_128\":[");
        int count = Math.min(ringCount, pcs.length);
        for (int index = 0; index < count; ++index) {
            if (index != 0) json.append(',');
            int slot = (ringCount - count + index) & 127;
            json.append("[\"").append(hex(pcs[slot])).append("\",\"").append(hex(words[slot])).append("\"]");
        }
        json.append("],\"open_export_window\":")
            .append(wordsWindow(exports.get(0x92E41280), 16, 32))
            .append(",\"assertion_window\":").append(wordsWindow(ASSERTION_PC, 16, 8))
            .append(",\"assertion_return_window\":").append(wordsWindow(cpu._ra, 8, 8))
            .append('}');
        return json.toString();
    }

    /** Stop before the first assertion-loop instruction executes. */
    public static void instruction(Processor processor, int pc, int opcode) {
        if (OUTPUT == null) return;
        int slot = ringCount++ & 127;
        pcs[slot] = pc;
        words[slot] = opcode;
        if (!executing) return;
        if (pc == ASSERTION_PC && assertionWitness == null) {
            assertionWitness = captureAssertionWitness(processor, pc, opcode);
            throw new IllegalStateException("stopped at first registry kernel assertion fetch " + hex(pc));
        }
        if (++instructions > LIMIT) throw new IllegalStateException("instruction budget exceeded");
        int physical = pc & 0x1FFFFFFF;
        if (physical < 0x08000000 || physical >= 0x08400000) {
            throw new IllegalStateException("execution left guest kernel RAM at " + hex(pc));
        }
        // No host syscall or emulator opcode may substitute a tested routine.
        if ((opcode & 0xFC00003F) == 0x0000000C || (opcode >>> 26) == 63) {
            throw new IllegalStateException("host/syscall boundary at " + hex(pc));
        }
        int page = physical & ~0xFFF;
        Integer count = pages.get(page);
        pages.put(page, count == null ? 1 : count + 1);
    }

'''
    if text.count(instruction_marker) != 1:
        raise ValueError('Registry instruction hook anchor changed')
    text = text.replace(instruction_marker, instruction_witness + instruction_marker)
    text = text.replace('boolean preserved = cpu._sp == saved._sp',
                        'boolean preserved = cpu._k1 == saved._k1 && cpu._sp == saved._sp')
    marker = '    public static void boundary(int address, String name) {'
    hooks = r'''    private static String openRequestMismatchReason() {
        CpuState cpu = Emulator.getProcessor().cpu;
        int param = cpu.getRegister(4);
        int mode = cpu.getRegister(5);
        int output = cpu.getRegister(6);
        if (mode != 2) return "mode_is_not_read_only_2";
        if (!ram(param, 0x110) || (param & 3) != 0) return "parameter_is_not_aligned_guest_ram";
        if (!ram(output, 4) || (output & 3) != 0) return "output_is_not_aligned_guest_ram";
        Memory memory = Memory.getInstance();
        if (memory.internalRead32(param) != 1) return "registry_type_is_not_directory_1";
        if (memory.internalRead32(param + 260) != 0) return "registry_name_length_is_not_empty";
        if (memory.internalRead32(param + 264) != 1) return "unknown1_is_not_1";
        if (memory.internalRead32(param + 268) != 1) return "unknown2_is_not_1";
        return null;
    }

    private static String captureOpenCall(String mismatchReason) {
        CpuState cpu = Emulator.getProcessor().cpu;
        int param = cpu.getRegister(4);
        int output = cpu.getRegister(6);
        boolean paramValid = ram(param, 0x110) && (param & 3) == 0;
        boolean outputValid = ram(output, 4) && (output & 3) == 0;
        StringBuilder wordsJson = new StringBuilder();
        if (paramValid) {
            Memory memory = Memory.getInstance();
            for (int offset = 0; offset < 0x110; offset += 4) {
                if (offset != 0) wordsJson.append(',');
                wordsJson.append('"').append(hex(memory.internalRead32(param + offset))).append('"');
            }
        }
        StringBuilder json = new StringBuilder();
        json.append("{\"mismatch_reason\":");
        if (mismatchReason == null) json.append("null");
        else json.append('"').append(jsonString(mismatchReason)).append('"');
        json.append(",\"entry\":\"").append(hex(exports.get(0x92E41280)))
            .append("\",\"owner\":\"").append(jsonString(exportOwners.get(0x92E41280)))
            .append("\",\"gp_for_export\":\"").append(hex(exportGps.get(0x92E41280)))
            .append("\",\"a0\":\"").append(hex(param))
            .append("\",\"a1\":\"").append(hex(cpu.getRegister(5)))
            .append("\",\"a2\":\"").append(hex(output))
            .append("\",\"a3\":\"").append(hex(cpu.getRegister(7)))
            .append("\",\"sp\":\"").append(hex(cpu._sp))
            .append("\",\"gp\":\"").append(hex(cpu._gp))
            .append("\",\"k1\":\"").append(hex(cpu._k1))
            .append("\",\"t9\":\"").append(hex(cpu._t9))
            .append("\",\"ra\":\"").append(hex(cpu._ra))
            .append("\",\"param_words\":[").append(wordsJson).append("],\"output_before\":");
        if (outputValid) json.append('"').append(hex(Memory.getInstance().internalRead32(output))).append('"');
        else json.append("null");
        return json.append('}').toString();
    }

    private static String observeOpenCall() {
        String reason = openRequestMismatchReason();
        CpuState cpu = Emulator.getProcessor().cpu;
        if (reason == null && !safeOpenBuffers(cpu.getRegister(4), cpu.getRegister(6))) {
            reason = "parameter_and_output_buffers_overlap_or_are_not_writable_guest_ram";
        }
        String capture = captureOpenCall(reason);
        if (firstOpenCapture == null) {
            firstOpenCapture = capture;
            firstOpenMismatchReason = reason;
        }
        return capture;
    }

    private static boolean userRam(int address, int length) {
        long physical = address & 0x1FFFFFFFL;
        return physical >= 0x08800000L && physical + length <= 0x0A000000L;
    }

    private static boolean safeOpenBuffers(int paramAddress, int outputAddress) {
        if (!userRam(paramAddress, 0x110) || (paramAddress & 3) != 0
                || !userRam(outputAddress, 4) || (outputAddress & 3) != 0) return false;
        long paramStart = paramAddress & 0x1FFFFFFFL;
        long outputStart = outputAddress & 0x1FFFFFFFL;
        return paramStart + 0x110 <= outputStart || outputStart + 4 <= paramStart;
    }

    private static String performOpenClose(String label, int paramAddress, int mode, int outputAddress) {
        Memory memory = Memory.getInstance();
        lastCloseFailed = false;
        int opened = call(label + ".open", 0x92E41280, paramAddress, mode, outputAddress);
        int handle = memory.read32(outputAddress);
        if (opened != 0) return "open_result=" + hex(opened) + ";handle=" + hex(handle) + ";close=skipped";
        if (handle <= 0) return "open_result=0x00000000;handle=" + hex(handle) + ";close=skipped";
        int closed = call(label + ".close", 0xFA8A5739, handle);
        if (closed != 0) {
            lastCloseFailed = true;
            return "open_result=0x00000000;handle=" + hex(handle) + ";close_result=" + hex(closed);
        }
        return "open_result=0x00000000;handle=" + hex(handle) + ";close_result=0x00000000";
    }

    private static void injectObservedNativeRootRequest(Memory memory, int paramAddress, int outputAddress) {
        for (int index = 0; index < 0x110; ++index) memory.write8(paramAddress + index, (byte) 0);
        memory.write32(paramAddress, 1);
        memory.write32(paramAddress + 264, 1);
        memory.write32(paramAddress + 268, 1);
        memory.write32(outputAddress, 0);
        for (int index = 0; index < 0x110; ++index) {
            int expected = index == 0 || index == 264 || index == 268 ? 1 : 0;
            if ((memory.read8(paramAddress + index) & 0xFF) != expected) {
                throw new IllegalStateException("fixture request injection did not persist in writable caller parameter memory");
            }
        }
        if (memory.read32(outputAddress) != 0) {
            throw new IllegalStateException("fixture request injection could not clear the caller output word");
        }
    }

    private static void runSyntheticVshOpenClose() throws Exception {
        Processor processor = Emulator.getProcessor();
        CpuState cpu = processor.cpu;
        Memory memory = Memory.getInstance();
        CpuState savedState = new CpuState(cpu);
        final int callerFrame = 0x1000;
        final int calleeHeadroom = 0x1000;
        int syntheticSp = (boundarySp - callerFrame) & ~0xF;
        int saveStart = syntheticSp - calleeHeadroom;
        int saveLength = boundarySp - saveStart;
        if ((boundarySp & 0xF) != 0 || !userRam(saveStart, saveLength)) {
            throw new IllegalStateException("VSH module-start stack cannot hold a bounded user-partition caller frame");
        }
        int paramAddress = syntheticSp + 0x100;
        int outputAddress = syntheticSp + 0x240;
        if (outputAddress + 4 > boundarySp || !safeOpenBuffers(paramAddress, outputAddress)) {
            throw new IllegalStateException("synthetic VSH RegParam/output do not fit in the original user stack frame");
        }
        byte[] savedStack = new byte[saveLength];
        for (int index = 0; index < savedStack.length; ++index) {
            savedStack[index] = (byte) memory.read8(saveStart + index);
        }
        try {
            int callerLevel = call("vsh.caller_user_level", GET_USER_LEVEL);
            if (callerLevel != 4) {
                throw new IllegalStateException("synthetic VSH caller requires original sceKernelGetUserLevel=4, got " + hex(callerLevel));
            }

            int openGp = exportGps.get(0x92E41280);
            liveContext = "{\"kind\":\"synthetic_vsh_module_start_call\",\"caller_user_level\":"
                + callerLevel + ",\"boundary_sp\":\"" + hex(boundarySp)
                + "\",\"boundary_k1\":\"" + hex(boundaryK1)
                + "\",\"synthetic_sp\":\"" + hex(syntheticSp)
                + "\",\"kernel_export_entry_k1\":\"" + hex(SYNTHETIC_KERNEL_EXPORT_K1)
                + "\",\"kernel_export_entry_k1_basis\":\"prior_original_sceReg_entry_observation"
                + "\",\"open_gp\":\"" + hex(openGp)
                + "\",\"open_owner\":\"" + jsonString(exportOwners.get(0x92E41280))
                + "\",\"param\":\"" + hex(paramAddress)
                + "\",\"output\":\"" + hex(outputAddress)
                + "\",\"request\":{\"type\":1,\"name_length\":0,\"unknown1\":1,\"unknown2\":1,\"mode\":2}}";
            liveHandoff = "RuntimeContext.jumpCall.vsh_module_start.synthetic_user_caller";
            requestInjected = true;
            cpu._sp = syntheticSp;
            cpu._k1 = SYNTHETIC_KERNEL_EXPORT_K1;
            injectObservedNativeRootRequest(memory, paramAddress, outputAddress);
            checkMemory(paramAddress, 1, false);
            checkMemory(paramAddress + 260, 0, false);
            checkMemory(paramAddress + 264, 1, false);
            checkMemory(paramAddress + 268, 1, false);
            liveOutputBefore = memory.read32(outputAddress);
            fixtureOutcome = "caller_user_level=" + hex(callerLevel) + ";empty_root_open_started";
            fixtureOutcome += ";" + performOpenClose(
                "vsh.registry.synthetic_empty_root_read_only", paramAddress, 2, outputAddress);
            operationComplete = true;
        } finally {
            cpu.copy(savedState);
            for (int index = 0; index < savedStack.length; ++index) {
                memory.write8(saveStart + index, savedStack[index]);
            }
            for (int index = 0; index < savedStack.length; ++index) {
                if ((byte) memory.read8(saveStart + index) != savedStack[index]) {
                    throw new IllegalStateException("fixture did not restore the synthetic caller stack buffers");
                }
            }
        }
    }

    private static void runLiveOpenClose(String candidateCapture, String mismatch) throws Exception {
        Processor processor = Emulator.getProcessor();
        CpuState cpu = processor.cpu;
        Memory memory = Memory.getInstance();
        final int paramSize = 0x110;
        int paramAddress = cpu.getRegister(4);
        int mode = cpu.getRegister(5);
        int outputAddress = cpu.getRegister(6);
        if (!safeOpenBuffers(paramAddress, outputAddress)) {
            throw new IllegalStateException("live registry entry lacks separate writable guest-RAM parameter/output buffers");
        }
        byte[] savedParam = new byte[paramSize];
        for (int index = 0; index < paramSize; ++index) savedParam[index] = (byte) memory.read8(paramAddress + index);
        liveOutputBefore = memory.read32(outputAddress);
        liveContext = candidateCapture;
        CpuState savedState = new CpuState(cpu);
        try {
            checkMemory(outputAddress, liveOutputBefore, false);

            if (mismatch != null && mode == 2) {
                fixtureOutcome = "actual_read_only_request:" +
                    performOpenClose("vsh.registry.actual_read_only", paramAddress, mode, outputAddress);
                if (lastCloseFailed) {
                    operationComplete = true;
                    return;
                }
            } else if (mismatch != null) {
                fixtureOutcome = "actual_request_skipped_mode=" + hex(mode);
            }

            if (mismatch != null) {
                // Reuse the first live export-entry ABI context, but exercise
                // the exact empty-root request observed in the native caller.
                memory.write32(outputAddress, liveOutputBefore);
                injectObservedNativeRootRequest(memory, paramAddress, outputAddress);
                requestInjected = true;
                checkMemory(paramAddress, 1, false);
                checkMemory(paramAddress + 260, 0, false);
                checkMemory(paramAddress + 264, 1, false);
                checkMemory(paramAddress + 268, 1, false);
                checkMemory(outputAddress, 0, false);
                fixtureOutcome += ";injected_native_empty_root_request:" +
                    performOpenClose("vsh.registry.injected_empty_root_read_only", paramAddress, 2, outputAddress);
            } else {
                checkMemory(paramAddress, 1, false);
                checkMemory(paramAddress + 260, 0, false);
                checkMemory(paramAddress + 264, 1, false);
                checkMemory(paramAddress + 268, 1, false);
                fixtureOutcome = "natural_empty_root_request:" +
                    performOpenClose("vsh.registry.natural_empty_root_read_only", paramAddress, 2, outputAddress);
            }
            operationComplete = true;
        } finally {
            cpu.copy(savedState);
            for (int index = 0; index < savedParam.length; ++index) memory.write8(paramAddress + index, savedParam[index]);
            memory.write32(outputAddress, liveOutputBefore);
            for (int index = 0; index < savedParam.length; ++index) {
                if ((byte) memory.read8(paramAddress + index) != savedParam[index]) {
                    throw new IllegalStateException("fixture did not restore the caller parameter buffer");
                }
            }
            if (memory.read32(outputAddress) != liveOutputBefore) {
                throw new IllegalStateException("fixture did not restore the caller output word");
            }
        }
    }

    private static void writeReport(boolean terminate) {
        try {
            File target = new File(OUTPUT);
            target.getParentFile().mkdirs();
            PrintWriter writer = new PrintWriter(target, "UTF-8");
            writer.print("{\"schema\":\"psprecomp.registry.reference.v1\",\"execution\":\"original-firmware-interpreter\",\"probe_mode\":\"");
            writer.print(INSPECT_ONLY ? "export-inspection" : "synthetic-vsh-open-close");
            writer.print("\",\"boundary\":\"" + jsonString(boundary == null ? "" : boundary)
                + "\",\"armed_at\":\"" + jsonString(armedAt == null ? "" : armedAt)
                + "\",\"fixture_handoff\":\"" + jsonString(liveHandoff == null ? "" : liveHandoff)
                + "\",\"ignored_open_calls\":" + ignoredOpenCalls
                + ",\"last_ignored_open_call\":" + (lastIgnoredOpenCall == null ? "null" : lastIgnoredOpenCall)
                + ",\"first_open_capture\":" + (firstOpenCapture == null ? "null" : firstOpenCapture)
                + ",\"first_open_mismatch_reason\":");
            if (firstOpenMismatchReason == null) writer.print("null");
            else writer.print("\"" + jsonString(firstOpenMismatchReason) + "\"");
            writer.print(",\"arm_sp\":\"" + hex(boundarySp) + "\",\"arm_k1\":\"" + hex(boundaryK1)
                + "\",\"status\":\"" + (failure != null ? "error" : (INSPECT_ONLY || operationComplete ? "complete" : "observing"))
                + "\",\"error\":\"" + (failure == null ? "" : jsonString(failure))
                + "\",\"request_injected\":" + requestInjected
                + ",\"fixture_outcome\":\"" + (fixtureOutcome == null ? "" : jsonString(fixtureOutcome)) + "\""
                + ",\"fixture_context\":" + (liveContext == null ? "null" : liveContext)
                + ",\"assertion_witness\":" + (assertionWitness == null ? "null" : assertionWitness)
                + ",\"resolved_exports\":[" + exportJson() + "],\"calls\":[");
            for (int index = 0; index < calls.size(); ++index) {
                if (index != 0) writer.print(',');
                writer.print(calls.get(index));
            }
            writer.print("],\"memory_checks\":[");
            for (int index = 0; index < memoryChecks.size(); ++index) {
                if (index != 0) writer.print(',');
                writer.print(memoryChecks.get(index));
            }
            writer.print("],\"last_instructions\":[");
            int count = Math.min(ringCount, pcs.length);
            for (int index = 0; index < count; ++index) {
                if (index != 0) writer.print(',');
                int slot = (ringCount - count + index) & 127;
                writer.print("[\"" + hex(pcs[slot]) + "\",\"" + hex(words[slot]) + "\"]");
            }
            writer.println("]}");
            writer.close();
        } catch (Exception error) {
            if (terminate) System.exit(3);
            failure = error.toString();
            return;
        }
        if (terminate) System.exit(failure == null ? 0 : 2);
    }

    private static void writeReportAndExit() {
        writeReport(true);
    }

    public static void boundary(int address, String name) {
        if (OUTPUT == null) return;
        if (!armed && "vsh_module.module_start".equals(name)) {
            boundary = name + "@" + hex(address);
            armedAt = boundary;
            try {
                run();
                armed = true;
                if (INSPECT_ONLY) writeReportAndExit();
                entered = true;
                runSyntheticVshOpenClose();
            } catch (Throwable error) {
                failure = error.toString();
            }
            writeReportAndExit();
            return;
        }
        if (!armed || entered || !exports.containsKey(0x92E41280)
                || address != exports.get(0x92E41280).intValue()) return;
        String candidateCapture = observeOpenCall();
        String mismatch = openRequestMismatchReason();
        CpuState cpu = Emulator.getProcessor().cpu;
        if (!safeOpenBuffers(cpu.getRegister(4), cpu.getRegister(6))) {
            ++ignoredOpenCalls;
            lastIgnoredOpenCall = candidateCapture;
            if (!firstOpenReportWritten) {
                firstOpenReportWritten = true;
                writeReport(false);
            }
            return;
        }
        entered = true;
        boundary = name + "@" + hex(address);
        liveHandoff = mismatch == null ? "RuntimeContext.jumpCall" : "RuntimeContext.jumpCall.fixture-injection";
        try {
            runLiveOpenClose(candidateCapture, mismatch);
        } catch (Throwable error) {
            failure = error.toString();
        }
        writeReportAndExit();
    }

    private static void handoffFromFetch(int address) {
        if (OUTPUT == null || !armed || entered || !exports.containsKey(0x92E41280)
                || address != exports.get(0x92E41280).intValue()) return;
        String candidateCapture = observeOpenCall();
        String mismatch = openRequestMismatchReason();
        CpuState cpu = Emulator.getProcessor().cpu;
        if (!safeOpenBuffers(cpu.getRegister(4), cpu.getRegister(6))) {
            ++ignoredOpenCalls;
            lastIgnoredOpenCall = candidateCapture;
            if (!firstOpenReportWritten) {
                firstOpenReportWritten = true;
                writeReport(false);
            }
            return;
        }
        entered = true;
        boundary = "sceRegOpenRegistry.fetch@" + hex(address);
        liveHandoff = mismatch == null ? "Processor.step.fetch" : "Processor.step.fetch.fixture-injection";
        try {
            runLiveOpenClose(candidateCapture, mismatch);
        } catch (Throwable error) {
            failure = error.toString();
        }
        writeReportAndExit();
    }

'''
    if text.count(marker) != 1:
        raise ValueError('Registry boundary anchor changed')
    text = text[:text.index(marker)] + hooks + '}\n'
    return text
