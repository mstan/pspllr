#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the pinned original two-argument sceVshBridge export on Jpcsp's scheduled RuntimeThread."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time
import types

sys.dont_write_bytecode = True
OUTPUTS_CREATED_BY_THIS_RUN: set[Path] = set()

REFERENCE_REVISION = 'cd20cf312b358b4260f26f6754f9c62926c70ba6'
JAR_SHA256 = '7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270'
PRX_SHA256 = '19e0b1c563adf1a691065c9643bcd533f834eba11c140dadf168610268c03788'
TEMPLATE_SHA256 = '4a5eb2ed0349f4ada2f9257628b37673092a1af383b21ef44dcec1b453a787a9'
BUILD_HELPER_SHA256 = '131efabcc239ce0376453c5840625c9dc32c0ba343a443e02749a9eb408f80a7'
THREADMAN_SHA256 = 'e2106abd57d904f07391494e28d8ea405966e12eb34911a129d08fd0f6594e4c'
PRX_RELATIVE_EXPORT = 0xE30
EXPORT_NID = 0xDB7C3D5A
GET_USER_LEVEL_NID = 0xF6427665
SUSPEND_DISPATCH_NID = 0x3AD58B8C
RESUME_DISPATCH_NID = 0x27E22EC2
JDK_DEFAULT = Path(r'C:\Program Files\Eclipse Adoptium\jdk-17.0.19.10-hotspot')
BASE_SOURCES = {
    'src/jpcsp/Processor.java': 'ea9982f17681ed6f95173a76a8769c1a0ff784d7417dbd2d34d2b7a46823184e',
    'src/jpcsp/MainGUI.java': '99581864b3460c7b5d78370c64b176cf4dc26c004901bf653f4866f2b63bc0de',
}


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write_text(path: Path, value: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value, encoding='utf-8', newline='\n')


def write_json(path: Path, value: object) -> None:
    write_text(path, json.dumps(value, indent=2, sort_keys=True) + '\n')


def load_local_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f'Could not load local helper module: {path}')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', required=True, type=Path,
                        help='Pinned Jpcsp checkout with source-trace/ and inputs-01/.')
    parser.add_argument('--output', required=True, type=Path,
                        help='Fresh output directory on G:; all generated data stays below it.')
    parser.add_argument('--jdk', type=Path, default=JDK_DEFAULT)
    parser.add_argument('--seconds', type=int, default=30,
                        help='Maximum emulator run time in seconds (1..30).')
    negative = parser.add_mutually_exclusive_group()
    negative.add_argument('--deny-suspend-dispatch', action='store_true',
                          help='Reject the exact SuspendDispatch provider before its body runs.')
    negative.add_argument('--inject-helper-word-mismatch', action='store_true',
                          help='Corrupt the authored helper word and require a pre-execution rejection.')
    args = parser.parse_args(argv)
    if not 1 <= args.seconds <= 30:
        parser.error('--seconds must be between 1 and 30')
    args.reference_root = args.reference_root.resolve()
    args.output = args.output.resolve()
    args.jdk = args.jdk.resolve()
    if args.output.drive.upper() != 'G:':
        parser.error('--output must be on G:')
    if args.output.exists():
        parser.error('--output must be a fresh directory; evidence is never overwritten')
    if not args.reference_root.is_dir():
        parser.error('--reference-root must name an existing pinned reference directory')
    if not (args.jdk / 'bin' / 'javac.exe').is_file() or not (args.jdk / 'bin' / 'java.exe').is_file():
        parser.error('--jdk must contain bin/javac.exe and bin/java.exe')
    return args


def replace_once(text: str, old: str, new: str, label: str) -> str:
    count = text.count(old)
    if count != 1:
        raise ValueError(f'Expected one {label} anchor, found {count}')
    return text.replace(old, new)


def replace_method(text: str, signature: str, replacement: str) -> str:
    start = text.find(signature)
    if start < 0 or text.find(signature, start + len(signature)) >= 0:
        raise ValueError(f'Expected one Java method signature: {signature}')
    brace = text.find('{', start + len(signature))
    if brace < 0:
        raise ValueError(f'Method body missing: {signature}')
    depth = 0
    state = 'normal'
    escaped = False
    index = brace
    while index < len(text):
        char = text[index]
        next_char = text[index + 1] if index + 1 < len(text) else ''
        if state == 'string':
            if escaped:
                escaped = False
            elif char == '\\':
                escaped = True
            elif char == '"':
                state = 'normal'
        elif state == 'char':
            if escaped:
                escaped = False
            elif char == '\\':
                escaped = True
            elif char == "'":
                state = 'normal'
        elif state == 'line':
            if char == '\n':
                state = 'normal'
        elif state == 'block':
            if char == '*' and next_char == '/':
                state = 'normal'
                index += 1
        else:
            if char == '"':
                state = 'string'
            elif char == "'":
                state = 'char'
            elif char == '/' and next_char == '/':
                state = 'line'
                index += 1
            elif char == '/' and next_char == '*':
                state = 'block'
                index += 1
            elif char == '{':
                depth += 1
            elif char == '}':
                depth -= 1
                if depth == 0:
                    return text[:start] + replacement + text[index + 1:]
        index += 1
    raise ValueError(f'Unterminated Java method body: {signature}')


def insert_before(text: str, anchor: str, insertion: str) -> str:
    return replace_once(text, anchor, insertion + anchor, 'insertion')


