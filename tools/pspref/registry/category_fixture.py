from __future__ import annotations
import importlib.util
from pathlib import Path

BASE_PATH = Path(__file__).resolve().with_name('subsystem_fixture.py')

def _load_base():
    spec = importlib.util.spec_from_file_location('registry_category_base_fixture', BASE_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError('cannot load pinned base Registry fixture')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

def _replace(source: str, old: str, new: str, expected: int = 1) -> str:
    count = source.count(old)
    if count != expected:
        raise ValueError(f'category fixture anchor count {count}, expected {expected}: {old[:100]!r}')
    return source.replace(old, new)

def source() -> str:
    s = _load_base().source()
    s = _replace(s,
        '    private static final int CLOSE_NID = 0xFA8A5739;\n',
        '    private static final int CLOSE_NID = 0xFA8A5739;\n'
        '    private static final int OPEN_CATEGORY_NID = 0x1D8A762E;\n'
        '    private static final int CLOSE_CATEGORY_NID = 0x0CAE832B;\n'
        '    private static final int CATEGORY_PATH_OFFSET = 0x180;\n'
        '    private static final int CATEGORY_OUTPUT_OFFSET = 0x1C0;\n'
        '    private static final List<String> activeCategoryOutputStores = new ArrayList<String>();\n')
    s = _replace(s,
        '        CpuState cpu = Emulator.getProcessor().cpu;\n'
        '        activeOriginalExportTrace.append("{\\"pc\\":").append(json(hex(pc)))\n',
        '        CpuState cpu = Emulator.getProcessor().cpu;\n'
        '        int major = opcode >>> 26;\n'
        '        if (activeOperation != null && "category-open".equals(activeOperation.marker.kind)\n'
        '                && (major == 40 || major == 41 || major == 42 || major == 43 || major == 46)) {\n'
        '            int baseRegister = (opcode >>> 21) & 31;\n'
        '            int targetRegister = (opcode >>> 16) & 31;\n'
        '            int effectiveAddress = cpu.getRegister(baseRegister) + (short) (opcode & 0xFFFF);\n'
        '            long writeStart = effectiveAddress & 0xFFFFFFFFL;\n'
        '            long writeEnd = writeStart + (major == 40 ? 1 : major == 41 ? 2 : 4);\n'
        '            long outputStart = activeOperation.output & 0xFFFFFFFFL;\n'
        '            if (writeStart < outputStart + 4 && writeEnd > outputStart) {\n'
        '                activeCategoryOutputStores.add("{\\"pc\\":\\"" + hex(pc) + "\\",\\"opcode\\":\\"" + hex(opcode)\n'
        '                    + "\\",\\"effective_address\\":\\"" + hex(effectiveAddress) + "\\",\\"stored_value\\":\\""\n'
        '                    + hex(cpu.getRegister(targetRegister)) + "\\",\\"memory_before\\":\\""\n'
        '                    + hex(Memory.getInstance().read32(activeOperation.output)) + "\\"}");\n'
        '            }\n'
        '        }\n'
        '        activeOriginalExportTrace.append("{\\"pc\\":").append(json(hex(pc)))\n')
    s = _replace(s,
        '        if (!"handle-lifetime".equals(CASE)) return;\n',
        '        if (!("handle-lifetime".equals(CASE) || "open-category".equals(CASE))) return;\n')
    s = _replace(s,
        '        } else {\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n'
        '            int observedParamOffset = outputOffsetForOpen(observationBuffer) - 0x124;\n'
        '            windowAddress = cpu._sp + observedParamOffset - 16;\n'
        '            if (!callerMemoryWindow(windowAddress, 0x148)) {\n'
        '                failScheduled("Registry Close observation window is outside the authored caller RAM at " + marker.label);\n'
        '                return false;\n'
        '            }\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '        }\n',
        '        } else if ("category-open".equals(marker.kind)) {\n'
        '            param = args[1];\n'
        '            output = args[3];\n'
        '            String categoryPath = Utilities.readStringNZ(param, 32);\n'
        '            if (args[0] != Memory.getInstance().read32(cpu._sp + helperOutputOffset)\n'
        '                    || !"/CONFIG/SYSTEM".equals(categoryPath) || args[2] != 2\n'
        '                    || param != cpu._sp + CATEGORY_PATH_OFFSET\n'
        '                    || output != cpu._sp + CATEGORY_OUTPUT_OFFSET\n'
        '                    || Memory.getInstance().read32(output) != 0\n'
        '                    || !callerMemoryWindow(param - 16, 0x148)) {\n'
        '                failScheduled("sceRegOpenCategory helper arguments/path/output do not match the observed VSH request");\n'
        '                return false;\n'
        '            }\n'
        '            windowAddress = param - 16;\n'
        '            paramBefore = readBytes(param, 15);\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '            activeCategoryOutputStores.clear();\n'
        '        } else if ("category-close".equals(marker.kind)) {\n'
        '            windowAddress = cpu._sp + CATEGORY_PATH_OFFSET - 16;\n'
        '            if (args[0] != Memory.getInstance().read32(cpu._sp + CATEGORY_OUTPUT_OFFSET)\n'
        '                    || !callerMemoryWindow(windowAddress, 0x148)) {\n'
        '                failScheduled("sceRegCloseCategory handle/guard window changed before original call");\n'
        '                return false;\n'
        '            }\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '        } else {\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n'
        '            int observedParamOffset = outputOffsetForOpen(observationBuffer) - 0x124;\n'
        '            windowAddress = cpu._sp + observedParamOffset - 16;\n'
        '            if (!callerMemoryWindow(windowAddress, 0x148)) {\n'
        '                failScheduled("Registry Close observation window is outside the authored caller RAM at " + marker.label);\n'
        '                return false;\n'
        '            }\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '        }\n')
    s = _replace(s,
        '        if ("open".equals(marker.kind)) {\n'
        '            byte[] paramAfter = readBytes(active.param, PARAM_SIZE);\n',
        '        if ("open".equals(marker.kind)) {\n'
        '            byte[] paramAfter = readBytes(active.param, PARAM_SIZE);\n')
    # Insert category output window serialization before the close branch.
    s = _replace(s,
        '        } else {\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n',
        '        } else if ("category-open".equals(marker.kind)) {\n'
        '            byte[] pathAfter = readBytes(active.param, 15);\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            int outputBeforeSnapshot = bytesWord(active.windowBefore, CATEGORY_OUTPUT_OFFSET - (CATEGORY_PATH_OFFSET - 16));\n'
        '            int outputAfter = Memory.getInstance().read32(active.output);\n'
        '            String pathValue = Utilities.readStringNZ(active.param, 32);\n'
        '            inputJson = "{\\"path_address\\":" + json(hex(active.param)) + ",\\"path\\":" + json(pathValue)\n'
        '                + ",\\"before_hex\\":" + json(bytesHex(active.paramBefore)) + ",\\"after_hex\\":" + json(bytesHex(pathAfter)) + "}";\n'
        '            outputJson = "{\\"address\\":" + json(hex(active.output)) + ",\\"initial_word\\":\\"0x00000000\\""\n'
        '                + ",\\"before_word\\":" + json(hex(outputBeforeSnapshot)) + ",\\"after_word\\":" + json(hex(outputAfter))\n'
        '                + ",\\"changed\\":" + (outputAfter != outputBeforeSnapshot)\n'
        '                + ",\\"guest_store_witnesses\\":[" + join(activeCategoryOutputStores) + "]}";\n'
        '            guardsJson = categoryGuardJson(active.windowAddress, active.windowBefore, windowAfter);\n'
        '        } else if ("category-close".equals(marker.kind)) {\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            guardsJson = categoryGuardJson(active.windowAddress, active.windowBefore, windowAfter);\n'
        '        } else {\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n')
    s = _replace(s,
        '        String record = "{\\"case\\":" + json(marker.label)\n'
        '            + ",\\"export\\":" + json("open".equals(marker.kind) ? "sceRegOpenRegistry" : "sceRegCloseRegistry")\n'
        '            + ",\\"library\\":" + json(exportLibraryByNid.get(Integer.valueOf("open".equals(marker.kind) ? OPEN_NID : CLOSE_NID))) + ",\\"nid\\":"\n'
        '            + json(hex("open".equals(marker.kind) ? OPEN_NID : CLOSE_NID))\n',
        '        String record = "{\\"case\\":" + json(marker.label)\n'
        '            + ",\\"export\\":" + json(operationExportName(marker))\n'
        '            + ",\\"library\\":" + json(exportLibraryByNid.get(Integer.valueOf(operationExportNid(marker)))) + ",\\"nid\\":"\n'
        '            + json(hex(operationExportNid(marker)))\n')
    s = _replace(s,
        '        if ("open".equals(marker.kind)) openStateJson = registryInitState("after_" + marker.label);\n',
        '        if ("open".equals(marker.kind) || "category-open".equals(marker.kind)) openStateJson = registryInitState("after_" + marker.label);\n')
    s = _replace(s,
        '    private static boolean finalizeOperationPlan(int sp) {\n',
        '    private static String operationExportName(OperationMarker marker) {\n'
        '        if ("category-open".equals(marker.kind)) return "sceRegOpenCategory";\n'
        '        if ("category-close".equals(marker.kind)) return "sceRegCloseCategory";\n'
        '        return "open".equals(marker.kind) ? "sceRegOpenRegistry" : "sceRegCloseRegistry";\n'
        '    }\n'
        '    private static int operationExportNid(OperationMarker marker) {\n'
        '        if ("category-open".equals(marker.kind)) return OPEN_CATEGORY_NID;\n'
        '        if ("category-close".equals(marker.kind)) return CLOSE_CATEGORY_NID;\n'
        '        return "open".equals(marker.kind) ? OPEN_NID : CLOSE_NID;\n'
        '    }\n'
        '    private static int bytesWord(byte[] bytes, int offset) {\n'
        '        return (bytes[offset] & 0xFF) | ((bytes[offset + 1] & 0xFF) << 8)\n'
        '            | ((bytes[offset + 2] & 0xFF) << 16) | ((bytes[offset + 3] & 0xFF) << 24);\n'
        '    }\n'
        '    private static String categoryGuardJson(int address, byte[] before, byte[] after) {\n'
        '        int outputOffset = CATEGORY_OUTPUT_OFFSET - (CATEGORY_PATH_OFFSET - 16);\n'
        '        return "{\\"window_address\\":" + json(hex(address)) + ",\\"window_length\\":328"\n'
        '            + ",\\"before_hex\\":" + json(bytesHex(before)) + ",\\"after_hex\\":" + json(bytesHex(after))\n'
        '            + ",\\"path_offset\\":16,\\"output_offset\\":" + outputOffset\n'
        '            + ",\\"leading_path_guard_before_hex\\":" + json(bytesHex(before, 0, 16))\n'
        '            + ",\\"leading_path_guard_after_hex\\":" + json(bytesHex(after, 0, 16))\n'
        '            + ",\\"between_path_and_output_before_hex\\":" + json(bytesHex(before, 0x20, outputOffset - 0x20))\n'
        '            + ",\\"between_path_and_output_after_hex\\":" + json(bytesHex(after, 0x20, outputOffset - 0x20))\n'
        '            + ",\\"trailing_output_guard_before_hex\\":" + json(bytesHex(before, outputOffset + 4, 16))\n'
        '            + ",\\"trailing_output_guard_after_hex\\":" + json(bytesHex(after, outputOffset + 4, 16)) + "}";\n'
        '    }\n'
        '    private static boolean finalizeOperationPlan(int sp) {\n')
    s = _replace(s,
        '        int openEntry = export(OPEN_NID, "sceRegOpenRegistry");\n'
        '        int closeEntry = export(CLOSE_NID, "sceRegCloseRegistry");\n'
        '        int moduleStart = registryModule.module_start_func;\n',
        '        int openEntry = export(OPEN_NID, "sceRegOpenRegistry");\n'
        '        int closeEntry = export(CLOSE_NID, "sceRegCloseRegistry");\n'
        '        int categoryEntry = 0;\n'
        '        int categoryCloseEntry = 0;\n'
        '        if ("open-category".equals(CASE)) {\n'
        '            categoryEntry = export(OPEN_CATEGORY_NID, "sceRegOpenCategory");\n'
        '            categoryCloseEntry = export(CLOSE_CATEGORY_NID, "sceRegCloseCategory");\n'
        '        }\n'
        '        int moduleStart = registryModule.module_start_func;\n')
    s = _replace(s,
        '        helperAllocationSize = "handle-lifetime".equals(CASE) ? 0x1000 : 0x400;\n',
        '        helperAllocationSize = ("handle-lifetime".equals(CASE) || "open-category".equals(CASE)) ? 0x1000 : 0x400;\n')
    s = _replace(s,
        '        int[] code = "handle-lifetime".equals(CASE)\n'
        '            ? makeHandleLifetimeHelper(helperAddress, moduleStart, openEntry, closeEntry)\n'
        '            : makeHelper(helperAddress, moduleStart, openEntry, closeEntry);\n',
        '        int[] code = "open-category".equals(CASE)\n'
        '            ? makeOpenCategoryHelper(helperAddress, moduleStart, openEntry, closeEntry, categoryEntry, categoryCloseEntry)\n'
        '            : "handle-lifetime".equals(CASE)\n'
        '                ? makeHandleLifetimeHelper(helperAddress, moduleStart, openEntry, closeEntry)\n'
        '                : makeHelper(helperAddress, moduleStart, openEntry, closeEntry);\n')
    s = _replace(s,
        '        if ("handle-lifetime".equals(CASE)) {\n'
        '            CpuState cpu = RuntimeContext.cpu;\n',
        '        if ("handle-lifetime".equals(CASE) || "open-category".equals(CASE)) {\n'
        '            CpuState cpu = RuntimeContext.cpu;\n')
    s = _replace(s,
        '            callJson.add("{\\"case\\":\\"registry_operation_summary\\",\\"case_name\\":\\"handle-lifetime\\""\n',
        '            callJson.add("{\\"case\\":\\"registry_operation_summary\\",\\"case_name\\":" + json(CASE) + ""\n')
    s = _replace(s,
        '            if (!("empty-root".equals(CASE) || "handle-lifetime".equals(CASE))) {\n',
        '            if (!("empty-root".equals(CASE) || "handle-lifetime".equals(CASE) || "open-category".equals(CASE))) {\n')
    # New operation helper emits only the requested category sequence and uses the existing instruction/operation fences.
    anchor = '    private static void emitOpenOperation(List<Integer> words, int address, int open, String label,\n'
    category_methods = r'''    private static int[] makeOpenCategoryHelper(int address, int moduleStart, int open, int close,
                                                       int openCategory, int closeCategory) {
        final int frameSize = 0x400;
        final int moduleResult = 0x2F0;
        final int rootOpenResult = 0x2F4;
        final int categoryOpenResult = 0x2F8;
        final int categoryCloseResult = 0x2FC;
        final int rootCloseResult = 0x300;
        helperFrameSize = frameSize;
        helperParamOffset = 0x10;
        helperOutputOffset = helperParamOffset + 0x124;
        helperModuleStartResultOffset = moduleResult;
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
        emit(words, mipsI(9, 29, 8, 0));
        emit(words, mipsI(9, 0, 9, frameSize / 4));
        int zeroLoop = words.size();
        emit(words, mipsI(43, 8, 0, 0));
        emit(words, mipsI(9, 8, 8, 4));
        emit(words, mipsI(9, 9, 9, -1));
        int zeroBranch = emit(words, 0);
        emit(words, 0);
        patchBranch(words, zeroBranch, 5, 9, 0, zeroLoop);
        emit(words, mipsI(43, 29, 31, frameSize - 8));
        emit(words, mipsI(43, 29, 28, frameSize - 4));
        emit(words, mipsI(9, 29, 8, helperParamOffset));
        emit(words, mipsI(9, 0, 9, 1));
        emit(words, mipsI(43, 8, 9, 0));
        emit(words, mipsI(43, 8, 9, 0x108));
        emit(words, mipsI(43, 8, 9, 0x10C));

        emit(words, mipsI(9, 29, 8, CATEGORY_PATH_OFFSET));
        int[] pathWords = new int[] { 0x4E4F432F, 0x2F474946, 0x54535953, 0x00004D45 };
        for (int word : pathWords) {
            emit(words, mipsI(15, 0, 9, word >>> 16));
            emit(words, mipsI(13, 9, 9, word));
            emit(words, mipsI(43, 8, 9, 0));
            emit(words, mipsI(9, 8, 8, 4));
        }
        emit(words, mipsI(15, 0, 9, 0xDEAD));
        emit(words, mipsI(13, 9, 9, 0xBEEF));
        for (int resultOffset : new int[] { moduleResult, rootOpenResult, categoryOpenResult, categoryCloseResult, rootCloseResult }) {
            emit(words, mipsI(43, 29, 9, resultOffset));
        }

        emitAddress(words, 25, moduleStart);
        helperModuleStartCallPc = address + words.size() * 4;
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        helperModuleStartResumePc = address + words.size() * 4;
        emit(words, mipsI(43, 29, 2, moduleResult));
        int skipOnInitError = emit(words, 0);
        emit(words, 0);

        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.category_root_mode2",
            helperParamOffset, 2, rootOpenResult, false);
        int skipCategoryOnRootError = emit(words, 0);
        emit(words, 0);
        emitCategoryOpenOperation(words, address, openCategory,
            "original.sceRegOpenCategory.CONFIG_SYSTEM.mode2", categoryOpenResult);
        int skipCategoryCloseOnError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 4, CATEGORY_OUTPUT_OFFSET));
        emitCategoryCloseCall(words, address, closeCategory,
            "original.sceRegCloseCategory.CONFIG_SYSTEM", null, categoryCloseResult);
        emit(words, mipsI(35, 29, 4, helperOutputOffset));
        emitCloseCall(words, address, close, "original.sceRegCloseRegistry.category_root", null);
        operationPlansAdd("original.sceRegCloseRegistry.category_root", "category_root_open", rootOpenResult);

        int terminalIndex = words.size();
        patchBranch(words, skipOnInitError, 5, 2, 0, terminalIndex);
        patchBranch(words, skipCategoryOnRootError, 5, 2, 0, terminalIndex);
        int afterCategoryClose = words.size();
        patchBranch(words, skipCategoryCloseOnError, 5, 2, 0, afterCategoryClose);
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

    private static void emitCategoryOpenOperation(List<Integer> words, int address, int openCategory,
                                                   String label, int resultOffset) {
        emit(words, mipsI(35, 29, 4, helperOutputOffset));
        emit(words, mipsI(9, 29, 5, CATEGORY_PATH_OFFSET));
        emit(words, mipsI(9, 0, 6, 2));
        emit(words, mipsI(9, 29, 7, CATEGORY_OUTPUT_OFFSET));
        emitAddress(words, 25, openCategory);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "category-open", CATEGORY_PATH_OFFSET,
            CATEGORY_OUTPUT_OFFSET, 2, "category_root_open");
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, "category_root_open", 0x2F4);
    }

    private static void emitCategoryCloseCall(List<Integer> words, int address, int closeCategory,
                                               String label, String conditionOpenLabel, int resultOffset) {
        emitAddress(words, 25, closeCategory);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "category-close", -1, -1, -1, conditionOpenLabel);
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, "original.sceRegOpenCategory.CONFIG_SYSTEM.mode2", 0x2F8);
    }

'''
    s = _replace(s, anchor, category_methods + anchor)
    return s
