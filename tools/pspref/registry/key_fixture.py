# SPDX-License-Identifier: GPL-3.0-or-later
from __future__ import annotations

import importlib.util
import hashlib
from pathlib import Path

BASE_FIXTURE_PATH = Path(__file__).resolve().with_name('category_lifetime_fixture.py')
BASE_FIXTURE_SHA256 = '127816699c52e505ea5be4e68f1ccf129d4914f41032f00ccac02dec3f47b391'


def _load_base():
    with BASE_FIXTURE_PATH.open('rb') as stream:
        actual_sha256 = hashlib.file_digest(stream, 'sha256').hexdigest()
    if actual_sha256 != BASE_FIXTURE_SHA256:
        raise ValueError('pinned category-lifetime fixture source identity changed')
    spec = importlib.util.spec_from_file_location('registry_category_lifetime_fixture_for_key_probe', BASE_FIXTURE_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError('cannot load pinned category-lifetime fixture')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _replace(source: str, old: str, new: str, expected: int = 1) -> str:
    count = source.count(old)
    if count != expected:
        raise ValueError(f'key fixture anchor count {count}, expected {expected}: {old[:140]!r}')
    return source.replace(old, new)


def source() -> str:
    s = _load_base().source()

    s = _replace(s,
        '    private static final int CLOSE_CATEGORY_NID = 0x0CAE832B;\n',
        '    private static final int CLOSE_CATEGORY_NID = 0x0CAE832B;\n'
        '    private static final int KEY_INFO_NID = 0xC5768D02;\n'
        '    private static final int KEY_VALUE_NID = 0x30BE0259;\n')

    s = _replace(s,
        '        } else {\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n'
        '            int observedParamOffset;\n',
        '        } else if ("key-info".equals(marker.kind) || "key-value".equals(marker.kind)) {\n'
        '            param = args[1];\n'
        '            output = args[2];\n'
        '            String keyName = Utilities.readStringNZ(param, 64);\n'
        '            String expectedName = marker.label.contains("missing_key") ? "__psprecomp_missing_key__" : "exh_mode";\n'
        '            int categoryHandle = Memory.getInstance().read32(cpu._sp + CATEGORY_OUTPUT_OFFSET);\n'
        '            boolean keyInfo = "key-info".equals(marker.kind);\n'
        '            boolean validLastArg = keyInfo ? args[3] == cpu._sp + marker.outputOffset + 4 : args[3] == marker.mode;\n'
        '            int expectedFirstOutput = marker.label.contains("missing_key") ? 0xA11CE011 : 0;\n'
        '            int expectedSecondOutput = marker.label.contains("missing_key") ? 0xA11CE022 : 0;\n'
        '            int expectedValueWord = marker.label.endsWith("small_capacity") ? 0xA55AA502\n'
        '                : marker.label.contains("missing_key") ? 0xA55AA503 : 0xA55AA501;\n'
        '            boolean validInitialOutputs = keyInfo\n'
        '                ? Memory.getInstance().read32(output) == expectedFirstOutput\n'
        '                    && Memory.getInstance().read32(output + 4) == expectedSecondOutput\n'
        '                : Memory.getInstance().read32(output) == expectedValueWord;\n'
        '            if (args[0] != categoryHandle || categoryHandle == 0\n'
        '                    || !expectedName.equals(keyName)\n'
        '                    || param != cpu._sp + marker.paramOffset\n'
        '                    || output != cpu._sp + marker.outputOffset\n'
        '                    || !validLastArg || !validInitialOutputs\n'
        '                    || !callerMemoryWindow(param - 16, 0x148)) {\n'
        '                failScheduled("original Registry key helper inputs, initial output bytes, or guard window differ from the authored case: " + marker.label);\n'
        '                return false;\n'
        '            }\n'
        '            windowAddress = param - 16;\n'
        '            paramBefore = readBytes(param, keyName.length() + 1);\n'
        '            windowBefore = readBytes(windowAddress, 0x148);\n'
        '        } else {\n'
        '            String observationBuffer = marker.conditionOpenLabel == null ? "open_a" : marker.conditionOpenLabel;\n'
        '            int observedParamOffset;\n')

    s = _replace(s,
        '        } else if ("category-close".equals(marker.kind)) {\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n',
        '        } else if ("key-info".equals(marker.kind)) {\n'
        '            byte[] keyAfter = readBytes(active.param, active.paramBefore.length);\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            int outputOffset = active.output - active.windowAddress;\n'
        '            int typeBefore = bytesWord(active.windowBefore, outputOffset);\n'
        '            int sizeBefore = bytesWord(active.windowBefore, outputOffset + 4);\n'
        '            int typeAfter = Memory.getInstance().read32(active.output);\n'
        '            int sizeAfter = Memory.getInstance().read32(active.output + 4);\n'
        '            String keyName = Utilities.readStringNZ(active.param, 64);\n'
        '            inputJson = "{\\\"key_address\\\":" + json(hex(active.param)) + ",\\\"key\\\":" + json(keyName)\n'
        '                + ",\\\"before_hex\\\":" + json(bytesHex(active.paramBefore)) + ",\\\"after_hex\\\":" + json(bytesHex(keyAfter)) + "}";\n'
        '            outputJson = "{\\\"type_address\\\":" + json(hex(active.output))\n'
        '                + ",\\\"size_address\\\":" + json(hex(active.output + 4))\n'
        '                + ",\\\"before_type\\\":" + json(hex(typeBefore)) + ",\\\"before_size\\\":" + json(hex(sizeBefore))\n'
        '                + ",\\\"after_type\\\":" + json(hex(typeAfter)) + ",\\\"after_size\\\":" + json(hex(sizeAfter)) + "}";\n'
        '            guardsJson = keyGuardJson(active.windowAddress, active.windowBefore, windowAfter,\n'
        '                active.param - active.windowAddress, active.paramBefore.length, outputOffset, 8);\n'
        '        } else if ("key-value".equals(marker.kind)) {\n'
        '            byte[] keyAfter = readBytes(active.param, active.paramBefore.length);\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n'
        '            int outputOffset = active.output - active.windowAddress;\n'
        '            int requestedSize = active.args[3];\n'
        '            byte[] valueAfter = readBytes(active.output, requestedSize);\n'
        '            String keyName = Utilities.readStringNZ(active.param, 64);\n'
        '            inputJson = "{\\\"key_address\\\":" + json(hex(active.param)) + ",\\\"key\\\":" + json(keyName)\n'
        '                + ",\\\"before_hex\\\":" + json(bytesHex(active.paramBefore)) + ",\\\"after_hex\\\":" + json(bytesHex(keyAfter)) + "}";\n'
        '            outputJson = "{\\\"address\\\":" + json(hex(active.output)) + ",\\\"requested_size\\\":" + requestedSize\n'
        '                + ",\\\"before_hex\\\":" + json(bytesHex(active.windowBefore, outputOffset, requestedSize))\n'
        '                + ",\\\"after_hex\\\":" + json(bytesHex(valueAfter)) + "}";\n'
        '            guardsJson = keyGuardJson(active.windowAddress, active.windowBefore, windowAfter,\n'
        '                active.param - active.windowAddress, active.paramBefore.length, outputOffset, requestedSize);\n'
        '        } else if ("category-close".equals(marker.kind)) {\n'
        '            byte[] windowAfter = readBytes(active.windowAddress, 0x148);\n')

    s = _replace(s,
        '            + ("category-lifetime".equals(CASE) && "category-close".equals(marker.kind)\n'
        '                ? ",\\\"handle_symbol\\\":" + json(marker.conditionOpenLabel == null ? "forged_literal_0x7fffffff" : categoryHandleSymbol(marker.conditionOpenLabel)) : "")\n',
        '            + ("category-lifetime".equals(CASE) && ("category-close".equals(marker.kind)\n'
        '                || "key-info".equals(marker.kind) || "key-value".equals(marker.kind))\n'
        '                ? ",\\\"handle_symbol\\\":" + json("category_a") : "")\n')

    s = _replace(s,
        '    private static String operationExportName(OperationMarker marker) {\n'
        '        if ("category-open".equals(marker.kind)) return "sceRegOpenCategory";\n',
        '    private static String operationExportName(OperationMarker marker) {\n'
        '        if ("key-info".equals(marker.kind)) return "sceRegGetKeyInfoByName";\n'
        '        if ("key-value".equals(marker.kind)) return "sceRegGetKeyValueByName";\n'
        '        if ("category-open".equals(marker.kind)) return "sceRegOpenCategory";\n')
    s = _replace(s,
        '    private static int operationExportNid(OperationMarker marker) {\n'
        '        if ("category-open".equals(marker.kind)) return OPEN_CATEGORY_NID;\n',
        '    private static int operationExportNid(OperationMarker marker) {\n'
        '        if ("key-info".equals(marker.kind)) return KEY_INFO_NID;\n'
        '        if ("key-value".equals(marker.kind)) return KEY_VALUE_NID;\n'
        '        if ("category-open".equals(marker.kind)) return OPEN_CATEGORY_NID;\n')

    s = _replace(s,
        '    private static boolean finalizeOperationPlan(int sp) {\n',
        '    private static String keyGuardJson(int address, byte[] before, byte[] after,\n'
        '            int inputOffset, int inputLength, int outputOffset, int outputLength) {\n'
        '        if (inputOffset < 0 || inputLength < 0 || outputOffset < 0 || outputLength < 0\n'
        '                || inputOffset + inputLength > before.length || outputOffset + outputLength > before.length) {\n'
        '            throw new IllegalArgumentException("Registry key operation guard offsets exceed its captured window");\n'
        '        }\n'
        '        return "{\\\"window_address\\\":" + json(hex(address)) + ",\\\"window_length\\\":" + before.length\n'
        '            + ",\\\"before_hex\\\":" + json(bytesHex(before)) + ",\\\"after_hex\\\":" + json(bytesHex(after))\n'
        '            + ",\\\"input_offset\\\":" + inputOffset + ",\\\"input_length\\\":" + inputLength\n'
        '            + ",\\\"output_offset\\\":" + outputOffset + ",\\\"output_length\\\":" + outputLength\n'
        '            + ",\\\"leading_guard_before_hex\\\":" + json(bytesHex(before, 0, outputOffset))\n'
        '            + ",\\\"leading_guard_after_hex\\\":" + json(bytesHex(after, 0, outputOffset))\n'
        '            + ",\\\"trailing_guard_before_hex\\\":" + json(bytesHex(before, outputOffset + outputLength, before.length - outputOffset - outputLength))\n'
        '            + ",\\\"trailing_guard_after_hex\\\":" + json(bytesHex(after, outputOffset + outputLength, after.length - outputOffset - outputLength)) + "}";\n'
        '    }\n'
        '    private static boolean finalizeOperationPlan(int sp) {\n')

    s = _replace(s,
        '                if (skipReason == null && "category_root_open".equals(plan.conditionOpenLabel)\n'
        '                        && !outputHandleReturned(sp, plan.conditionOpenLabel)) {\n'
        '                    skipReason = "category root Open did not change its sentinel output; no category handle was passed";\n'
        '                }\n',
        '                if (skipReason == null && ("category_root_open".equals(plan.conditionOpenLabel)\n'
        '                        || plan.conditionOpenLabel.startsWith("category_open_"))\n'
        '                        && !outputHandleReturned(sp, plan.conditionOpenLabel)) {\n'
        '                    skipReason = plan.conditionOpenLabel + " returned success without changing its output sentinel; dependent key/category call was skipped";\n'
        '                }\n'
        '                if (skipReason == null && (plan.label.endsWith(".exh_mode.value")\n'
        '                        || plan.label.endsWith(".exh_mode.small_capacity"))) {\n'
        '                    int keyType = Memory.getInstance().read32(sp + 0x280);\n'
        '                    int keySize = Memory.getInstance().read32(sp + 0x284);\n'
        '                    if (keyType != 2 || keySize != 4) {\n'
        '                        skipReason = "exh_mode metadata was " + hex(keyType) + "/" + hex(keySize)\n'
        '                            + "; these value probes require the source-backed type2/size4 entry";\n'
        '                    }\n'
        '                }\n')

    key_methods = r'''    private static void emitKeyInfoCall(List<Integer> words, int address, int keyInfo,
            String label, int keyOffset, int typeOffset, int resultOffset,
            String categoryLabel, int categoryResultOffset) {
        emit(words, mipsI(35, 29, 4, categoryOutputOffsetForOpen(categoryLabel)));
        emit(words, mipsI(9, 29, 5, keyOffset));
        emit(words, mipsI(9, 29, 6, typeOffset));
        emit(words, mipsI(9, 29, 7, typeOffset + 4));
        emitAddress(words, 25, keyInfo);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "key-info", keyOffset, typeOffset, -1, categoryLabel);
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, categoryLabel, categoryResultOffset);
    }

    private static void emitKeyValueCall(List<Integer> words, int address, int keyValue,
            String label, int keyOffset, int bufferOffset, int capacity, int resultOffset,
            String conditionLabel, int conditionResultOffset) {
        emit(words, mipsI(35, 29, 4, categoryOutputOffsetForOpen("category_open_a")));
        emit(words, mipsI(9, 29, 5, keyOffset));
        emit(words, mipsI(9, 29, 6, bufferOffset));
        emit(words, mipsI(9, 0, 7, capacity));
        emitAddress(words, 25, keyValue);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, "key-value", keyOffset, bufferOffset, capacity, "category_open_a");
        operationCallMarkers.put(Integer.valueOf(callPc), marker);
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        int resumePc = address + words.size() * 4;
        operationResumeMarkers.put(Integer.valueOf(resumePc), marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, conditionLabel, conditionResultOffset);
    }

    private static int[] makeKeyReadHelper(int address, int moduleStart, int open, int close,
            int openCategory, int closeCategory, int keyInfo, int keyValue) {
        final int frameSize = 0x800;
        final int moduleResult = 0x700, rootOpenResult = 0x704, categoryOpenResult = 0x708;
        final int infoResult = 0x70C, valueResult = 0x710, smallResult = 0x714;
        final int missingInfoResult = 0x718, missingValueResult = 0x71C;
        final int categoryCloseResult = 0x720, rootCloseResult = 0x724;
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
        emitLifetimeStringAndSentinel(words, 0x180, "/CONFIG/SYSTEM", 0x1C0, CATEGORY_SENTINEL_A);
        emitLifetimeStringAndSentinel(words, 0x240, "exh_mode", 0x280, 0);
        emitLifetimeStringAndSentinel(words, 0x380, "__psprecomp_missing_key__", 0x3C0, 0xA11CE011);
        emit(words, mipsI(15, 0, 9, 0xA11C));
        emit(words, mipsI(13, 9, 9, 0xE022));
        emit(words, mipsI(43, 29, 9, 0x3C4));
        emit(words, mipsI(15, 0, 9, 0xA55A));
        emit(words, mipsI(13, 9, 9, 0xA501));
        emit(words, mipsI(43, 29, 9, 0x2C0));
        emit(words, mipsI(15, 0, 9, 0xA55A));
        emit(words, mipsI(13, 9, 9, 0xA502));
        emit(words, mipsI(43, 29, 9, 0x300));
        emit(words, mipsI(15, 0, 9, 0xA55A));
        emit(words, mipsI(13, 9, 9, 0xA503));
        emit(words, mipsI(43, 29, 9, 0x400));

        for (int resultOffset : new int[] { moduleResult, rootOpenResult, categoryOpenResult, infoResult,
                valueResult, smallResult, missingInfoResult, missingValueResult, categoryCloseResult, rootCloseResult }) {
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

        emitOpenOperation(words, address, open, "original.sceRegOpenRegistry.key_read_root_mode2",
            helperParamOffset, 2, rootOpenResult, false);
        emit(words, mipsI(35, 29, 8, rootOpenResult));
        int skipToRootCloseOnRootError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 8, helperOutputOffset));
        emit(words, mipsI(15, 0, 10, HANDLE_OUTPUT_SENTINEL >>> 16));
        emit(words, mipsI(13, 10, 10, HANDLE_OUTPUT_SENTINEL));
        int skipToRootCloseOnRootUnwritten = emit(words, 0);
        emit(words, 0);

        emitLifetimeCategoryOpen(words, address, openCategory,
            "original.sceRegOpenCategory.live_a.mode2", 0x180, 0x1C0, 2,
            categoryOpenResult, rootOpenResult);
        emit(words, mipsI(35, 29, 8, categoryOpenResult));
        int skipToCategoryUnavailableOnCategoryError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 8, 0x1C0));
        emit(words, mipsI(15, 0, 10, CATEGORY_SENTINEL_A >>> 16));
        emit(words, mipsI(13, 10, 10, CATEGORY_SENTINEL_A));
        int skipToCategoryUnavailableOnCategoryUnwritten = emit(words, 0);
        emit(words, 0);

        emitKeyInfoCall(words, address, keyInfo,
            "original.sceRegGetKeyInfoByName.exh_mode", 0x240, 0x280, infoResult,
            "category_open_a", categoryOpenResult);
        emit(words, mipsI(35, 29, 8, infoResult));
        int skipActualValuesOnInfoError = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 8, 0x280));
        emit(words, mipsI(9, 0, 10, 2));
        int skipActualValuesOnTypeMismatch = emit(words, 0);
        emit(words, 0);
        emit(words, mipsI(35, 29, 8, 0x284));
        emit(words, mipsI(9, 0, 10, 4));
        int skipActualValuesOnSizeMismatch = emit(words, 0);
        emit(words, 0);
        emitKeyValueCall(words, address, keyValue,
            "original.sceRegGetKeyValueByName.exh_mode.value", 0x240, 0x2C0, 4, valueResult,
            "original.sceRegGetKeyInfoByName.exh_mode", infoResult);
        emitKeyValueCall(words, address, keyValue,
            "original.sceRegGetKeyValueByName.exh_mode.small_capacity", 0x240, 0x300, 2, smallResult,
            "original.sceRegGetKeyInfoByName.exh_mode", infoResult);
        int actualValuesSkipped = words.size();
        patchBranch(words, skipActualValuesOnInfoError, 5, 8, 0, actualValuesSkipped);
        patchBranch(words, skipActualValuesOnTypeMismatch, 5, 8, 10, actualValuesSkipped);
        patchBranch(words, skipActualValuesOnSizeMismatch, 5, 8, 10, actualValuesSkipped);

        emitKeyInfoCall(words, address, keyInfo,
            "original.sceRegGetKeyInfoByName.missing_key", 0x380, 0x3C0, missingInfoResult,
            "category_open_a", categoryOpenResult);
        emitKeyValueCall(words, address, keyValue,
            "original.sceRegGetKeyValueByName.missing_key", 0x380, 0x400, 4, missingValueResult,
            "category_open_a", categoryOpenResult);
        emitLifetimeCategoryClose(words, address, closeCategory,
            "original.sceRegCloseCategory.CONFIG_SYSTEM", "category_open_a", 0x180, 0x1C0,
            categoryOpenResult, categoryCloseResult, false);
        int skipRootCloseAfterCategory = emit(words, 0);
        emit(words, 0);
        int categoryUnavailable = words.size();
        int rootClose = words.size();
        patchBranch(words, skipToCategoryUnavailableOnCategoryError, 5, 8, 0, categoryUnavailable);
        patchBranch(words, skipToCategoryUnavailableOnCategoryUnwritten, 4, 8, 10, categoryUnavailable);
        patchBranch(words, skipToRootCloseOnRootError, 5, 8, 0, rootClose);
        patchBranch(words, skipToRootCloseOnRootUnwritten, 4, 8, 10, rootClose);
        patchBranch(words, skipRootCloseAfterCategory, 4, 0, 0, rootClose);
        emitLifetimeRegistryRootClose(words, address, close,
            "original.sceRegCloseRegistry.key_read_root", rootOpenResult, rootCloseResult);

        int terminalIndex = words.size();
        patchBranch(words, skipOnInitError, 5, 2, 0, terminalIndex);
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
    s = _replace(s, '    private static int[] makeCategoryLifetimeHelper(int address, int moduleStart, int open, int close,\n', key_methods + '    private static int[] makeCategoryLifetimeHelper(int address, int moduleStart, int open, int close,\n')

    s = _replace(s,
        '        int categoryCloseEntry = 0;\n'
        '        if ("open-category".equals(CASE) || "category-lifetime".equals(CASE)) {\n'
        '            categoryEntry = export(OPEN_CATEGORY_NID, "sceRegOpenCategory");\n'
        '            categoryCloseEntry = export(CLOSE_CATEGORY_NID, "sceRegCloseCategory");\n'
        '        }\n',
        '        int categoryCloseEntry = 0;\n'
        '        int keyInfoEntry = 0;\n'
        '        int keyValueEntry = 0;\n'
        '        if ("open-category".equals(CASE) || "category-lifetime".equals(CASE)) {\n'
        '            categoryEntry = export(OPEN_CATEGORY_NID, "sceRegOpenCategory");\n'
        '            categoryCloseEntry = export(CLOSE_CATEGORY_NID, "sceRegCloseCategory");\n'
        '        }\n'
        '        if ("category-lifetime".equals(CASE)) {\n'
        '            keyInfoEntry = export(KEY_INFO_NID, "sceRegGetKeyInfoByName");\n'
        '            keyValueEntry = export(KEY_VALUE_NID, "sceRegGetKeyValueByName");\n'
        '        }\n')
    s = _replace(s,
        '        int[] code = "category-lifetime".equals(CASE)\n'
        '            ? makeCategoryLifetimeHelper(helperAddress, moduleStart, openEntry, closeEntry, categoryEntry, categoryCloseEntry)\n',
        '        int[] code = "category-lifetime".equals(CASE)\n'
        '            ? makeKeyReadHelper(helperAddress, moduleStart, openEntry, closeEntry, categoryEntry, categoryCloseEntry, keyInfoEntry, keyValueEntry)\n')

    return s