def transform_fixture(template: str, user_level: int) -> tuple[str, list[str]]:
    if hashlib.sha256(template.encode('utf-8')).hexdigest() != TEMPLATE_SHA256:
        raise ValueError('Pinned RTC scheduled fixture template changed')
    changes: list[str] = []

    def method(signature: str, body: str, label: str) -> None:
        nonlocal template
        template = replace_method(template, signature, body)
        changes.append(label)

    method('private static SceModule findRegistryModule()', r'''private static SceModule findRegistryModule() {
        for (SceModule module : Managers.modules.values()) {
            if (module.pspfilename != null && module.pspfilename.toLowerCase().endsWith("vshbridge.prx")) return module;
        }
        return null;
    }''', 'find loaded module by exact owned filename')

    method('private static int rtcObservedWindowAddress()', r'''private static int rtcObservedWindowAddress() {
        if (registryModule == null || registryModule.text_size < 0xE80 || registryModule.nsegment < 2
                || registryModule.segmentaddr[1] != registryModule.text_addr + 0x6AB0
                || registryModule.segmentsize[1] != 0x60) {
            throw new IllegalStateException("loaded bridge module PT_LOAD layout differs from owned PRX metadata");
        }
        Memory memory = Memory.getInstance();
        int highInstruction = memory.read32(registryModule.text_addr + 0xE78);
        int lowInstruction = memory.read32(registryModule.text_addr + 0xE7C);
        if ((highInstruction >>> 26) != 0x0F || ((highInstruction >>> 16) & 31) != 4
                || (lowInstruction >>> 26) != 9 || ((lowInstruction >>> 21) & 31) != 4
                || ((lowInstruction >>> 16) & 31) != 5) {
            throw new IllegalStateException("owned export's table address relocation instructions changed");
        }
        int table = (((highInstruction & 0xFFFF) << 16) + (short)(lowInstruction & 0xFFFF));
        long start = registryModule.segmentaddr[1] & 0xFFFFFFFFL;
        long end = start + (registryModule.segmentsize[1] & 0xFFFFFFFFL);
        long address = table & 0xFFFFFFFFL;
        if ((table & 3) != 0 || address < start || address + 16 > end || !ram(table, 16)) {
            throw new IllegalStateException("owned four-slot table is outside PT_LOAD1 data/BSS: hi="
                + Integer.toHexString(highInstruction) + " lo=" + Integer.toHexString(lowInstruction)
                + " table=" + Integer.toHexString(table) + " data=" + Integer.toHexString(registryModule.segmentaddr[1])
                + " size=" + Integer.toHexString(registryModule.segmentsize[1]) + " ram=" + ram(table, 16));
        }
        bridgeTableBase = table;
        int[] values = bridgeTableWords();
        for (int value : values) if (value != 0) {
            throw new IllegalStateException("VSH bridge slot table is nonzero before any module_start call; refusing to seed/clear it");
        }
        bridgeInitialTable = bridgeTableJson(values);
        return table;
    }''', 'derive and validate the relocated four-word table from owned instructions and PT_LOAD1')

    method('private static boolean rtcAllowedProvider(ImportCall call)', r'''private static boolean rtcAllowedProvider(ImportCall call) {
        if (call == null) return false;
        return (call.nid == 0xF6427665 && "ThreadManForKernel".equals(call.library)
                    && "sceKernelGetUserLevel".equals(call.function.getFunctionName()))
            || (call.nid == 0x3AD58B8C && "ThreadManForKernel".equals(call.library)
                    && "sceKernelSuspendDispatchThread".equals(call.function.getFunctionName()))
            || (call.nid == 0x27E22EC2 && "ThreadManForKernel".equals(call.library)
                    && "sceKernelResumeDispatchThread".equals(call.function.getFunctionName()));
    }''', 'allow only the three observed original-export HLE dependencies')

    method('private static int[] makeRtcHelper(int address, int moduleStart, int registerEntry, int unregisterEntry)', r'''private static int[] makeRtcHelper(int address, int moduleStart, int registerEntry, int unregisterEntry) {
        final int frame = 0x80;
        helperFrameSize = frame;
        helperModuleStartResultOffset = 0x10;
        helperOpenResultOffset = 0x14;
        helperCloseResultOffset = 0x18;
        helperHandleOffset = 0x1C;
        helperNoResult = 0xDEADBEEF;
        helperModuleStartCallPc = helperModuleStartResumePc = -1;
        helperOpenCallPc = helperOpenResumePc = helperCloseCallPc = helperCloseResumePc = -1;
        bridgeCallPc = new int[] {-1, -1, -1};
        bridgeResumePc = new int[] {-1, -1, -1};
        bridgeResultOffset = new int[] {0x20, 0x24, 0x28};
        bridgeArg0Offset = new int[] {0x30, 0x38, 0x40};
        bridgeArg1Offset = new int[] {0x34, 0x3C, 0x44};
        bridgeLabels = new String[] {
            "original.sceVshBridge.DB7C3D5A.slot1_callback_0x122",
            "original.sceVshBridge.DB7C3D5A.invalid_slot4_callback_0x124",
            "original.sceVshBridge.DB7C3D5A.occupied_slot1_callback_0x123"
        };
        bridgeOperationJson.clear();
        bridgeOperationIndex = -1;
        bridgeAbisValid = true;
        bridgeEntryCpu = new CpuState[3];
        bridgeEntryThreadUid = new int[3];
        bridgeEntrySp = new int[3];
        bridgeEntryGp = new int[3];
        bridgeEntryK1 = new int[3];
        bridgeEntryCalleeSaved = new String[3];
        List<Integer> words = new ArrayList<Integer>();
        emit(words, mipsI(9, 29, 29, -frame));
        emit(words, mipsI(43, 29, 31, frame - 8));
        emit(words, mipsI(43, 29, 28, frame - 4));
        emitAddress(words, 8, helperNoResult);
        for (int offset : bridgeResultOffset) emit(words, mipsI(43, 29, 8, offset));
        for (int i = 0; i < bridgeLabels.length; ++i) {
            int slot = i == 1 ? 4 : 1;
            int callbackId = i == 0 ? 0x122 : (i == 1 ? 0x124 : 0x123);
            emit(words, mipsI(9, 0, 4, slot));
            emitAddress(words, 5, callbackId);
            emit(words, mipsI(43, 29, 4, bridgeArg0Offset[i]));
            emit(words, mipsI(43, 29, 5, bridgeArg1Offset[i]));
            emitAddress(words, 25, registerEntry);
            bridgeCallPc[i] = address + words.size() * 4;
            emit(words, mipsR(25, 0, 31, 0, 9));
            emit(words, 0);
            bridgeResumePc[i] = address + words.size() * 4;
            emit(words, mipsI(43, 29, 2, bridgeResultOffset[i]));
        }
        int terminalIndex = words.size();
        helperTerminalPc = address + terminalIndex * 4;
        emit(words, (2 << 26) | ((helperTerminalPc >>> 2) & 0x03FFFFFF));
        emit(words, 0);
        helperSize = words.size() * 4;
        int[] result = new int[words.size()]; helperWords.clear();
        for (int i = 0; i < words.size(); ++i) { result[i] = words.get(i); helperWords.put(address + i * 4, result[i]); }
        return result;
    }''', 'author a small scheduled caller helper for three two-argument bridge calls')

    method('private static void finishRtcScheduledOperation()', r'''private static void finishRtcScheduledOperation() {
        CpuState cpu = RuntimeContext.cpu;
        if (cpu == null) { failScheduled("bridge terminal fence has no RuntimeContext CPU"); return; }
        int sp = cpu._sp;
        int[] results = new int[] {
            Memory.getInstance().read32(sp + bridgeResultOffset[0]),
            Memory.getInstance().read32(sp + bridgeResultOffset[1]),
            Memory.getInstance().read32(sp + bridgeResultOffset[2])
        };
        int[] finalTable = bridgeTableWords();
        boolean allReached = true;
        for (int value : results) if (value == helperNoResult) allReached = false;
        boolean tracesComplete = originalExportTraces.size() == 3 && bridgeOperationJson.size() == 6;
        boolean expectedResults = results[0] == 0 && results[1] == 0x80000102 && results[2] == 0x80000020;
        boolean expectedTable = finalTable[0] == 0 && finalTable[1] == 0x122 && finalTable[2] == 0 && finalTable[3] == 0;
        boolean workerProfile = fixtureThread != null && fixtureThread.attr == 0x00105000
            && Modules.ThreadManForUserModule.getCurrentThreadID() == fixtureThreadUid;
        boolean complete = allReached && tracesComplete && expectedResults && expectedTable && workerProfile && bridgeAbisValid
            && error == null;
        callJson.addAll(bridgeOperationJson);
        callJson.add("{\"case\":\"vshbridge_operation_summary\",\"module_start_called\":false"
            + ",\"initial_table\":" + bridgeInitialTable + ",\"final_table\":" + bridgeTableJson(finalTable)
            + ",\"results\":[" + json(hex(results[0])) + "," + json(hex(results[1])) + "," + json(hex(results[2])) + "]"
            + ",\"all_calls_reached\":" + allReached + ",\"original_export_traces_complete\":" + tracesComplete
            + ",\"table_semantics_matched\":" + expectedTable + ",\"result_semantics_matched\":" + expectedResults
            + ",\"caller_profile_matched\":" + workerProfile
            + ",\"caller_cpu_gp_sp_k1_ra_and_callee_saved_witnesses\":" + bridgeAbisValid
            + ",\"callback_ids_are_opaque_inputs\":true,\"callback_identity_qualified\":false"
            + ",\"get_user_level_dependency\":{\"pinned_jpcsp_raw_result\":4,\"fixture_input\":" + USER_LEVEL_INPUT
            + ",\"profile_does_not_claim_original_threadman_permission_semantics\":true}"
            + ",\"module_start_policy\":\"not invoked; loader-provided BSS table was observed zero before first export call\""
            + ",\"scope\":\"owned sceVshBridge PRX DB7C3D5A export; three bounded slot/result cases on one scheduled Jpcsp RuntimeThread with explicit GetUserLevel fixture inputs\""
            + ",\"complete\":" + complete + "}");
        status = complete ? "complete" : "error";
        if (!complete && error == null) error = "VSH bridge original-export batch failed a call, trace, table, result, or caller guard";
        clockEvents.add("{\"phase\":\"vshbridge_fixture_terminal\",\"microtime\":" + Emulator.getClock().microTime()
            + ",\"current_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
        scheduledFixtureFinished = true; updateGraphicsJson(); writeReport(); System.exit(complete ? 0 : 2);
    }''', 'capture bridge results/table and require source-derived outcomes')

    method('private static void runScheduledFixtureSetup() throws Exception', r'''private static void runScheduledFixtureSetup() throws Exception {
        File loaded = new File(registryModule.pspfilename);
        if (!sha256(loaded).equalsIgnoreCase(EXPECTED_SHA)) throw new IllegalStateException("loaded original VSH bridge PRX hash mismatch");
        if (registryModule.text_size <= 0xE30 || !ram(registryModule.text_addr, registryModule.text_size))
            throw new IllegalStateException("original VSH bridge text is outside guest RAM");
        if (!RuntimeContext.initialise()) throw new IllegalStateException("pinned Jpcsp RuntimeContext is disabled");
        resolveImports();
        int openEntry = export(OPEN_NID, "sceVshBridge.DB7C3D5A");
        if (openEntry != registryModule.text_addr + PRX_RELATIVE_EXPORT)
            throw new IllegalStateException("DB7C3D5A export is not the owned text+0xE30 entry");
        int closeEntry = openEntry;
        int moduleStart = registryModule.module_start_func;
        if (!registryText(moduleStart)) throw new IllegalStateException("module_start is outside original VSH bridge text");

        blockedPriorThread = Modules.ThreadManForUserModule.getCurrentThread();
        if (blockedPriorThread == null) throw new IllegalStateException("ThreadMan has no loader thread to block");
        int priorThreadId = blockedPriorThread.uid;
        int priorPriority = blockedPriorThread.currentPriority;
        int helperAllocationSize = 0x1000;
        int memoryUid = Modules.SysMemUserForUserModule.sceKernelAllocPartitionMemory(
            jpcsp.HLE.modules.SysMemUserForUser.USER_PARTITION_ID, "VshBridgeFixtureCode",
            jpcsp.HLE.modules.SysMemUserForUser.PSP_SMEM_Low, helperAllocationSize, 0);
        if (memoryUid <= 0) throw new IllegalStateException("public user-partition SysMem allocation failed: " + hex(memoryUid));
        helperMemoryUid = memoryUid;
        helperAddress = Modules.SysMemUserForUserModule.sceKernelGetBlockHeadAddr(memoryUid);
        if (!userRam(helperAddress, helperAllocationSize) || (helperAddress & 3) != 0)
            throw new IllegalStateException("fixture helper block is not aligned PSP user RAM");
        int[] code = makeRtcHelper(helperAddress, moduleStart, openEntry, closeEntry);
        if (code.length * 4 > helperAllocationSize) throw new IllegalStateException("authored helper exceeds SysMem allocation");
        writeWords(helperAddress, code);
        for (int index = 0; index < code.length; ++index) {
            if (Memory.getInstance().read32(helperAddress + index * 4) != code[index])
                throw new IllegalStateException("fixture helper write/readback mismatch at " + hex(helperAddress + index * 4));
        }
        if (Boolean.getBoolean("psprecomp.registry.inject_helper_word_mismatch")) {
            int expected = helperWords.get(Integer.valueOf(helperAddress)).intValue();
            Memory.getInstance().write32(helperAddress, expected ^ 0x00000100);
            callJson.add("{\"case\":\"authored_helper_word_corruption_injected\",\"address\":" + json(hex(helperAddress))
                + ",\"expected\":" + json(hex(expected)) + ",\"actual\":" + json(hex(Memory.getInstance().read32(helperAddress))) + "}");
        }
        RuntimeContext.removeCodeBlocks(helperAddress, code.length * 4);
        helperCodeCacheJson = "{\"api\":\"pinned RuntimeContext.removeCodeBlocks\",\"range_start\":" + json(hex(helperAddress))
            + ",\"range_size\":" + json(hex(code.length * 4)) + ",\"write_readback_verified\":true}";
        helperInstructionPolicyJson = "{\"source\":\"CompilerContext.optimizeSequence\",\"effect\":\"fenced original bridge text and authored helper\"}";
        helperCodeSha256 = helperSha256(code);
        int requestedAttr = 0x00104000;
        int childId = Modules.ThreadManForUserModule.sceKernelCreateThread(
            "vshbridge-reference", helperAddress, 0x10, 0x8000, requestedAttr, 0);
        if (childId <= 0) throw new IllegalStateException("sceKernelCreateThread failed: " + hex(childId));
        fixtureThreadUid = childId;
        int sleepResult = Modules.ThreadManForUserModule.sceKernelSleepThread();
        if (sleepResult != 0 || !blockedPriorThread.isWaiting())
            throw new IllegalStateException("loader thread did not block through sceKernelSleepThread");
        int startResult = Modules.ThreadManForUserModule.sceKernelStartThread(childId, 0, TPointer.NULL);
        if (startResult != 0) throw new IllegalStateException("sceKernelStartThread failed: " + hex(startResult));
        fixtureThread = Modules.ThreadManForUserModule.getCurrentThread();
        int selectedUid = Modules.ThreadManForUserModule.getCurrentThreadID();
        CpuState child = fixtureThread == null ? null : fixtureThread.cpuContext;
        int stack = fixtureThread == null ? 0 : fixtureThread.getStackAddr();
        int stackSize = fixtureThread == null ? 0 : fixtureThread.stackSize;
        boolean childMatches = fixtureThread != null && fixtureThread.uid == childId && selectedUid == childId;
        boolean stackMatches = fixtureThread != null && ram(stack, stackSize) && stackPointerInRange(child._sp, stack, stackSize);
        boolean gpMatches = child != null && child._gp == registryModule.gp_value;
        boolean profileMatches = requestedAttr == 0x00104000 && fixtureThread != null
            && fixtureThread.attr == 0x00105000;
        threadJson = "{\"requested_attr\":" + json(hex(requestedAttr)) + ",\"attr\":"
            + (fixtureThread == null ? "null" : json(hex(fixtureThread.attr))) + ",\"uid\":"
            + (fixtureThread == null ? "null" : json(hex(fixtureThread.uid))) + ",\"current_uid\":" + json(hex(selectedUid))
            + ",\"user_mode\":" + (fixtureThread == null ? "null" : Boolean.toString(fixtureThread.isUserMode()))
            + ",\"gp\":" + (child == null ? "null" : json(hex(child._gp))) + ",\"k1\":"
            + (child == null ? "null" : json(hex(child._k1))) + ",\"sp\":" + (child == null ? "null" : json(hex(child._sp)))
            + ",\"stack_start\":" + json(hex(stack)) + ",\"stack_size\":" + json(hex(stackSize))
            + ",\"prior_thread_uid\":" + json(hex(priorThreadId)) + ",\"prior_priority\":" + priorPriority
            + ",\"start_result\":" + json(hex(startResult)) + ",\"sleep_result\":" + json(hex(sleepResult))
            + ",\"gp_matches_module\":" + gpMatches + ",\"sp_inside_owned_stack\":" + stackMatches
            + ",\"requested_profile_observed\":" + profileMatches
            + ",\"resulting_attr_normalization\":" + json("0x00104000 -> 0x00105000 in pinned HLE ThreadMan") + "}";
        if (!childMatches || !stackMatches || !gpMatches || !profileMatches)
            throw new IllegalStateException("scheduled bridge caller does not match requested UID/stack/GP/attribute guards");
        clockBeforeMicros = Emulator.getClock().microTime();
        clockEvents.add("{\"phase\":\"before_emulator_run\",\"microtime\":" + clockBeforeMicros
            + ",\"current_uid\":" + json(hex(selectedUid)) + "}");
        scheduledStartNanos = System.nanoTime(); scheduledFixtureRunning = true;
        Thread watchdog = new Thread(new Runnable() { @Override public void run() {
            try { Thread.sleep(20000); } catch (InterruptedException ignored) { return; }
            if (!scheduledFixtureFinished) failScheduled("20-second bounded VSH bridge RuntimeThread deadline expired");
        }}, "VshBridge-fixture-watchdog");
        watchdog.setDaemon(true); watchdog.start();
        Emulator.getInstance().RunEmu();
    }''', 'run direct original export calls on a naturally scheduled caller without module_start')

    # Reuse the reviewed import-table decoder, but make the runtime provider boundary exact.
    template = replace_once(template,
        '            if (!("ThreadManForKernel".equals(library) || "SysclibForKernel".equals(library)\n'
        '                    || "SysMemForKernel".equals(library) || "sceSysEventForKernel".equals(library)\n'
        '                    || "sceSuspendForKernel".equals(library) || "InterruptManagerForKernel".equals(library)\n'
        '                    || "KDebugForKernel".equals(library) || "UtilsForKernel".equals(library)\n'
        '                    || "InitForKernel".equals(library) || "sceSyscon_driver".equals(library))) {\n'
        '                throw new IllegalStateException("undeclared RTC dependency library: " + library);\n'
        '            }',
        '            if (library == null || library.length() == 0) throw new IllegalStateException("empty VSH bridge import library");',
        'remove RTC-only import-library allowlist')
    template = replace_once(template,
        '        if (imports.size() != 23) throw new IllegalStateException("expected 23 pinned RTC imports, observed " + imports.size());',
        '        for (int required : new int[] {0xF6427665, 0x3AD58B8C, 0x27E22EC2}) {\n'
        '            boolean found = false; for (ImportCall call : imports.values()) if (call.nid == required) found = true;\n'
        '            if (!found) throw new IllegalStateException("required original-export dependency is absent: " + hex(required));\n'
        '        }', 'require the three observed export imports')
    template = replace_once(template,
        '            HLEModuleFunction function = HLEModuleManager.getInstance().getFunctionFromNID(nid);\n'
        '            if (function == null) {\n'
        '                throw new IllegalStateException("no pinned HLE mapping for RTC dependency " + library + "[" + hex(nid) + "]");\n'
        '            }',
        '            HLEModuleFunction function = HLEModuleManager.getInstance().getFunctionFromNID(nid);\n'
        '            if (function == null) {\n'
        '                int missingFirst = memory.internalRead32(address);\n'
        '                int missingSecond = memory.internalRead32(address + 4);\n'
        '                importJson.add("{\\\"library\\\":" + json(library) + ",\\\"nid\\\":" + json(hex(nid))\n'
        '                    + ",\\\"stub\\\":" + json(hex(address)) + ",\\\"stub_words\\\":[" + json(hex(missingFirst)) + "," + json(hex(missingSecond))\n'
        '                    + "],\\\"resolved\\\":false,\\\"reason\\\":\\\"no pinned mapping; call/fetch remains fenced\\\"}");\n'
        '                continue;\n'
        '            }', 'retain unresolved imports without inventing provider bodies')
    method('public static void providerReturn(int nid, CpuState compiledCpu, int result)', r'''public static void providerReturn(int nid, CpuState compiledCpu, int result) {
        try {
            providerEvent("return", nid, result, compiledCpu);
            if ("rtc-callback".equals(CASE) && nid == 0xF6427665) {
                SceKernelThreadInfo caller = Modules.ThreadManForUserModule.getCurrentThread();
                boolean profileAttr = caller != null && caller.attr == 0x00105000;
                if (caller == null || caller.uid != fixtureThreadUid || !profileAttr || compiledCpu == null
                        || (USER_LEVEL_INPUT != 4 && USER_LEVEL_INPUT != 8))
                    throw new IllegalStateException("GetUserLevel fixture input is outside the scheduled export caller/provider boundary");
                providerJson.add("{\"phase\":\"explicit_get_user_level_fixture_input\",\"nid\":\"0xF6427665\",\"raw_pinned_jpcsp_result\":" + result
                    + ",\"supplied_before_original_branch\":" + USER_LEVEL_INPUT + ",\"caller_uid\":" + json(hex(caller.uid))
                    + ",\"caller_attr\":" + json(hex(caller.attr)) + ",\"caller_user_mode\":" + caller.isUserMode()
                    + ",\"not_original_threadman_permission_qualification\":true}");
                compiledCpu._v0 = USER_LEVEL_INPUT;
                activeProviderResult = USER_LEVEL_INPUT;
            }
        } catch (Throwable failure) { observerHookFailure("providerReturn", activeGuestPc, nid, failure); }
    }''', 'record pinned constant GetUserLevel result and explicit fixture response before the bridge branch')

    template = template.replace('if ("rtc-callback".equals(CASE) && pc == helperAddress) createRtcCallbacksOnScheduledWorker();',
                               'if ("rtc-callback".equals(CASE) && pc == helperAddress) rtcCallbacksCreated = true;')
    template = template.replace('if ("rtc-callback".equals(CASE) && pc == helperAddress && !rtcCallbacksCreated) createRtcCallbacksOnScheduledWorker();',
                               'if ("rtc-callback".equals(CASE) && pc == helperAddress && !rtcCallbacksCreated) rtcCallbacksCreated = true;')
    template = template.replace('if ("rtc-callback".equals(CASE)) rtcOperationMarker(pc);',
                               'if ("rtc-callback".equals(CASE)) { rtcOperationMarker(pc); vshBridgeMarker(pc); }')
    if 'createRtcCallbacksOnScheduledWorker();' in template:
        raise ValueError('RTC callback creation remains reachable in transformed VSH bridge fixture')
    if template.count('vshBridgeMarker(pc)') < 2:
        raise ValueError('Scheduled compiled/interpreted call markers were not both instrumented')

    template = replace_once(template,
        '        if ("rtc-callback".equals(CASE)) { finishRtcScheduledOperation(); return; }',
        '        if ("rtc-callback".equals(CASE)) { finishRtcScheduledOperation(); return; }',
        'preserve the RTC case dispatch to the anchored replacement finalizer')

    # The helper and operation markers are fixture-only instrumentation around original instructions.
    template = insert_before(template, '    private static void finishRtcScheduledOperation()', r'''    private static int USER_LEVEL_INPUT = Integer.getInteger("psprecomp.registry.user_level", 8).intValue();
    private static int bridgeTableBase;
    private static String bridgeInitialTable = "null";
    private static int[] bridgeCallPc = new int[3];
    private static int[] bridgeResumePc = new int[3];
    private static int[] bridgeResultOffset = new int[3];
    private static int[] bridgeArg0Offset = new int[3];
    private static int[] bridgeArg1Offset = new int[3];
    private static String[] bridgeLabels = new String[3];
    private static int bridgeOperationIndex = -1;
    private static boolean bridgeAbisValid = true;
    private static CpuState[] bridgeEntryCpu = new CpuState[3];
    private static int[] bridgeEntryThreadUid = new int[3];
    private static int[] bridgeEntrySp = new int[3];
    private static int[] bridgeEntryGp = new int[3];
    private static int[] bridgeEntryK1 = new int[3];
    private static String[] bridgeEntryCalleeSaved = new String[3];
    private static final List<String> bridgeOperationJson = new ArrayList<String>();
    private static String bridgeTableJson(int[] values) {
        return "[" + json(hex(values[0])) + "," + json(hex(values[1])) + "," + json(hex(values[2])) + "," + json(hex(values[3])) + "]";
    }
    private static int[] bridgeTableWords() {
        Memory memory = Memory.getInstance();
        return new int[] {memory.read32(bridgeTableBase), memory.read32(bridgeTableBase + 4),
            memory.read32(bridgeTableBase + 8), memory.read32(bridgeTableBase + 12)};
    }
    private static void vshBridgeMarker(int pc) {
        if (!scheduledFixtureRunning || !"rtc-callback".equals(CASE)) return;
        for (int i = 0; i < bridgeCallPc.length; ++i) {
            if (pc == bridgeCallPc[i]) {
                if (bridgeOperationIndex != -1) throw new IllegalStateException("nested bridge export marker");
                bridgeOperationIndex = i;
                CpuState entryCpu = RuntimeContext.cpu;
                if (entryCpu == null) throw new IllegalStateException("bridge entry marker has no RuntimeContext CPU");
                bridgeEntryCpu[i] = entryCpu;
                bridgeEntryThreadUid[i] = Modules.ThreadManForUserModule.getCurrentThreadID();
                bridgeEntrySp[i] = entryCpu._sp;
                bridgeEntryGp[i] = entryCpu._gp;
                bridgeEntryK1[i] = entryCpu._k1;
                bridgeEntryCalleeSaved[i] = rtcCalleeSavedJson(entryCpu);
                beginOriginalExport(bridgeLabels[i]);
                bridgeOperationJson.add("{\"case\":\"vshbridge_call_entry\",\"label\":" + json(bridgeLabels[i])
                    + ",\"slot\":" + json(hex(Memory.getInstance().read32(RuntimeContext.cpu._sp + bridgeArg0Offset[i])))
                    + ",\"callback_id\":" + json(hex(Memory.getInstance().read32(RuntimeContext.cpu._sp + bridgeArg1Offset[i])))
                    + ",\"table_before\":" + bridgeTableJson(bridgeTableWords())
                    + ",\"thread_uid\":" + json(hex(bridgeEntryThreadUid[i])) + ",\"cpu_before\":" + cpuStateJson(entryCpu)
                    + ",\"gp_before\":" + json(hex(bridgeEntryGp[i])) + ",\"sp_before\":" + json(hex(bridgeEntrySp[i]))
                    + ",\"k1_before\":" + json(hex(bridgeEntryK1[i])) + ",\"ra_before\":" + json(hex(entryCpu._ra))
                    + ",\"callee_saved_before\":" + bridgeEntryCalleeSaved[i] + "}");
                return;
            }
            if (pc == bridgeResumePc[i]) {
                if (bridgeOperationIndex != i) throw new IllegalStateException("bridge export returned through a mismatched helper continuation");
                finishOriginalExport(bridgeLabels[i]);
                CpuState cpu = RuntimeContext.cpu;
                int sp = cpu == null ? 0 : cpu._sp;
                int result = cpu == null ? helperNoResult : cpu._v0;
                boolean sameCpu = cpu != null && cpu == bridgeEntryCpu[i];
                boolean sameThread = Modules.ThreadManForUserModule.getCurrentThreadID() == bridgeEntryThreadUid[i];
                boolean spPreserved = cpu != null && cpu._sp == bridgeEntrySp[i];
                boolean gpPreserved = cpu != null && cpu._gp == bridgeEntryGp[i];
                boolean k1Preserved = cpu != null && cpu._k1 == bridgeEntryK1[i];
                boolean raContinuation = cpu != null && cpu._ra == bridgeResumePc[i];
                String calleeAfter = rtcCalleeSavedJson(cpu);
                boolean calleeSavedPreserved = bridgeEntryCalleeSaved[i] != null && bridgeEntryCalleeSaved[i].equals(calleeAfter);
                boolean abiValid = sameCpu && sameThread && spPreserved && gpPreserved && k1Preserved
                    && raContinuation && calleeSavedPreserved;
                bridgeAbisValid &= abiValid;
                bridgeOperationJson.add("{\"case\":\"vshbridge_call_return\",\"label\":" + json(bridgeLabels[i])
                    + ",\"slot\":" + json(hex(Memory.getInstance().read32(sp + bridgeArg0Offset[i])))
                    + ",\"callback_id\":" + json(hex(Memory.getInstance().read32(sp + bridgeArg1Offset[i])))
                    + ",\"result\":" + json(hex(result)) + ",\"table_after\":" + bridgeTableJson(bridgeTableWords())
                    + ",\"cpu_after\":" + cpuStateJson(cpu) + ",\"current_thread_uid\":"
                    + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID()))
                    + ",\"continuation_expected\":" + json(hex(bridgeResumePc[i]))
                    + ",\"continuation_actual_ra\":" + (cpu == null ? "null" : json(hex(cpu._ra)))
                    + ",\"same_cpu_object\":" + sameCpu + ",\"same_thread_uid\":" + sameThread
                    + ",\"sp_preserved\":" + spPreserved + ",\"gp_preserved\":" + gpPreserved
                    + ",\"k1_preserved\":" + k1Preserved + ",\"ra_continuation_matched\":" + raContinuation
                    + ",\"callee_saved_before\":" + json(bridgeEntryCalleeSaved[i])
                    + ",\"callee_saved_after\":" + calleeAfter + ",\"callee_saved_preserved\":" + calleeSavedPreserved + "}");
                if (!abiValid) failScheduled("original VSH bridge export did not preserve the caller CPU/thread ABI at " + bridgeLabels[i]);
                bridgeOperationIndex = -1;
                return;
            }
        }
    }

''')
    template = replace_once(template,
        '            + ",\\\"method_invoked\\\":false,\\\"provider_enter_event_emitted\\\":false,\\\"reason\\\":" + json(reason) + "}");',
        '            + ",\\\"bridge_table_at_rejection\\\":" + (bridgeTableBase == 0 ? "null" : bridgeTableJson(bridgeTableWords()))'
        ' + ",\\\"method_invoked\\\":false,\\\"provider_enter_event_emitted\\\":false,\\\"reason\\\":" + json(reason) + "}");',
        'record the actual VSH table at provider-policy rejection')
    template = replace_once(template,
        '        failScheduled(reason);\n        throw new IllegalStateException(reason);',
        '        callJson.addAll(bridgeOperationJson);\n'
        '        failScheduled(reason);\n        throw new IllegalStateException(reason);',
        'serialize the in-flight bridge entry witness before provider rejection')
    template = replace_once(template,
        'private static final int CLOSE_NID = 0x6A676D2D;',
        'private static final int CLOSE_NID = 0xDB7C3D5A;', 'VSH bridge export NID')
    template = replace_once(template,
        'private static final int OPEN_NID = 0xFB3B18CD;',
        'private static final int OPEN_NID = 0xDB7C3D5A;', 'VSH bridge export NID selector')
    method('private static String rtcObservedRamWindow()', r'''private static String rtcObservedRamWindow() {
        int address = rtcObservedWindowAddress();
        int length = 16;
        return "{\"scope\":\"four table words inside hash-pinned VSH bridge PT_LOAD1\",\"address\":"
            + json(hex(address)) + ",\"length\":" + length + ",\"bytes_hex\":" + json(rtcBytes(address, length)) + "}";
    }''', 'limit RAM witness to the four observed slots')
    template = template.replace('hash-pinned RTC PRX PT_LOAD1 data/BSS segment',
                                'hash-pinned VSH bridge PRX PT_LOAD1 data/BSS segment')
    template = template.replace('long and module_start/Open/Close', 'long and bridge export')
    template = template.replace('if (openEntry != registryModule.text_addr + PRX_RELATIVE_EXPORT)',
                                'if (openEntry != registryModule.text_addr + 0xE30)')

    # Keep the pinned overlay class name while identifying this generated experiment honestly.
    template = template.replace('psprecomp.rtc.callback-reference.v1', 'psprecomp.vshbridge.original-export-reference.v1')
    template = template.replace('original-rtc-prx-on-pinned-jpcsp-runtime-thread+exact-hle-import-dependencies',
                                'original-vshbridge-prx-export-on-pinned-jpcsp-runtime-thread+declared-hle-import-dependencies')
    template = template.replace('Original RTC PRX instructions with pinned HLE dependencies; not original ThreadMan, LLE firmware boot or PSP hardware qualification',
                                'Original VSH bridge PRX instructions with pinned HLE dependencies and explicit GetUserLevel input; not original ThreadMan permission qualification or PSP hardware')
    template = template.replace('tested_rtc_hle_policy', 'tested_vshbridge_hle_policy')
    template = template.replace('Register/Unregister HLE NIDs are forbidden; only original loaded RTC PRX export addresses may execute',
                                'No tested HLE bridge exists; only the hash-pinned loaded VSH bridge PRX export at text+0xE30 may execute')
    template = template.replace('rtc_calls', 'bridge_calls').replace('rtc_operations', 'bridge_operations')
    changes += ['exact import allowlist and count updated', 'two-argument helper and entry/return markers installed',
                'explicit GetUserLevel fixture input recorded at provider return', 'report schema and qualification labels changed']
    if user_level not in (4, 8):
        raise ValueError('The only recorded GetUserLevel fixture inputs are 4 and 8')
    return template, changes


