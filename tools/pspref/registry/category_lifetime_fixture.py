from __future__ import annotations

import importlib.util
from pathlib import Path

CATEGORY_PATH = Path(__file__).resolve().with_name('category_fixture.py')


def _load_category():
    spec = importlib.util.spec_from_file_location('registry_category_fixture_base', CATEGORY_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError('cannot load the private four-call category fixture')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _replace(source: str, old: str, new: str, expected: int = 1) -> str:
    count = source.count(old)
    if count != expected:
        raise ValueError(f'lifetime fixture anchor count {count}, expected {expected}: {old[:120]!r}')
    return source.replace(old, new)


def source() -> str:
    s = _load_category().source()

    s = _replace(s,
        '    private static final int CATEGORY_OUTPUT_OFFSET = 0x1C0;\n'
        '    private static final List<String> activeCategoryOutputStores = new ArrayList<String>();\n',
        '    private static final int CATEGORY_OUTPUT_OFFSET = 0x1C0;\n'
        '    private static final int CATEGORY_SENTINEL_A = 0xA11CE001;\n'
        '    private static final int CATEGORY_SENTINEL_B = 0xA11CE002;\n'
        '    private static final int CATEGORY_SENTINEL_C = 0xA11CE003;\n'
        '    private static final int CATEGORY_SENTINEL_MISSING = 0xA11CE004;\n'
        '    private static final int CATEGORY_SENTINEL_INVALID = 0xA11CE005;\n'
        '    private static final List<String> activeCategoryOutputStores = new ArrayList<String>();\n')

    s = _replace(s,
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
        '            windowBefore = readBytes(windowAddress, 0x148);\n',
        '        } else if ("category-open".equals(marker.kind)) {\n'
        '            param = args[1];\n'
        '            output = args[3];\n'
        '            String categoryPath = Utilities.readStringNZ(param, 256);\n'
        '            int expectedOutput = expectedCategorySentinel(marker.label);\n'
        '            if (args[0] != Memory.getInstance().read32(cpu._sp + helperOutputOffset)\n'
        '                    || !expectedCategoryPath(marker.label).equals(categoryPath)\n'
        '                    || args[2] != expectedCategoryMode(marker.label)\n'
        '                    || param != cpu._sp + marker.paramOffset\n'
        '                    || output != cpu._sp + marker.outputOffset\n'
        '                    || Memory.getInstance().read32(output) != expectedOutput\n'
        '                    || !callerMemoryWindow(param - 16, 0x148)) {\n'
        '                failScheduled("sceRegOpenCategory arguments/path/mode/output differ from this authored lifetime operation: " + marker.label);\n'
        '                return false;\n'
        '            }\n'
        '            windowAddress = param - 16;\n'
        '            paramBefore = readBytes(param, categoryPath.length() + 1);\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '            activeCategoryOutputStores.clear();\n'
        '        } else if ("category-close".equals(marker.kind)) {\n'
        '            boolean forged = marker.label.endsWith(".forged_close");\n'
        '            if ("category-lifetime".equals(CASE) && marker.paramOffset >= 0 && marker.outputOffset >= 0) {\n'
        '                windowAddress = cpu._sp + marker.paramOffset - 16;\n'
        '                int bufferedHandle = Memory.getInstance().read32(cpu._sp + marker.outputOffset);\n'
        '                if ((!forged && args[0] != bufferedHandle)\n'
        '                        || (forged && args[0] != 0x7FFFFFFF)\n'
        '                        || !callerMemoryWindow(windowAddress, 0x148)) {\n'
        '                    failScheduled("sceRegCloseCategory handle/window differs from its authored lifetime operation: " + marker.label);\n'
        '                    return false;\n'
        '                }\n'
        '            } else {\n'
        '                windowAddress = cpu._sp + CATEGORY_PATH_OFFSET - 16;\n'
        '                if (args[0] != Memory.getInstance().read32(cpu._sp + CATEGORY_OUTPUT_OFFSET)\n'
        '                        || !callerMemoryWindow(windowAddress, 0x148)) {\n'
        '                    failScheduled("sceRegCloseCategory handle/guard window changed before original call");\n'
        '                    return false;\n'
        '                }\n'
        '            }\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n')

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
        '        } else {\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n'
        '            int observedParamOffset;\n'
        '            if ("category-lifetime".equals(CASE) && "category_root_open".equals(observationBuffer)) {\n'
        '                observedParamOffset = helperParamOffset;\n'
        '            } else if ("category-lifetime".equals(CASE) && observationBuffer.startsWith("category_")) {\n'
        '                observedParamOffset = categoryParamOffsetForOpen(observationBuffer);\n'
        '            } else {\n'
        '                observedParamOffset = outputOffsetForOpen(observationBuffer) - 0x124;\n'
        '            }\n'
        '            windowAddress = cpu._sp + observedParamOffset - 16;\n'
        '            if (!callerMemoryWindow(windowAddress, 0x148)) {\n'
        '                failScheduled("Registry Close observation window is outside the authored caller RAM at " + marker.label);\n'
        '                return false;\n'
        '            }\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '        }\n')

    s = _replace(s,
        '            byte[] pathAfter = readBytes(active.param, 15);\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            int outputBeforeSnapshot = bytesWord(active.windowBefore, CATEGORY_OUTPUT_OFFSET - (CATEGORY_PATH_OFFSET - 16));\n'
        '            int outputAfter = Memory.getInstance().read32(active.output);\n'
        '            String pathValue = Utilities.readStringNZ(active.param, 32);\n',
        '            byte[] pathAfter = readBytes(active.param, active.paramBefore.length);\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            int outputBeforeSnapshot = bytesWord(active.windowBefore, active.marker.outputOffset - active.marker.paramOffset + 16);\n'
        '            int outputAfter = Memory.getInstance().read32(active.output);\n'
        '            String pathValue = Utilities.readStringNZ(active.param, 256);\n')

    s = _replace(s,
        '            outputJson = "{\\"address\\":" + json(hex(active.output)) + ",\\"initial_word\\":\\"0x00000000\\""\n'
        '                + ",\\"before_word\\":" + json(hex(outputBeforeSnapshot)) + ",\\"after_word\\":" + json(hex(outputAfter))\n'
        '                + ",\\"changed\\":" + (outputAfter != outputBeforeSnapshot)\n'
        '                + ",\\"guest_store_witnesses\\":[" + join(activeCategoryOutputStores) + "]}";\n',
        '            outputJson = "{\\"address\\":" + json(hex(active.output)) + ",\\"initial_word\\":" + json(hex(outputBeforeSnapshot))\n'
        '                + ",\\"before_word\\":" + json(hex(outputBeforeSnapshot)) + ",\\"after_word\\":" + json(hex(outputAfter))\n'
        '                + ",\\"changed\\":" + (outputAfter != outputBeforeSnapshot)\n'
        '                + ",\\"guest_store_candidates\\":[" + join(activeCategoryOutputStores) + "]"\n'
        '                + ("category-lifetime".equals(CASE) ? ",\\"handle_symbol\\":" + json(categoryHandleSymbol(marker.label)) : "") + "}";\n')

    s = _replace(s,
        '        String record = "{\\"case\\":" + json(marker.label)\n'
        '            + ",\\"export\\":" + json(operationExportName(marker))\n'
        '            + ",\\"library\\":" + json(exportLibraryByNid.get(Integer.valueOf(operationExportNid(marker)))) + ",\\"nid\\":"\n'
        '            + json(hex(operationExportNid(marker)))\n'
        '            + ",\\"args\\":[" + joinArgs(active.args) + "]"\n'
        '            + ",\\"result\\":" + json(hex(result)) + ",\\"result_kind\\":" + json(result == 0 ? "success" : "error")\n'
        '            + ",\\"complete\\":true,\\"input\\":" + inputJson + ",\\"output\\":" + outputJson\n'
        '            + ",\\"guards\\":" + guardsJson + ",\\"witness\\":" + witness + "}";\n',
        '        String record = "{\\"case\\":" + json(marker.label)\n'
        '            + ",\\"export\\":" + json(operationExportName(marker))\n'
        '            + ",\\"library\\":" + json(exportLibraryByNid.get(Integer.valueOf(operationExportNid(marker)))) + ",\\"nid\\":"\n'
        '            + json(hex(operationExportNid(marker)))\n'
        '            + ",\\"args\\":[" + joinArgs(active.args) + "]"\n'
        '            + ("category-lifetime".equals(CASE) && "category-close".equals(marker.kind)\n'
        '                ? ",\\"handle_symbol\\":" + json(marker.conditionOpenLabel == null ? "forged_literal_0x7fffffff" : categoryHandleSymbol(marker.conditionOpenLabel)) : "")\n'
        '            + ",\\"result\\":" + json(hex(result)) + ",\\"result_kind\\":" + json(result == 0 ? "success" : "error")\n'
        '            + ",\\"complete\\":true,\\"input\\":" + inputJson + ",\\"output\\":" + outputJson\n'
        '            + ",\\"guards\\":" + guardsJson + ",\\"witness\\":" + witness + "}";\n')

    s = _replace(s,
        '    private static boolean finalizeOperationPlan(int sp) {\n',
        '    private static String expectedCategoryPath(String label) {\n'
        '        return label.endsWith(".missing.mode2") ? "/CONFIG/PSPRECOMP_MISSING" : "/CONFIG/SYSTEM";\n'
        '    }\n'
        '    private static int expectedCategoryMode(String label) {\n'
        '        return label.endsWith(".invalid_mode") ? 0x7FFFFFFF : 2;\n'
        '    }\n'
        '    private static int expectedCategorySentinel(String label) {\n'
        '        if (label.endsWith(".live_a.mode2")) return CATEGORY_SENTINEL_A;\n'
        '        if (label.endsWith(".live_b.mode2")) return CATEGORY_SENTINEL_B;\n'
        '        if (label.endsWith(".reopen_c.mode2")) return CATEGORY_SENTINEL_C;\n'
        '        if (label.endsWith(".missing.mode2")) return CATEGORY_SENTINEL_MISSING;\n'
        '        if (label.endsWith(".invalid_mode")) return CATEGORY_SENTINEL_INVALID;\n'
        '        return 0;\n'
        '    }\n'
        '    private static String categoryHandleSymbol(String label) {\n'
        '        if (label.contains("live_a") || "category_open_a".equals(label)) return "category_a";\n'
        '        if (label.contains("live_b") || "category_open_b".equals(label)) return "category_b";\n'
        '        if (label.contains("reopen_c") || "category_open_c".equals(label)) return "category_c";\n'
        '        if (label.contains("missing")) return "category_missing";\n'
        '        if (label.contains("invalid_mode")) return "category_invalid_mode";\n'
        '        if ("category_root_open".equals(label)) return "registry_root";\n'
        '        return label;\n'
        '    }\n'
        '    private static int categoryParamOffsetForOpen(String label) {\n'
        '        if ("category_open_a".equals(label)) return 0x180;\n'
        '        if ("category_open_b".equals(label)) return 0x380;\n'
        '        if ("category_open_c".equals(label)) return 0x580;\n'
        '        if ("category_open_missing".equals(label)) return 0x780;\n'
        '        if ("category_open_invalid".equals(label)) return 0x980;\n'
        '        throw new IllegalArgumentException("no caller buffer for category open " + label);\n'
        '    }\n'
        '    private static int categoryOutputOffsetForOpen(String label) { return categoryParamOffsetForOpen(label) + 0x40; }\n'
        '    private static int categorySentinelForOpen(String label) {\n'
        '        if ("category_open_a".equals(label)) return CATEGORY_SENTINEL_A;\n'
        '        if ("category_open_b".equals(label)) return CATEGORY_SENTINEL_B;\n'
        '        if ("category_open_c".equals(label)) return CATEGORY_SENTINEL_C;\n'
        '        if ("category_open_missing".equals(label)) return CATEGORY_SENTINEL_MISSING;\n'
        '        if ("category_open_invalid".equals(label)) return CATEGORY_SENTINEL_INVALID;\n'
        '        return 0;\n'
        '    }\n'
        '    private static boolean outputHandleReturned(int sp, String openLabel) {\n'
        '        int offset;\n'
        '        int sentinel;\n'
        '        if ("category_root_open".equals(openLabel)) { offset = helperOutputOffset; sentinel = HANDLE_OUTPUT_SENTINEL; }\n'
        '        else { offset = categoryOutputOffsetForOpen(openLabel); sentinel = categorySentinelForOpen(openLabel); }\n'
        '        return Memory.getInstance().read32(sp + offset) != sentinel;\n'
        '    }\n'
        '    private static String categoryHandleRelationsJson(int sp) {\n'
        '        String[] labels = new String[] { "category_open_a", "category_open_b", "category_open_c" };\n'
        '        String[] symbols = new String[] { "category_a", "category_b", "category_c" };\n'
        '        int[] results = new int[] { 0x2F8, 0x2FC, 0x304 };\n'
        '        StringBuilder pairs = new StringBuilder("[");\n'
        '        for (int left = 0; left < labels.length; ++left) {\n'
        '            for (int right = left + 1; right < labels.length; ++right) {\n'
        '                if (pairs.length() > 1) pairs.append(",");\n'
        '                int leftResult = Memory.getInstance().read32(sp + results[left]);\n'
        '                int rightResult = Memory.getInstance().read32(sp + results[right]);\n'
        '                int leftHandle = Memory.getInstance().read32(sp + categoryOutputOffsetForOpen(labels[left]));\n'
        '                int rightHandle = Memory.getInstance().read32(sp + categoryOutputOffsetForOpen(labels[right]));\n'
        '                boolean leftWritten = leftHandle != categorySentinelForOpen(labels[left]);\n'
        '                boolean rightWritten = rightHandle != categorySentinelForOpen(labels[right]);\n'
        '                boolean comparable = leftResult == 0 && rightResult == 0 && leftWritten && rightWritten;\n'
        '                pairs.append("{\\"left\\":").append(json(symbols[left]))\n'
        '                    .append(",\\"right\\":").append(json(symbols[right]))\n'
        '                    .append(",\\"left_result\\":").append(json(hex(leftResult)))\n'
        '                    .append(",\\"right_result\\":").append(json(hex(rightResult)))\n'
        '                    .append(",\\"left_output_written\\":").append(leftWritten)\n'
        '                    .append(",\\"right_output_written\\":").append(rightWritten)\n'
        '                    .append(",\\"left_raw_handle\\":").append(json(hex(leftHandle)))\n'
        '                    .append(",\\"right_raw_handle\\":").append(json(hex(rightHandle)))\n'
        '                    .append(",\\"comparable_success_handles\\":").append(comparable)\n'
        '                    .append(",\\"equal_raw\\":").append(comparable ? Boolean.toString(leftHandle == rightHandle) : "null")\n'
        '                    .append("}");\n'
        '            }\n'
        '        }\n'
        '        pairs.append("]");\n'
        '        return "{\\"case\\":\\"category_handle_alias_relations\\",\\"handle_type\\":\\"unsigned int REGHANDLE per pinned PSP SDK header; raw values retained\\""\n'
        '            + ",\\"relations\\":" + pairs + "}";\n'
        '    }\n'
        '    private static boolean finalizeOperationPlan(int sp) {\n')

    s = _replace(s,
        '            if (plan.conditionOpenLabel != null && plan.resultOffset >= 0) {\n'
        '                int conditionResult = Memory.getInstance().read32(sp + plan.resultOffset);\n'
        '                if (conditionResult != 0) {\n'
        '                    operationJson.add("{\\"case\\":" + json(plan.label) + ",\\"executed\\":false,\\"complete\\":true"\n'
        '                        + ",\\"skipped_because\\":" + json(plan.conditionOpenLabel + " returned " + hex(conditionResult))\n'
        '                        + ",\\"result\\":null}");\n'
        '                    ++operationSkippedCount;\n'
        '                    continue;\n'
        '                }\n'
        '            }\n',
        '            if (plan.conditionOpenLabel != null && plan.resultOffset >= 0) {\n'
        '                int conditionResult = Memory.getInstance().read32(sp + plan.resultOffset);\n'
        '                String skipReason = conditionResult != 0 ? plan.conditionOpenLabel + " returned " + hex(conditionResult) : null;\n'
        '                if (skipReason == null && "category_root_open".equals(plan.conditionOpenLabel)\n'
        '                        && !outputHandleReturned(sp, plan.conditionOpenLabel)) {\n'
        '                    skipReason = "category root Open did not change its sentinel output; no category handle was passed";\n'
        '                }\n'
        '                if (skipReason == null && plan.label.contains("sceRegCloseCategory")\n'
        '                        && !outputHandleReturned(sp, plan.conditionOpenLabel)) {\n'
        '                    skipReason = plan.conditionOpenLabel + " returned success without changing its output word; no handle was passed to Close";\n'
        '                }\n'
        '                if (skipReason != null) {\n'
        '                    operationJson.add("{\\"case\\":" + json(plan.label) + ",\\"executed\\":false,\\"complete\\":true"\n'
        '                        + ",\\"skipped_because\\":" + json(skipReason) + ",\\"result\\":null}");\n'
        '                    ++operationSkippedCount;\n'
        '                    continue;\n'
        '                }\n'
        '            }\n')

    s = _replace(s,
        '            callJson.add("{\\"case\\":\\"registry_operation_summary\\",\\"case_name\\":" + json(CASE) + ""\n'
        '                + ",\\"module_start_result\\":" + json(hex(moduleResult))\n',
        '            if ("category-lifetime".equals(CASE)) callJson.add(categoryHandleRelationsJson(sp));\n'
        '            callJson.add("{\\"case\\":\\"registry_operation_summary\\",\\"case_name\\":" + json(CASE) + ""\n'
        '                + ",\\"module_start_result\\":" + json(hex(moduleResult))\n')

    s = _replace(s,
        '        if (!("handle-lifetime".equals(CASE) || "open-category".equals(CASE))) return;\n',
        '        if (!("handle-lifetime".equals(CASE) || "open-category".equals(CASE) || "category-lifetime".equals(CASE))) return;\n')

    s = _replace(s,
        '        helperAllocationSize = ("handle-lifetime".equals(CASE) || "open-category".equals(CASE)) ? 0x1000 : 0x400;\n',
        '        helperAllocationSize = "category-lifetime".equals(CASE) ? 0x2000\n'
        '            : ("handle-lifetime".equals(CASE) || "open-category".equals(CASE)) ? 0x1000 : 0x400;\n')

    s = _replace(s,
        '        int[] code = "open-category".equals(CASE)\n'
        '            ? makeOpenCategoryHelper(helperAddress, moduleStart, openEntry, closeEntry, categoryEntry, categoryCloseEntry)\n'
        '            : "handle-lifetime".equals(CASE)\n',
        '        int[] code = "category-lifetime".equals(CASE)\n'
        '            ? makeCategoryLifetimeHelper(helperAddress, moduleStart, openEntry, closeEntry, categoryEntry, categoryCloseEntry)\n'
        '            : "open-category".equals(CASE)\n'
        '                ? makeOpenCategoryHelper(helperAddress, moduleStart, openEntry, closeEntry, categoryEntry, categoryCloseEntry)\n'
        '                : "handle-lifetime".equals(CASE)\n')

    s = _replace(s,
        '        if ("open-category".equals(CASE)) {\n'
        '            categoryEntry = export(OPEN_CATEGORY_NID, "sceRegOpenCategory");\n'
        '            categoryCloseEntry = export(CLOSE_CATEGORY_NID, "sceRegCloseCategory");\n'
        '        }\n',
        '        if ("open-category".equals(CASE) || "category-lifetime".equals(CASE)) {\n'
        '            categoryEntry = export(OPEN_CATEGORY_NID, "sceRegOpenCategory");\n'
        '            categoryCloseEntry = export(CLOSE_CATEGORY_NID, "sceRegCloseCategory");\n'
        '        }\n')

    s = _replace(s,
        '        if (!("empty-root".equals(CASE) || "handle-lifetime".equals(CASE) || "open-category".equals(CASE))) {\n',
        '        if (!("empty-root".equals(CASE) || "handle-lifetime".equals(CASE) || "open-category".equals(CASE) || "category-lifetime".equals(CASE))) {\n')

    s = _replace(s,
        '        if ("handle-lifetime".equals(CASE) || "open-category".equals(CASE)) {\n'
        '            CpuState cpu = RuntimeContext.cpu;\n',
        '        if ("handle-lifetime".equals(CASE) || "open-category".equals(CASE) || "category-lifetime".equals(CASE)) {\n'
        '            CpuState cpu = RuntimeContext.cpu;\n')

    anchor = '    private static int[] makeOpenCategoryHelper(int address, int moduleStart, int open, int close,\n'
    lifetime_methods = r'''    private static void emitLifetimeStringAndSentinel(List<Integer> words, int pathOffset, String path,
                                                        int outputOffset, int sentinel) {
        emit(words, mipsI(9, 29, 8, pathOffset));
        for (int offset = 0; offset <= path.length(); offset += 4) {
            int value = 0;
            for (int byteIndex = 0; byteIndex < 4; ++byteIndex) {
                int charIndex = offset + byteIndex;
                if (charIndex < path.length()) value |= (path.charAt(charIndex) & 0xFF) << (byteIndex * 8);
            }
            emit(words, mipsI(15, 0, 9, value >>> 16));
            emit(words, mipsI(13, 9, 9, value));
            emit(words, mipsI(43, 8, 9, 0));
            emit(words, mipsI(9, 8, 8, 4));
        }
        emit(words, mipsI(15, 0, 9, sentinel >>> 16));
        emit(words, mipsI(13, 9, 9, sentinel));
        emit(words, mipsI(43, 29, 9, outputOffset));
    }

    private static void emitLifetimeCategoryOpen(List<Integer> words, int address, int openCategory,
            String label, int pathOffset, int outputOffset, int mode, int resultOffset,
            int rootOpenResultOffset) {
        emit(words, mipsI(35, 29, 4, helperOutputOffset));
        emit(words, mipsI(9, 29, 5, pathOffset));
        if (mode >= Short.MIN_VALUE && mode <= Short.MAX_VALUE) emit(words, mipsI(9, 0, 6, mode));
        else emitAddress(words, 6, mode);
        emit(words, mipsI(9, 29, 7, outputOffset));
        emitAddress(words, 25, openCategory);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "category-open", pathOffset, outputOffset, mode, "category_root_open");
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, "category_root_open", rootOpenResultOffset);
    }

    private static void emitLifetimeCategoryClose(List<Integer> words, int address, int closeCategory,
            String label, String openLabel, int paramOffset, int outputOffset, int openResultOffset,
            int resultOffset, boolean forged) {
        int skipOnOpenError = -1;
        int skipOnUnwrittenOutput = -1;
        if (openLabel != null) {
            emit(words, mipsI(35, 29, 8, openResultOffset));
            skipOnOpenError = emit(words, 0);
            emit(words, 0);
            emit(words, mipsI(35, 29, 4, outputOffset));
            emit(words, mipsI(15, 0, 10, categorySentinelForOpen(openLabel) >>> 16));
            emit(words, mipsI(13, 10, 10, categorySentinelForOpen(openLabel)));
            skipOnUnwrittenOutput = emit(words, 0);
            emit(words, 0);
        } else {
            emitAddress(words, 4, 0x7FFFFFFF);
        }
        emitAddress(words, 25, closeCategory);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "category-close", paramOffset, outputOffset,
            -1, forged ? null : openLabel);
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        int after = words.size();
        if (skipOnOpenError >= 0) patchBranch(words, skipOnOpenError, 5, 8, 0, after);
        if (skipOnUnwrittenOutput >= 0) patchBranch(words, skipOnUnwrittenOutput, 4, 4, 10, after);
        if (openLabel != null) operationPlansAdd(label, openLabel, openResultOffset);
        else operationPlansAdd(label, "category_root_open", 0x2F4);
    }

    private static void emitLifetimeRegistryRootClose(List<Integer> words, int address, int close,
            String label, int resultOffset, int closeResultOffset) {
        emit(words, mipsI(35, 29, 8, resultOffset));
        int skipOnRootError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 4, helperOutputOffset));
        emit(words, mipsI(15, 0, 10, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 10, 10, HANDLE_OUTPUT_SENTINEL));
        int skipOnRootUnwritten = emit(words, 0);
        emit(words, 0);
        emitAddress(words, 25, close);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "close", -1, -1, -1, "category_root_open");
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, closeResultOffset));
        int after = words.size();
        patchBranch(words, skipOnRootError, 5, 8, 0, after);
        patchBranch(words, skipOnRootUnwritten, 4, 4, 10, after);
        operationPlansAdd(label, "category_root_open", resultOffset);
    }

    private static int[] makeCategoryLifetimeHelper(int address, int moduleStart, int open, int close,
                                                       int openCategory, int closeCategory) {
        final int frameSize = 0xC00;
        final int moduleResult = 0x2F0, rootOpenResult = 0x2F4;
        final int openAResult = 0x2F8, openBResult = 0x2FC, closeAResult = 0x300;
        final int openCResult = 0x304, staleAResult = 0x308, closeBResult = 0x30C;
        final int closeCResult = 0x310, duplicateCResult = 0x314, forgedResult = 0x318;
        final int openMissingResult = 0x31C, closeMissingResult = 0x320;
        final int openInvalidResult = 0x324, closeInvalidResult = 0x328, rootCloseResult = 0x32C;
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
        operationSuccessCount = operationErrorCount = operationSkippedCount = 0;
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
        emit(words, mipsI(15, 0, 9, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 9, 9, HANDLE_OUTPUT_SENTINEL));
        emit(words, mipsI(43, 29, 9, helperOutputOffset));

        emitLifetimeStringAndSentinel(words, 0x180, "/CONFIG/SYSTEM", 0x1C0, CATEGORY_SENTINEL_A);
        emitLifetimeStringAndSentinel(words, 0x380, "/CONFIG/SYSTEM", 0x3C0, CATEGORY_SENTINEL_B);
        emitLifetimeStringAndSentinel(words, 0x580, "/CONFIG/SYSTEM", 0x5C0, CATEGORY_SENTINEL_C);
        emitLifetimeStringAndSentinel(words, 0x780, "/CONFIG/PSPRECOMP_MISSING", 0x7C0, CATEGORY_SENTINEL_MISSING);
        emitLifetimeStringAndSentinel(words, 0x980, "/CONFIG/SYSTEM", 0x9C0, CATEGORY_SENTINEL_INVALID);
        for (int resultOffset : new int[] { moduleResult, rootOpenResult, openAResult, openBResult, closeAResult,
                openCResult, staleAResult, closeBResult, closeCResult, duplicateCResult, forgedResult,
                openMissingResult, closeMissingResult, openInvalidResult, closeInvalidResult, rootCloseResult }) {
            emit(words, mipsI(15, 0, 9, 0xDEAD));
            emit(words, mipsI(13, 9, 9, 0xBEEF));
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
        emit(words, mipsI(35, 29, 8, rootOpenResult));
        int skipCategoriesOnRootError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 8, helperOutputOffset));
        emit(words, mipsI(15, 0, 10, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 10, 10, HANDLE_OUTPUT_SENTINEL));
        int skipCategoriesOnRootUnwritten = emit(words, 0);
        emit(words, 0);

        emitLifetimeCategoryOpen(words, address, openCategory,
            "original.sceRegOpenCategory.live_a.mode2", 0x180, 0x1C0, 2, openAResult, rootOpenResult);
        emitLifetimeCategoryOpen(words, address, openCategory,
            "original.sceRegOpenCategory.live_b.mode2", 0x380, 0x3C0, 2, openBResult, rootOpenResult);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.live_a", "category_open_a", 0x180, 0x1C0,
            openAResult, closeAResult, false);
        emitLifetimeCategoryOpen(words, address, openCategory,
            "original.sceRegOpenCategory.reopen_c.mode2", 0x580, 0x5C0, 2, openCResult, rootOpenResult);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.stale_a_while_b_c_live", "category_open_a", 0x180, 0x1C0,
            openAResult, staleAResult, false);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.live_b", "category_open_b", 0x380, 0x3C0,
            openBResult, closeBResult, false);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.live_c", "category_open_c", 0x580, 0x5C0,
            openCResult, closeCResult, false);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.duplicate_c", "category_open_c", 0x580, 0x5C0,
            openCResult, duplicateCResult, false);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.forged_close", null, 0x180, 0x1C0,
            0, forgedResult, true);

        emitLifetimeCategoryOpen(words, address, openCategory,
            "original.sceRegOpenCategory.missing.mode2", 0x780, 0x7C0, 2, openMissingResult, rootOpenResult);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.missing_cleanup", "category_open_missing", 0x780, 0x7C0,
            openMissingResult, closeMissingResult, false);
        emitLifetimeCategoryOpen(words, address, openCategory,
            "original.sceRegOpenCategory.existing.invalid_mode", 0x980, 0x9C0, 0x7FFFFFFF,
            openInvalidResult, rootOpenResult);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.invalid_mode_cleanup", "category_open_invalid", 0x980, 0x9C0,
            openInvalidResult, closeInvalidResult, false);

        emitLifetimeRegistryRootClose(words, address, close,
            "original.sceRegCloseRegistry.category_root", rootOpenResult, rootCloseResult);

        int terminalIndex = words.size();
        patchBranch(words, skipOnInitError, 5, 2, 0, terminalIndex);
        patchBranch(words, skipCategoriesOnRootError, 5, 8, 0, terminalIndex);
        patchBranch(words, skipCategoriesOnRootUnwritten, 4, 8, 10, terminalIndex);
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

'''
    s = _replace(s, anchor, lifetime_methods + anchor)

    return s