def verify_prx(path: Path) -> dict:
    image = path.read_bytes()
    if digest(path).lower() != PRX_SHA256 or len(image) != 29612:
        raise ValueError('Owned vshbridge.prx hash/length changed')
    if image[:6] != b'\x7fELF\x01\x01':
        raise ValueError('Owned bridge image is not little-endian ELF32')
    phoff = struct.unpack_from('<I', image, 28)[0]
    phentsize, phnum = struct.unpack_from('<HH', image, 42)
    if phentsize != 32 or phnum > 32 or phoff + phentsize * phnum > len(image):
        raise ValueError('Owned bridge ELF program-header bounds are invalid')
    loads = []
    for index in range(phnum):
        values = struct.unpack_from('<IIIIIIII', image, phoff + index * phentsize)
        if values[0] == 1:
            p_type, offset, vaddr, paddr, filesz, memsz, flags, align = values
            if offset + filesz > len(image) or filesz > memsz:
                raise ValueError(f'PT_LOAD[{index}] has invalid file/memory bounds')
            loads.append({'index': index, 'offset': offset, 'vaddr': vaddr, 'paddr': paddr,
                          'filesz': filesz, 'memsz': memsz, 'flags': flags, 'align': align})
    expected = [
        {'index': 0, 'offset': 0xA0, 'vaddr': 0, 'paddr': 0x80005DB0, 'filesz': 0x6AA8, 'memsz': 0x6AA8, 'flags': 5, 'align': 0x10},
        {'index': 1, 'offset': 0x6B50, 'vaddr': 0x6AB0, 'paddr': 0, 'filesz': 0x44, 'memsz': 0x60, 'flags': 6, 'align': 0x10},
    ]
    if loads != expected:
        raise ValueError(f'Owned bridge PT_LOAD headers changed: {loads!r}')
    if not (loads[0]['vaddr'] <= PRX_RELATIVE_EXPORT < loads[0]['vaddr'] + loads[0]['memsz']):
        raise ValueError('DB7C3D5A target offset is outside the owned executable PT_LOAD')
    return {'sha256': digest(path), 'bytes': len(image), 'pt_loads': loads,
            'export': {'nid': '0xDB7C3D5A', 'relative_text_offset': '0xE30', 'file_offset': '0xED0'}}


def verify_get_user_level(source: Path) -> str:
    path = source / 'src/jpcsp/HLE/modules/ThreadManForUser.java'
    if digest(path).lower() != THREADMAN_SHA256:
        raise ValueError('Pinned ThreadManForUser source changed')
    text = path.read_text(encoding='utf-8')
    pattern = re.compile(r'@HLEFunction\(nid\s*=\s*0xF6427665[^)]*\)\s*public\s+int\s+sceKernelGetUserLevel\(\)\s*\{\s*return\s+4\s*;\s*\}', re.S)
    if not pattern.search(text):
        raise ValueError('Pinned Jpcsp GetUserLevel no longer has the reviewed constant-4 body')
    return digest(path)


def run(args: argparse.Namespace) -> tuple[dict, int]:
    out = args.output
    out.mkdir(parents=True, exist_ok=False)
    OUTPUTS_CREATED_BY_THIS_RUN.add(out)
    for name in ('tmp', 'appdata', 'localappdata', 'home', 'xdg-cache', 'python-cache'):
        (out / name).mkdir()
    env = os.environ.copy()
    for key, name in {'TEMP': 'tmp', 'TMP': 'tmp', 'TMPDIR': 'tmp', 'APPDATA': 'appdata',
                      'LOCALAPPDATA': 'localappdata', 'USERPROFILE': 'home', 'HOME': 'home',
                      'XDG_CACHE_HOME': 'xdg-cache', 'PYTHONPYCACHEPREFIX': 'python-cache'}.items():
        env[key] = str(out / name)
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    env['__GL_SHADER_DISK_CACHE'] = '0'
    env['MESA_SHADER_CACHE_DISABLE'] = 'true'

    repo = Path(__file__).resolve().parents[3]
    helper_path = repo / 'tools/pspref/registry/run_subsystem_reference.py'
    template_path = repo / 'tools/pspref/rtc/RegistryContractReference.java'
    rtc_runner_path = repo / 'tools/pspref/rtc/run_callback_reference.py'
    if digest(helper_path).lower() != BUILD_HELPER_SHA256:
        raise ValueError('Pinned generic scheduled-PRX build helper changed')
    if digest(template_path).lower() != TEMPLATE_SHA256:
        raise ValueError('Pinned scheduled Java fixture template changed')
    rtc_runner = load_local_module('pspref_vshbridge_rtc_constants', rtc_runner_path)
    helper = load_local_module('pspref_vshbridge_build_helper', helper_path)
    common = types.SimpleNamespace(JAR_SHA256=JAR_SHA256, BASE_SOURCES=BASE_SOURCES)
    source, inputs, manifest = helper.verify_reference(args.reference_root, common)
    if manifest.get('source_revision') != REFERENCE_REVISION:
        raise ValueError('Pinned Jpcsp revision changed')
    user_level = 8
    threadman_sha = verify_get_user_level(source)
    prx_input = inputs / 'flash0-decrypted' / 'kd' / 'vshbridge.prx'
    prx = verify_prx(prx_input)
    flash1_input = inputs / 'hardware-660me-flash1-02' / 'flash1'
    if not flash1_input.is_dir():
        raise ValueError('Pinned private flash1 input is absent')

    fixture_source, transformation = transform_fixture(template_path.read_text(encoding='utf-8'), user_level)
    staged_source = out / 'generated' / 'RegistrySubsystemReference.java'
    write_text(staged_source, fixture_source)
    receipt = {
        'schema': 'psprecomp.vshbridge.original-export-reference-receipt.v1',
        'status': 'building', 'mode': 'deny-suspend-dispatch' if args.deny_suspend_dispatch else
                  'inject-helper-word-mismatch' if args.inject_helper_word_mismatch else 'positive',
        'command': sys.argv, 'output': str(out), 'reference_root': str(args.reference_root),
        'runner_sha256': digest(Path(__file__)),
        'source_revision': manifest['source_revision'], 'base_jar_sha256': digest(source / 'bin/jpcsp.jar'),
        'build_helper_sha256': digest(helper_path), 'build_helper_identity_required': BUILD_HELPER_SHA256,
        'template_path': str(template_path), 'template_sha256': digest(template_path),
        'generated_fixture_path': str(staged_source), 'generated_fixture_sha256': digest(staged_source),
        'fixture_transformations': transformation, 'rtc_runner_sha256': digest(rtc_runner_path),
        'original_prx_path': str(prx_input), 'original_prx': prx,
        'caller_profile': 'vsh-created-worker',
        'requested_thread_attribute': '0x00104000',
        'get_user_level_dependency': {'nid': '0xF6427665', 'provider': 'ThreadManForUser.sceKernelGetUserLevel',
            'pinned_source_sha256': threadman_sha, 'pinned_jpcsp_method_result': 4,
            'explicit_fixture_input_before_original_branch': user_level,
            'attribute_derived_or_original_threadman_claim': False},
        'dispatch_dependencies': [{'nid': f'0x{SUSPEND_DISPATCH_NID:08X}', 'provider': 'ThreadManForUser.sceKernelSuspendDispatchThread'},
                                  {'nid': f'0x{RESUME_DISPATCH_NID:08X}', 'provider': 'ThreadManForUser.sceKernelResumeDispatchThread'}],
        'callback_id_0x122_is_opaque_input': True, 'callback_identity_qualified': False,
        'module_start_invoked': False, 'initial_table_must_be_loader_zeroed': True,
        'timeout_seconds': args.seconds, 'audio_muted': True, 'cpu_only': True,
        'renderer_initialization_forbidden': True, 'gpu_or_hardware_execution': False,
    }
    write_json(out / 'launch.json', receipt)

    work = out / 'work'
    work.mkdir()
    if (work / 'Compiler.xml').exists():
        raise ValueError('Compiler.xml must remain absent')
    flash1_before = helper.file_identities(flash1_input)
    flash1 = work / 'flash1'
    shutil.copytree(flash1_input, flash1)
    if helper.file_identities(flash1) != flash1_before:
        raise ValueError('Staged flash1 differs from pinned private input')
    for name in ('flash0', 'flash2', 'ms0'):
        (work / name).mkdir()
    staged_prx = work / 'vshbridge.prx'
    shutil.copyfile(prx_input, staged_prx)
    settings = work / 'Settings.properties'
    helper.write(settings, 'emu.model=0\nemu.compiler=1\nemu.language=en_US\n'
                 'emu.mutesound=1\ngui.fullscreen=0\ngui.openLogwindow=0\ngui.saveWindowPos=0\n')
    log_settings = work / 'LogSettings.xml'
    helper.write(log_settings, '<?xml version="1.0"?>\n'
                 '<!DOCTYPE log4j:configuration SYSTEM "log4j.dtd">\n'
                 '<log4j:configuration xmlns:log4j="http://jakarta.apache.org/log4j/">'
                 '<root><level value="off"/></root></log4j:configuration>\n')
    if digest(staged_prx).lower() != PRX_SHA256:
        raise ValueError('Staged VSH bridge input differs from owned PRX')

    classes, cp, overlay_provenance = helper.build(
        source, out, fixture_source, common, args.jdk, env)
    receipt.update({'compiled_fixture_sha256': digest(out / 'src/jpcsp/trace/RegistrySubsystemReference.java'),
                    'overlays': overlay_provenance, 'flash1_source_files': flash1_before,
                    'native_code_sequences': {'Compiler.xml_absent_before': True,
                                              'whole_block_native_substitutions': False},
                    'environment': {key: env.get(key) for key in
                                    ('TEMP', 'TMP', 'TMPDIR', 'LOCALAPPDATA', 'APPDATA', 'USERPROFILE',
                                     'HOME', 'PYTHONPYCACHEPREFIX')},
                    'staged_prx_sha256': digest(staged_prx)})
    report_path = out / 'reference.json'
    command = helper.java_base(args.jdk, source, classes, cp, out, out / 'tmp')
    command += ['-Dpsprecomp.registry.output=' + str(report_path), '-Dpsprecomp.registry.sha256=' + PRX_SHA256,
                '-Dpsprecomp.registry.mode=scheduled', '-Dpsprecomp.registry.case=rtc-callback',
                '-Dpsprecomp.registry.caller_profile=vsh-created-worker',
                '-Dpsprecomp.registry.trace_limit=1000000', '-Dpsprecomp.registry.user_level=' + str(user_level)]
    if args.deny_suspend_dispatch:
        command.append(f'-Dpsprecomp.registry.deny_nid=0x{SUSPEND_DISPATCH_NID:08X}')
    if args.inject_helper_word_mismatch:
        command.append('-Dpsprecomp.registry.inject_helper_word_mismatch=true')
    command += ['jpcsp.MainGUI', '--flash0', str(work / 'flash0'), '--flash1', str(flash1),
                '--flash2', str(work / 'flash2'), '--ms0', str(work / 'ms0'),
                '--logsettings', str(log_settings), '--settingsFileName', str(settings),
                '--loadfile', str(staged_prx)]
    receipt['command'] = command
    receipt['timeout_seconds'] = args.seconds
    write_json(out / 'launch.json', receipt)
    started = time.monotonic()
    timed_out = False
    with (out / 'process.stdout').open('wb') as stdout, (out / 'process.stderr').open('wb') as stderr:
        child = subprocess.Popen(command, cwd=work, env=env, stdout=stdout, stderr=stderr,
                                 creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        try:
            java_code = child.wait(timeout=args.seconds)
        except subprocess.TimeoutExpired:
            child.terminate()
            java_code = child.wait(timeout=5)
            timed_out = True
    receipt['elapsed_seconds'] = round(time.monotonic() - started, 3)
    receipt['java_return_code'] = java_code
    receipt['timed_out'] = timed_out
    receipt['process_stdout_sha256'] = digest(out / 'process.stdout')
    receipt['process_stderr_sha256'] = digest(out / 'process.stderr')
    receipt['owned_flash1_unchanged'] = helper.file_identities(flash1_input) == flash1_before
    receipt['compiler_xml_absent_after'] = not (work / 'Compiler.xml').exists()
    observed = json.loads(report_path.read_bytes()) if report_path.is_file() else None
    if observed is not None:
        receipt['reference_sha256'] = digest(report_path)
        receipt['reference_status'] = observed.get('status')
        receipt['reference_error'] = observed.get('error')
        receipt['module'] = observed.get('module')
        receipt['scheduled_thread'] = observed.get('scheduled_thread')
        receipt['imports'] = observed.get('imports')
        receipt['provider_calls'] = observed.get('provider_calls')
        receipt['bridge_calls'] = observed.get('bridge_calls')
        receipt['original_export_traces'] = observed.get('original_export_traces')
        receipt['graphics'] = observed.get('graphics')

    if args.deny_suspend_dispatch:
        rejected = observed is not None and observed.get('status') == 'error'
        providers = (observed or {}).get('provider_calls') or []
        provider_rejections = [x for x in providers
                               if x.get('phase') == 'rtc_provider_rejected_before_invocation'
                               and x.get('library') == 'ThreadManForKernel'
                               and x.get('method') == 'sceKernelSuspendDispatchThread'
                               and x.get('nid') == f'0x{SUSPEND_DISPATCH_NID:08x}'
                               and x.get('method_invoked') is False]
        inputs_before_rejection = bool(provider_rejections and any(
            provider.get('phase') == 'explicit_get_user_level_fixture_input'
            for provider in providers[:providers.index(provider_rejections[0])]))
        entry_events = [x for x in (observed or {}).get('bridge_calls', [])
                        if x.get('case') == 'vshbridge_call_entry'
                        and x.get('label') == 'original.sceVshBridge.DB7C3D5A.slot1_callback_0x122']
        table_at_rejection = provider_rejections[0].get('bridge_table_at_rejection') if provider_rejections else None
        table_unchanged = bool(entry_events and table_at_rejection == entry_events[0].get('table_before'))
        expected_error = ('RTC exact provider policy rejected before method invocation for '
                          'ThreadManForKernel[0x3ad58b8c] sceKernelSuspendDispatchThread')
        negative_ok = (rejected and (observed or {}).get('error') == expected_error
                       and len(provider_rejections) == 1 and inputs_before_rejection and table_unchanged
                       and java_code == 2 and not timed_out)
    elif args.inject_helper_word_mismatch:
        rejected = observed is not None and observed.get('status') == 'error'
        bridge_events = (observed or {}).get('bridge_calls', [])
        injected = [x for x in bridge_events if x.get('case') == 'authored_helper_word_corruption_injected']
        rejected_events = [x for x in bridge_events if x.get('case') == 'scheduled_fixture_rejected']
        provider_events = (observed or {}).get('provider_calls') or []
        expected_error_prefix = 'fixture MIPS helper differs from its hash-bound instruction at '
        helper_mismatch = (len(injected) == 1 and injected[0].get('expected') != injected[0].get('actual')
                           and len(rejected_events) == 1
                           and rejected_events[0].get('reason') == (observed or {}).get('error')
                           and (observed or {}).get('error', '').startswith(expected_error_prefix))
        negative_ok = (rejected and helper_mismatch and java_code == 2 and not timed_out
                       and not (observed or {}).get('original_export_traces') and not provider_events)
    else:
        calls = [x for x in (observed or {}).get('bridge_calls', []) if x.get('case') == 'vshbridge_call_return']
        traces = (observed or {}).get('original_export_traces', [])
        providers = (observed or {}).get('provider_calls', [])
        user_inputs = [x for x in providers if x.get('phase') == 'explicit_get_user_level_fixture_input']
        expected = ['0x00000000', '0x80000102', '0x80000020']
        negative_ok = False
        positive_ok = bool(observed is not None and observed.get('status') == 'complete' and java_code == 0
                           and not timed_out and len(calls) == 3 and len(traces) == 3
                           and [x.get('result') for x in calls] == expected
                           and len(user_inputs) == 3 and all(x.get('raw_pinned_jpcsp_result') == 4
                               and x.get('supplied_before_original_branch') == user_level for x in user_inputs)
                           and observed.get('scheduled_thread', {}).get('requested_profile_observed') is True
                           and observed.get('scheduled_thread', {}).get('attr') == '0x00105000'
                           and observed.get('graphics', {}).get('rejected_calls') == 0)
        negative_ok = positive_ok
    accepted = bool(negative_ok and receipt['owned_flash1_unchanged'] and receipt['compiler_xml_absent_after'])
    receipt['report_contents_matched'] = negative_ok
    receipt['cli_accepted'] = accepted
    receipt['contract_matched'] = accepted and not args.deny_suspend_dispatch and not args.inject_helper_word_mismatch
    receipt['expected_negative_matched'] = accepted if (args.deny_suspend_dispatch or args.inject_helper_word_mismatch) else None
    receipt['status'] = 'complete' if accepted else 'error'
    if not accepted:
        receipt['error'] = ('bounded process timed out' if timed_out else
                            'original bridge report failed a bounded acceptance condition')
    write_json(out / 'receipt.json', receipt)
    return receipt, 0 if accepted else 2


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        receipt, code = run(args)
    except Exception as failure:
        receipt = {'schema': 'psprecomp.vshbridge.original-export-reference-receipt.v1',
                   'status': 'error', 'error': f'{type(failure).__name__}: {failure}',
                   'output': str(args.output), 'command': sys.argv}
        if args.output in OUTPUTS_CREATED_BY_THIS_RUN and args.output.is_dir():
            try:
                write_json(args.output / 'receipt.json', receipt)
            except Exception as receipt_failure:
                print(f'Could not preserve failure receipt: {receipt_failure}', file=sys.stderr)
        print(json.dumps(receipt, indent=2), file=sys.stderr)
        return 2
    print(json.dumps({'status': receipt.get('status'), 'cli_accepted': receipt.get('cli_accepted'),
                      'contract_matched': receipt.get('contract_matched'),
                      'expected_negative_matched': receipt.get('expected_negative_matched'),
                      'elapsed_seconds': receipt.get('elapsed_seconds'), 'reference_sha256': receipt.get('reference_sha256'),
                      'output': str(args.output)}, indent=2))
    return code


if __name__ == '__main__':
    raise SystemExit(main())
