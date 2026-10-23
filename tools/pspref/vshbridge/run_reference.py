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
POWER_PRX_SHA256 = 'c36d6c1cfdef309d1062fcc0d9a9d3dd570a17c5ff658efbdbf0d9872c615d2b'
TEMPLATE_SHA256 = '4a5eb2ed0349f4ada2f9257628b37673092a1af383b21ef44dcec1b453a787a9'
BUILD_HELPER_SHA256 = '131efabcc239ce0376453c5840625c9dc32c0ba343a443e02749a9eb408f80a7'
THREADMAN_SHA256 = 'e2106abd57d904f07391494e28d8ea405966e12eb34911a129d08fd0f6594e4c'
PRX_RELATIVE_EXPORT = 0xE30
EXPORT_NID = 0xDB7C3D5A
POWER_EXPORT_NID = 0xBA566CD0
POWER_EXPORT_RELATIVE_VADDR = 0x2E0C
POWER_IMPORT_RELATIVE_VADDR = 0x5960
POWER_GLOBAL_STORE_OFFSET = 0x298
POWER_EXPORT_WORDS = (0x3C030000, 0x00001021, 0x03E00008, 0xAC640298)
POWER_BRIDGE_RELATIVE_VADDR = 0x1790
POWER_BRIDGE_FILE_OFFSET = 0x1830
POWER_BRIDGE_WORDS = (
    0x27BDFFF0, 0xAFB10004, 0xAFB00000, 0xAFBF0008,
    0x0C001566, 0x00808021, 0x28430004, 0x03608821,
    0x14600009, 0x02002021, 0x0C001658, 0x001BDAC0,
    0x0220D821, 0x8FBF0008, 0x8FB10004, 0x8FB00000,
    0x03E00008, 0x27BD0010, 0x0000000D, 0x3C038000,
    0x080005F1, 0x34620023,
)
POWER_PT_LOADS = [
    {'index': 0, 'offset': 0xA0, 'vaddr': 0, 'paddr': 0x8000654C,
     'filesz': 0x7004, 'memsz': 0x7004, 'flags': 5, 'align': 0x10},
    {'index': 1, 'offset': 0x70C0, 'vaddr': 0x7040, 'paddr': 0,
     'filesz': 0x40, 'memsz': 0x5650, 'flags': 6, 'align': 0x40},
]
GET_USER_LEVEL_NID = 0xF6427665
SUSPEND_DISPATCH_NID = 0x3AD58B8C
RESUME_DISPATCH_NID = 0x27E22EC2
JDK_DEFAULT = Path(r'C:\Program Files\Eclipse Adoptium\jdk-17.0.19.10-hotspot')
BASE_SOURCES = {
    'src/jpcsp/Processor.java': 'ea9982f17681ed6f95173a76a8769c1a0ff784d7417dbd2d34d2b7a46823184e',
    'src/jpcsp/MainGUI.java': '99581864b3460c7b5d78370c64b176cf4dc26c004901bf653f4866f2b63bc0de',
}
POWER_SOURCE_PINS = {
    'src/jpcsp/Loader.java': '581935e0528aaf555605ee406465356b68a81cfaef0fa4d6f4da454edfb919db',
    'src/jpcsp/HLE/modules/ModuleMgrForUser.java': 'c2e4fec9ba0c0c8dd027a0892f56351e3cc0ee02252a1773873aebe246c7f3c0',
    'src/jpcsp/format/Elf32StubHeader.java': '8c6c74cd41d1743ca301d96c52bee53b40ce26d94e663f42967897dd158eee69',
    'src/jpcsp/HLE/kernel/managers/ModuleManager.java': 'b346cd4acf6536c4ca74e3a3aed73298175bb8c72eeb100b6e3b4c3f0c2cf2f9',
    'src/jpcsp/NIDMapper.java': 'ad84f5660a03d2177f681f1e8350443926471511b74e617923aa2f540d923798',
    'src/jpcsp/HLE/modules/scePower.java': '51bf5b2a2e053bc4cabe5362e9cfd9ebccea2611b26bd6cb962ff62875d2e87b',
    'src/jpcsp/HLE/modules/sceVshBridge.java': 'fd25f89ec8bace6b9988fefaef9a402ed3254b652adede588a618eb71b55b4b1',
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
    parser.add_argument('--family', choices=('registration', 'power-wakeup'), default='registration',
                        help='Select the frozen DB7 registration family or the bounded C949->Power wakeup family.')
    negative = parser.add_mutually_exclusive_group()
    negative.add_argument('--deny-suspend-dispatch', action='store_true',
                          help='Reject the exact SuspendDispatch provider before its body runs.')
    negative.add_argument('--inject-helper-word-mismatch', action='store_true',
                          help='Corrupt the authored helper word and require a pre-execution rejection.')
    negative.add_argument('--inject-power-target-mismatch', action='store_true',
                          help='Reject a corrupted bridge import target before any original export executes.')
    args = parser.parse_args(argv)
    if not 1 <= args.seconds <= 30:
        parser.error('--seconds must be between 1 and 30')
    if args.inject_power_target_mismatch and args.family != 'power-wakeup':
        parser.error('--inject-power-target-mismatch requires --family power-wakeup')
    if args.deny_suspend_dispatch and args.family != 'registration':
        parser.error('--deny-suspend-dispatch is specific to the registration family')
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


def transform_power_fixture(template: str, user_level: int, target_mismatch: bool) -> tuple[str, list[str]]:
    """Derive the bounded C949 -> original Power-export case from the frozen scheduled fixture."""
    generated, changes = transform_fixture(template, user_level)
    generated = generated.replace('rtc-callback', 'power-wakeup')

    def method(signature: str, body: str, label: str) -> None:
        nonlocal generated
        generated = replace_method(generated, signature, body)
        changes.append(label)

    method('private static int rtcObservedWindowAddress()', r'''private static int rtcObservedWindowAddress() {
        return 0;
    }''', 'remove the unrelated DB7 table precondition for the C949 profile')

    method('private static boolean registryText(int address)', r'''private static boolean registryText(int address) {
        long pc = address & 0x1FFFFFFFL;
        long bridgeStart = registryModule.text_addr & 0x1FFFFFFFL;
        long bridgeEnd = bridgeStart + (registryModule.text_size & 0xFFFFFFFFL);
        if (pc >= bridgeStart && pc < bridgeEnd) return true;
        return powerEntry != 0 && pc >= (powerEntry & 0x1FFFFFFFL)
            && pc < ((powerEntry + 16) & 0x1FFFFFFFL);
    }''', 'fence original bridge text and exactly the four owned Power instructions')

    method('private static int[] makeRtcHelper(int address, int moduleStart, int registerEntry, int unregisterEntry)', r'''private static int[] makeRtcHelper(int address, int ignoredModuleStart, int bridgeEntry, int ignoredEntry) {
        final int frame = 0x40;
        helperFrameSize = frame;
        helperNoResult = 0xDEADBEEF;
        helperTerminalPc = -1;
        powerHelperCallPc = powerHelperResumePc = -1;
        powerHelperResultOffset = 0x14;
        List<Integer> words = new ArrayList<Integer>();
        emit(words, mipsI(9, 29, 29, -frame));
        emit(words, mipsI(43, 29, 31, frame - 4));
        emit(words, mipsI(43, 29, 28, frame - 8));
        emitAddress(words, 8, helperNoResult);
        emit(words, mipsI(43, 29, 8, powerHelperResultOffset));
        emit(words, mipsI(9, 0, 4, 0x28));
        emit(words, mipsI(9, 0, 5, 0));
        emit(words, mipsI(9, 0, 6, 0));
        emit(words, mipsI(9, 0, 7, 0));
        emit(words, mipsI(43, 29, 0, 0x10));
        emitAddress(words, 25, bridgeEntry);
        powerHelperCallPc = address + words.size() * 4;
        emit(words, mipsR(25, 0, 31, 0, 9));
        emit(words, 0);
        powerHelperResumePc = address + words.size() * 4;
        emit(words, mipsI(43, 29, 2, powerHelperResultOffset));
        emit(words, mipsI(35, 29, 28, frame - 8));
        emit(words, mipsI(35, 29, 31, frame - 4));
        emit(words, mipsI(9, 29, 29, frame));
        helperTerminalPc = address + words.size() * 4;
        emit(words, (2 << 26) | ((helperTerminalPc >>> 2) & 0x03FFFFFF));
        emit(words, 0);
        helperSize = words.size() * 4;
        helperWords.clear();
        int[] result = new int[words.size()];
        for (int i = 0; i < words.size(); ++i) {
            result[i] = words.get(i);
            helperWords.put(Integer.valueOf(address + i * 4), Integer.valueOf(result[i]));
        }
        return result;
    }''', 'author a five-slot-observation caller with exact arguments and the real loaded C949 entry')

    method('private static int export(int nid, String name)', r'''private static int export(int nid, String name) {
        Memory memory = Memory.getInstance();
        long end = (registryModule.ent_top & 0xFFFFFFFFL) + (registryModule.ent_size & 0xFFFFFFFFL);
        if (!ram(registryModule.ent_top, registryModule.ent_size) || registryModule.ent_size <= 0 || end > 0x0A000000L)
            throw new IllegalStateException("original VSH bridge export table is outside guest RAM");
        int headerAddress = registryModule.ent_top;
        int address = 0;
        String library = null;
        while ((headerAddress & 0xFFFFFFFFL) < end) {
            Elf32EntHeader header = new Elf32EntHeader(memory, headerAddress);
            int size = header.getSize() > 4 ? header.getSize() * 4 : Elf32EntHeader.sizeof();
            if (size <= 0 || (headerAddress & 0xFFFFFFFFL) + size > end) throw new IllegalStateException("invalid VSH bridge export header");
            String currentLibrary = Memory.isAddressGood(header.getOffsetModuleName())
                ? Utilities.readStringNZ(header.getOffsetModuleName(), 64) : registryModule.modname;
            int functions = header.getFunctionCount(), variables = header.getVariableCount();
            int nids = header.getOffsetResident();
            int addresses = nids + (functions + variables) * 4;
            if (functions < 0 || variables < 0 || functions + variables > 8192
                    || !ram(nids, (functions + variables) * 4) || !ram(addresses, functions * 4))
                throw new IllegalStateException("invalid VSH bridge export NID/address table");
            for (int i = 0; i < functions; ++i) if (memory.read32(nids + i * 4) == nid) {
                address = memory.read32(addresses + i * 4); library = currentLibrary; break;
            }
            if (address != 0) break;
            headerAddress += size;
        }
        if (address == 0 || !registryText(address) || Managers.modules.getModuleByAddress(address) != registryModule)
            throw new IllegalStateException("original VSH bridge C949 export missing or outside its loaded owner");
        if (address != registryModule.text_addr + 0x1790 || !"sceVshBridge".equals(library))
            throw new IllegalStateException("C949 export identity/offset/library changed: " + hex(address) + " " + library);
        exportLibraryByNid.put(Integer.valueOf(nid), library);
        exportJson.add("{\"name\":" + json(name) + ",\"library\":" + json(library)
            + ",\"nid\":" + json(hex(nid)) + ",\"address\":" + json(hex(address))
            + ",\"owner\":" + json(registryModule.modname) + "}");
        return address;
    }''', 'resolve the actual C949 export by owner, library, NID, and loaded address')

    method('private static void runScheduledFixtureSetup() throws Exception', r'''private static void runScheduledFixtureSetup() throws Exception {
        File loaded = new File(registryModule.pspfilename);
        if (!sha256(loaded).equalsIgnoreCase(EXPECTED_SHA)) throw new IllegalStateException("loaded VSH bridge PRX hash mismatch");
        if (!RuntimeContext.initialise()) throw new IllegalStateException("pinned Jpcsp RuntimeContext is disabled");
        int bridgeEntry = export(0xC949966C, "sceVshBridge.C949966C");
        powerCallEntryAddress = bridgeEntry;
        powerModule = loadPowerModuleWithoutModuleStart();
        if (!"scePower_Service".equals(powerModule.modname))
            throw new IllegalStateException("loaded Power PRX module identity differs: " + powerModule.modname);
        powerEntry = powerExport(POWER_EXPORT_NID, "scePower_driver");
        if (powerEntry != powerModule.text_addr + 0x2E0C) throw new IllegalStateException("Power export is not loaded text+0x2E0C");
        int lui = Memory.getInstance().read32(powerEntry);
        int clear = Memory.getInstance().read32(powerEntry + 4);
        int jr = Memory.getInstance().read32(powerEntry + 8);
        int store = Memory.getInstance().read32(powerEntry + 12);
        if ((lui >>> 26) != 0x0F || ((lui >>> 16) & 31) != 3 || clear != 0x00001021
                || jr != 0x03E00008 || (store >>> 26) != 0x2B || ((store >>> 21) & 31) != 3
                || ((store >>> 16) & 31) != 4)
            throw new IllegalStateException("loaded Power export words do not match the pinned LUI/ADDU/JR/SW body: "
                + hex(lui) + "," + hex(clear) + "," + hex(jr) + "," + hex(store));
        powerLoadedWords = new int[] {lui, clear, jr, store};
        powerGlobalAddress = ((lui & 0xFFFF) << 16) + (short)(store & 0xFFFF);
        int ownerCount = 0;
        int ownerIndex = -1;
        for (int i = 0; i < powerModule.nsegment; ++i) {
            long begin = powerModule.segmentaddr[i] & 0xFFFFFFFFL;
            long finish = begin + (powerModule.segmentsize[i] & 0xFFFFFFFFL);
            long target = powerGlobalAddress & 0xFFFFFFFFL;
            if (target >= begin && target + 4 <= finish) { ownerCount++; ownerIndex = i; }
        }
        if (ownerCount != 1 || !ram(powerGlobalAddress, 4) || Managers.modules.getModuleByAddress(powerGlobalAddress) != powerModule)
            throw new IllegalStateException("relocated Power global is not inside one owned loaded PT_LOAD data range");
        powerGlobalBefore = Memory.getInstance().read32(powerGlobalAddress);
        powerModuleJson = "{\"name\":\"scePower_Service\",\"path\":" + json(powerModule.pspfilename)
            + ",\"prx_sha256\":\"" + EXPECTED_POWER_SHA + "\",\"export\":{\"library\":\"scePower_driver\",\"nid\":\"0xBA566CD0\""
            + ",\"relative_vaddr\":\"0x2E0C\",\"file_offset\":\"0x2EAC\",\"address\":" + json(hex(powerEntry))
            + ",\"raw_prx_words\":" + powerRawPrxWordsJson() + ",\"owner\":\"scePower_Service\"},\"text\":{\"start\":" + json(hex(powerModule.text_addr))
            + ",\"size\":" + json(hex(powerModule.text_size)) + "},\"pt_loads\":[" + powerSegmentJson()
            + "],\"global\":{\"address\":" + json(hex(powerGlobalAddress)) + ",\"segment_index\":" + ownerIndex
            + ",\"segment_start\":" + json(hex(powerModule.segmentaddr[ownerIndex]))
            + ",\"segment_size\":" + json(hex(powerModule.segmentsize[ownerIndex]))
            + ",\"pre_write_word\":" + json(hex(powerGlobalBefore))
            + ",\"derived_from_loaded\":\"LUI v1 plus sign-extended immediate decoded from the loaded SW\"}}";

        PowerImport importInfo = findPowerImport();
        powerImportAddress = importInfo.address;
        int beforeFirst = Memory.getInstance().read32(powerImportAddress);
        int beforeSecond = Memory.getInstance().read32(powerImportAddress + 4);
        HLEModuleFunction hlePower = HLEModuleManager.getInstance().getFunctionFromNID(POWER_EXPORT_NID);
        if (hlePower == null || !"scePowerSetWakeupCondition".equals(hlePower.getFunctionName()))
            throw new IllegalStateException("pinned Power HLE mapping is absent for the replaced import boundary");
        if (beforeFirst != 0x03E00008 || (beforeSecond & 0x3F) != 0x0C
                || ((beforeSecond >>> 6) & 0xFFFFF) != hlePower.getSyscallCode()
                || NIDMapper.getInstance().getNidBySyscall((beforeSecond >>> 6) & 0xFFFFF) != POWER_EXPORT_NID)
            throw new IllegalStateException("loaded Power import was not resolved by Jpcsp to its exact pinned HLE provider before replacement");
        int patchTarget = powerEntry;
        if (Boolean.getBoolean("psprecomp.registry.inject_power_target_mismatch")) patchTarget += 4;
        int jump = (2 << 26) | ((patchTarget >>> 2) & 0x03FFFFFF);
        Memory.getInstance().write32(powerImportAddress, jump);
        Memory.getInstance().write32(powerImportAddress + 4, 0);
        RuntimeContext.removeCodeBlocks(powerImportAddress, 8);
        vshPowerImportJson = "{\"owner_module\":\"sceVshBridge_Driver\",\"library\":\"scePower_driver\",\"nid\":\"0xBA566CD0\""
            + ",\"stub_vaddr\":\"0x5960\",\"stub_file_offset\":\"0x5A00\",\"address\":" + json(hex(powerImportAddress))
            + ",\"raw_prx_words\":[\"0x03E00008\",\"0x00000000\"],\"loaded_pre_patch_words\":["
            + json(hex(beforeFirst)) + "," + json(hex(beforeSecond)) + "],\"post_patch_words\":[" + json(hex(jump))
            + ",\"0x00000000\"],\"resolved_target\":" + json(hex(patchTarget))
            + ",\"fixture_action\":\"replace only the Loader-resolved HLE call stub with a direct jump to the authenticated loaded Power export; no HLE function body executes\"}";
        callJson.add("{\"case\":\"power_import_resolution_witness\",\"hle_provider\":\"scePowerSetWakeupCondition\",\"loaded_before\":["
            + json(hex(beforeFirst)) + "," + json(hex(beforeSecond)) + "],\"target\":" + json(hex(patchTarget)) + "}");
        resolveImports();
        verifyPowerBridgeBody();
        if (importForGuestPc(powerImportAddress) == null || importForGuestPc(powerImportAddress).target != patchTarget)
            throw new IllegalStateException("exact Power import target was not retained in the guarded import map");
        if (Boolean.getBoolean("psprecomp.registry.inject_power_target_mismatch"))
            throw new IllegalStateException("Power import target mismatch injected before original export execution");

        blockedPriorThread = Modules.ThreadManForUserModule.getCurrentThread();
        if (blockedPriorThread == null) throw new IllegalStateException("ThreadMan has no loader thread to block");
        int priorThreadId = blockedPriorThread.uid;
        int priorPriority = blockedPriorThread.currentPriority;
        int helperAllocationSize = 0x1000;
        int memoryUid = Modules.SysMemUserForUserModule.sceKernelAllocPartitionMemory(
            jpcsp.HLE.modules.SysMemUserForUser.USER_PARTITION_ID, "VshPowerFixtureCode",
            jpcsp.HLE.modules.SysMemUserForUser.PSP_SMEM_Low, helperAllocationSize, 0);
        if (memoryUid <= 0) throw new IllegalStateException("public user-partition SysMem allocation failed: " + hex(memoryUid));
        helperMemoryUid = memoryUid;
        helperAddress = Modules.SysMemUserForUserModule.sceKernelGetBlockHeadAddr(memoryUid);
        if (!userRam(helperAddress, helperAllocationSize) || (helperAddress & 3) != 0)
            throw new IllegalStateException("authored helper block is not aligned PSP user RAM");
        int[] code = makeRtcHelper(helperAddress, 0, bridgeEntry, 0);
        if (code.length * 4 > helperAllocationSize) throw new IllegalStateException("authored helper exceeds SysMem allocation");
        writeWords(helperAddress, code);
        for (int i = 0; i < code.length; ++i) if (Memory.getInstance().read32(helperAddress + i * 4) != code[i])
            throw new IllegalStateException("fixture helper write/readback mismatch at " + hex(helperAddress + i * 4));
        if (Boolean.getBoolean("psprecomp.registry.inject_helper_word_mismatch")) {
            int expected = helperWords.get(Integer.valueOf(helperAddress)).intValue();
            Memory.getInstance().write32(helperAddress, expected ^ 0x00000100);
            callJson.add("{\"case\":\"authored_helper_word_corruption_injected\",\"address\":" + json(hex(helperAddress))
                + ",\"expected\":" + json(hex(expected)) + ",\"actual\":" + json(hex(Memory.getInstance().read32(helperAddress))) + "}");
        }
        RuntimeContext.removeCodeBlocks(helperAddress, code.length * 4);
        helperCodeCacheJson = "{\"api\":\"pinned RuntimeContext.removeCodeBlocks\",\"range_start\":" + json(hex(helperAddress))
            + ",\"range_size\":" + json(hex(code.length * 4)) + ",\"write_readback_verified\":true}";
        helperInstructionPolicyJson = "{\"source\":\"CompilerContext.optimizeSequence\",\"effect\":\"fenced original C949/Power body and authored helper\"}";
        helperCodeSha256 = helperSha256(code);
        int requestedAttr = 0x00104000;
        int childId = Modules.ThreadManForUserModule.sceKernelCreateThread("vsh-power-wakeup-reference", helperAddress, 0x10, 0x8000, requestedAttr, 0);
        if (childId <= 0) throw new IllegalStateException("sceKernelCreateThread failed: " + hex(childId));
        fixtureThreadUid = childId;
        int sleepResult = Modules.ThreadManForUserModule.sceKernelSleepThread();
        if (sleepResult != 0 || !blockedPriorThread.isWaiting()) throw new IllegalStateException("loader thread did not block through sceKernelSleepThread");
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
        boolean profileMatches = requestedAttr == 0x00104000 && fixtureThread != null && fixtureThread.attr == 0x00105000;
        threadJson = "{\"requested_attr\":\"0x00104000\",\"attr\":\"0x00105000\",\"uid\":" + json(hex(childId))
            + ",\"current_uid\":" + json(hex(selectedUid)) + ",\"user_mode\":" + fixtureThread.isUserMode()
            + ",\"gp\":" + json(hex(child._gp)) + ",\"k1\":" + json(hex(child._k1)) + ",\"sp\":" + json(hex(child._sp))
            + ",\"stack_start\":" + json(hex(stack)) + ",\"stack_size\":" + json(hex(stackSize))
            + ",\"prior_thread_uid\":" + json(hex(priorThreadId)) + ",\"prior_priority\":" + priorPriority
            + ",\"start_result\":" + json(hex(startResult)) + ",\"sleep_result\":" + json(hex(sleepResult))
            + ",\"gp_matches_module\":" + gpMatches + ",\"sp_inside_owned_stack\":" + stackMatches
            + ",\"requested_profile_observed\":" + profileMatches
            + ",\"resulting_attr_normalization\":\"0x00104000 -> 0x00105000 in pinned HLE ThreadMan\"}";
        if (!childMatches || !stackMatches || !gpMatches || !profileMatches)
            throw new IllegalStateException("scheduled C949 caller does not match UID/stack/GP/attribute guards");
        clockBeforeMicros = Emulator.getClock().microTime();
        clockEvents.add("{\"phase\":\"before_emulator_run\",\"microtime\":" + clockBeforeMicros
            + ",\"current_uid\":" + json(hex(selectedUid)) + "}");
        scheduledStartNanos = System.nanoTime(); scheduledFixtureRunning = true;
        Thread watchdog = new Thread(new Runnable() { @Override public void run() {
            try { Thread.sleep(20000); } catch (InterruptedException ignored) { return; }
            if (!scheduledFixtureFinished) failScheduled("20-second bounded C949/Power RuntimeThread deadline expired");
        }}, "VshPower-fixture-watchdog");
        watchdog.setDaemon(true); watchdog.start();
        Emulator.getInstance().RunEmu();
    }''', 'load relocated Power without module_start, validate/patch its exact VSH import, then start one guarded scheduled caller')

    method('private static void finishRtcScheduledOperation()', r'''private static void finishRtcScheduledOperation() {
        CpuState cpu = RuntimeContext.cpu;
        boolean callReached = powerCallEntryCpu != null && powerHelperReturned;
        boolean traceComplete = powerTraceCount == 4 && powerExecutedWords.length == 4;
        boolean providerReached = powerUserLevelRawResult == 4 && powerUserLevelInput == 8;
        int result = powerReturnResult;
        int globalAfter = powerCallReturnGlobalAfter;
        boolean abi = powerReturnCpuIdentity == powerCallEntryCpuIdentity
            && powerReturnThreadUid == powerCallEntryUid
            && powerReturnSp == powerCallEntrySp && powerReturnGp == powerCallEntryGp && powerReturnK1 == powerCallEntryK1
            && powerReturnRa == powerHelperResumePc && powerReturnCalleeSaved.equals(powerCallEntryCalleeSaved)
            && fixtureThread != null && fixtureThread.attr == 0x00105000;
        boolean globalSemantics = globalAfter == 0x28;
        boolean complete = callReached && traceComplete && providerReached && abi && globalSemantics
            && powerC949TraceComplete && powerC949InstructionCount == 18 && powerManualTerminalObserved
            && result == 0 && powerProviderOrder.equals(java.util.Arrays.asList("\"C949966C\"", "\"F6427665\"", "\"BA566CD0\""))
            && error == null;
        if (callReached) {
            powerCallJson = "{\"label\":\"original.sceVshBridge.C949966C.scePower_driver.BA566CD0.args_0x28.v1\",\"nid\":\"0xC949966C\""
                + ",\"args\":[" + json(hex(powerCallArgs[0])) + "," + json(hex(powerCallArgs[1])) + ","
                + json(hex(powerCallArgs[2])) + "," + json(hex(powerCallArgs[3])) + "," + json(hex(powerCallArgs[4])) + "]"
                + ",\"entry\":{\"user_level\":" + powerUserLevelInput + ",\"user_level_provider_raw_result\":" + powerUserLevelRawResult
                + ",\"caller_attr\":\"0x00105000\",\"caller_uid\":" + json(hex(powerCallEntryUid))
                + ",\"cpu_identity\":" + powerCallEntryCpuIdentity + ",\"caller_sp\":" + json(hex(powerCallEntrySp))
                + ",\"caller_gp\":" + json(hex(powerCallEntryGp)) + ",\"caller_k1\":" + json(hex(powerCallEntryK1))
                + ",\"caller_ra\":" + json(hex(powerCallEntryRa)) + ",\"callee_saved\":" + powerCallEntryCalleeSaved + "}"
                + ",\"return\":{\"result\":" + json(hex(result)) + ",\"global_before\":" + json(hex(powerGlobalBefore))
                + ",\"global_after\":" + json(hex(globalAfter)) + ",\"same_cpu\":" + (powerReturnCpuIdentity == powerCallEntryCpuIdentity)
                + ",\"same_thread_uid\":" + (powerReturnThreadUid == powerCallEntryUid) + ",\"sp_preserved\":" + (powerReturnSp == powerCallEntrySp)
                + ",\"gp_preserved\":" + (powerReturnGp == powerCallEntryGp)
                + ",\"k1_preserved\":" + (powerReturnK1 == powerCallEntryK1)
                + ",\"continuation\":{\"expected\":" + json(hex(powerHelperResumePc)) + ",\"actual\":" + json(hex(powerReturnRa)) + "}"
                + ",\"callee_saved_preserved\":" + powerReturnCalleeSaved.equals(powerCallEntryCalleeSaved) + "}}";
        }
        callJson.add("{\"case\":\"power_wakeup_summary\",\"result\":" + json(hex(result))
            + ",\"global_before\":" + json(hex(powerGlobalBefore)) + ",\"global_after\":" + json(hex(globalAfter))
            + ",\"provider_order\":[" + join(powerProviderOrder) + "],\"trace_complete\":" + traceComplete
            + ",\"abi_matched\":" + abi + ",\"provider_input_witnessed\":" + providerReached
            + ",\"complete\":" + complete + "}");
        status = complete ? "complete" : "error";
        if (!complete && error == null) error = "C949/Power body failed provider, trace, global-store, result, or caller ABI guards";
        clockEvents.add("{\"phase\":\"power_fixture_terminal\",\"microtime\":" + Emulator.getClock().microTime()
            + ",\"current_uid\":" + json(hex(Modules.ThreadManForUserModule.getCurrentThreadID())) + "}");
        scheduledFixtureFinished = true; updateGraphicsJson(); writeReport(); System.exit(complete ? 0 : 2);
    }''', 'compare observed Power store/result/provider/ABI state without synthesizing firmware outcomes')

    # The inherited provider override is retained, but its two observed values are named distinctly.
    generated = replace_once(generated,
        '                compiledCpu._v0 = USER_LEVEL_INPUT;\n                activeProviderResult = USER_LEVEL_INPUT;',
        '                powerUserLevelRawResult = result;\n                powerUserLevelInput = USER_LEVEL_INPUT;\n'
        '                compiledCpu._v0 = USER_LEVEL_INPUT;\n                activeProviderResult = USER_LEVEL_INPUT;',
        'retain raw GetUserLevel result and explicit effective dependency input')

    method('private static void vshBridgeMarker(int pc)', r'''private static void vshBridgeMarker(int pc) {
        if (!scheduledFixtureRunning || !"power-wakeup".equals(CASE)) return;
        CpuState cpu = RuntimeContext.cpu;
        if (cpu == null) throw new IllegalStateException("Power trace marker has no CPU");
        if (pc == powerCallEntryAddress) {
            if (powerCallEntryCpu != null) throw new IllegalStateException("C949 export entered more than once");
            powerCallEntryCpu = cpu; powerCallEntryUid = Modules.ThreadManForUserModule.getCurrentThreadID();
            powerCallEntryCpuIdentity = System.identityHashCode(cpu); powerCallEntrySp = cpu._sp;
            powerCallEntryGp = cpu._gp; powerCallEntryK1 = cpu._k1; powerCallEntryRa = cpu._ra;
            powerCallEntryCalleeSaved = rtcCalleeSavedJson(cpu);
            powerCallArgs = new int[] {cpu.getRegister(4), cpu.getRegister(5), cpu.getRegister(6), cpu.getRegister(7),
                Memory.getInstance().read32(cpu._sp + 0x10)};
            if (powerCallArgs[0] != 0x28 || powerCallArgs[1] != 0 || powerCallArgs[2] != 0
                    || powerCallArgs[3] != 0 || powerCallArgs[4] != 0)
                throw new IllegalStateException("C949 actual caller arguments differ from the declared fixture tuple");
            powerProviderOrder.add("\"C949966C\"");
            beginOriginalExport("original.sceVshBridge.C949966C");
            return;
        }
        if (pc >= powerEntry && pc < powerEntry + 16) {
            int index = (pc - powerEntry) >>> 2;
            int word = Memory.getInstance().read32(pc);
            if (index != powerTraceCount || word != powerLoadedWords[index])
                throw new IllegalStateException("actual Power instruction order/word differs at " + hex(pc));
            powerExecutedWords[index] = word;
            powerTraceCount++;
            if (index == 0) {
                powerProviderOrder.add("\"BA566CD0\"");
                powerTraceEntryJson = "{\"entry\":" + json(hex(powerEntry)) + ",\"file_offset\":\"0x2EAC\",\"loaded_words\":["
                    + json(hex(powerLoadedWords[0])) + "," + json(hex(powerLoadedWords[1])) + "," + json(hex(powerLoadedWords[2]))
                    + "," + json(hex(powerLoadedWords[3])) + "]}";
            }
        }
        if (pc == powerCallEntryAddress + 0x30) {
            powerGlobalAfterPower = Memory.getInstance().read32(powerGlobalAddress);
        }
        if (pc == powerHelperResumePc) {
            powerC949InstructionCount = activeOriginalExportInstructionCount;
            powerC949TraceComplete = "original.sceVshBridge.C949966C".equals(activeOriginalExport)
                && powerC949InstructionCount == 18 && !originalExportTraceTruncated;
            finishOriginalExport("original.sceVshBridge.C949966C");
            powerHelperReturned = true;
            powerReturnResult = cpu._v0;
            powerReturnCpuIdentity = System.identityHashCode(cpu);
            powerReturnThreadUid = Modules.ThreadManForUserModule.getCurrentThreadID();
            powerReturnSp = cpu._sp; powerReturnGp = cpu._gp; powerReturnK1 = cpu._k1; powerReturnRa = cpu._ra;
            powerReturnCalleeSaved = rtcCalleeSavedJson(cpu);
            powerCallReturnGlobalAfter = Memory.getInstance().read32(powerGlobalAddress);
            if (!powerC949TraceComplete || powerReturnResult != 0 || powerCallReturnGlobalAfter != 0x28
                    || powerTraceCount != 4 || powerGlobalAfterPower != 0x28)
                failScheduled("original C949/Power call did not produce the witnessed return/store at its real continuation");
            return;
        }
    }''', 'capture the authentic C949 call, in-order loaded Power body, and return continuation')

    method('private static void writeReport()', r'''private static void writeReport() {
        if (reportWritten || OUTPUT == null) return;
        reportWritten = true;
        try {
            File target = new File(OUTPUT); target.getParentFile().mkdirs();
            PrintWriter writer = new PrintWriter(target, "UTF-8");
            writer.println("{\"schema\":\"psprecomp.vshbridge.original-export-reference.v1\",\"family\":\"power-wakeup\",\"mode\":\"scheduled\",\"case\":\"power-wakeup\"");
            writer.println(",\"execution\":\"original C949 + loaded Power export on pinned Jpcsp RuntimeThread with declared HLE ThreadMan provider input\"");
            writer.println(",\"qualification\":\"owned original VSH C949 and Power BA body under one pinned scheduled HLE RuntimeThread; GetUserLevel provider input is explicit, module_start is not called, no firmware boot or PSP hardware claim\"");
            writer.println(",\"status\":" + json(status) + ",\"error\":" + json(error));
            writer.println(",\"module\":" + moduleJson + ",\"scheduled_thread\":" + threadJson + ",\"runtime_thread\":" + runtimeThreadJson);
            writer.println(",\"power_module\":" + powerModuleJson + ",\"vshbridge_module\":{\"import\":" + vshPowerImportJson + "}");
            writer.println(",\"power_calls\":[" + (powerCallJson.equals("null") ? "" : powerCallJson) + "]"
                + ",\"power_trace\":" + powerTraceJson() + ",\"provider_order\":[" + join(powerProviderOrder) + "]");
            writer.println(",\"imports\":[" + join(importJson) + "],\"provider_calls\":[" + join(providerJson) + "]"
                + ",\"calls\":[" + join(callJson) + "],\"original_export_traces\":[" + join(originalExportTraces) + "]"
                + ",\"graphics\":" + graphicsJson + ",\"compiler_fallbacks\":[" + join(compilerFallbackJson) + "]"
                + ",\"helper_instructions\":[" + join(new ArrayList<String>(helperInstructionEvidence.values())) + "]}"
            );
            writer.close();
        } catch (Exception writeError) { error = "report_write: " + writeError.toString(); }
    }''', 'emit the Power-family capture schema separately from the historical DB7 reference')

    # Replace the helper's DB7 marker setup with per-instance Power state, and bind trace lookup.
    generated = insert_before(generated, '    private static void finishRtcScheduledOperation()', r'''    private static final String EXPECTED_POWER_SHA = "POWER_SHA_PIN";
    private static final int POWER_EXPORT_NID = 0xBA566CD0;
    private static final int[] POWER_BRIDGE_RAW_WORDS = new int[] {POWER_BRIDGE_WORDS_PIN};
    private static SceModule powerModule;
    private static CpuState powerCallEntryCpu;
    private static int powerEntry, powerImportAddress, powerGlobalAddress, powerGlobalBefore, powerGlobalAfterPower;
    private static int powerCallEntryAddress, powerCallEntryUid, powerCallEntryCpuIdentity;
    private static int powerCallEntrySp, powerCallEntryGp, powerCallEntryK1, powerCallEntryRa;
    private static int powerCallReturnGlobalAfter, powerUserLevelRawResult = -1, powerUserLevelInput = -1;
    private static int powerReturnResult = 0xDEADBEEF, powerReturnCpuIdentity, powerReturnThreadUid;
    private static int powerReturnSp, powerReturnGp, powerReturnK1, powerReturnRa;
    private static boolean powerHelperReturned, powerC949TraceComplete, powerManualTerminalObserved;
    private static int powerC949InstructionCount;
    private static String powerReturnCalleeSaved = "null";
    private static int powerHelperCallPc = -1, powerHelperResumePc = -1, powerHelperResultOffset = 0x14;
    private static int powerTraceCount;
    private static int[] powerLoadedWords = new int[4], powerExecutedWords = new int[4], powerCallArgs = new int[5];
    private static String powerCallEntryCalleeSaved = "null", powerCallJson = "null";
    private static String powerModuleJson = "null", vshPowerImportJson = "null", powerTraceEntryJson = "null";
    private static final List<String> powerInterpreterTrace = new ArrayList<String>();
    private static boolean powerManualStepping, powerManualStarted, powerManualStepHasDelay, powerManualDelaySeen;
    private static int powerManualStepPc = -1, powerManualTopLevelSteps, powerManualGuardedInstructions;
    private static int powerManualRuntimeThreadIdentity, powerManualCallerUid;
    private static CpuState powerManualCpu;
    private static final int POWER_MANUAL_INSTRUCTION_BUDGET = 96;
    private static final List<String> powerProviderOrder = new ArrayList<String>();
    private static final class PowerImport { final int address; PowerImport(int value) { address = value; } }
    private static SceModule loadPowerModuleWithoutModuleStart() throws Exception {
        final String path = "flash0:/kd/power_01g.prx";
        jpcsp.HLE.modules.ModuleMgrForUser.LoadModuleContext context =
            new jpcsp.HLE.modules.ModuleMgrForUser.LoadModuleContext();
        context.fileName = path; context.allocMem = true; context.needModuleInfo = true;
        context.isSignChecked = Modules.ModuleMgrForUserModule.isSignChecked(path);
        java.lang.reflect.Method load = jpcsp.HLE.modules.ModuleMgrForUser.class.getDeclaredMethod(
            "hleKernelLoadModuleNow", jpcsp.HLE.modules.ModuleMgrForUser.LoadModuleContext.class);
        load.setAccessible(true);
        int uid = ((Integer) load.invoke(Modules.ModuleMgrForUserModule, context)).intValue();
        if (uid <= 0) throw new IllegalStateException("pinned delayed Jpcsp loader rejected the staged Power PRX: " + hex(uid));
        SceModule module = Managers.modules.getModuleByUID(uid);
        if (module == null || !"flash0:/kd/power_01g.prx".equalsIgnoreCase(module.pspfilename))
            throw new IllegalStateException("pinned delayed loader did not return the exact staged Power module");
        return module;
    }
    private static String powerSegmentJson() {
        StringBuilder value = new StringBuilder();
        for (int i = 0; i < powerModule.nsegment; ++i) {
            if (i != 0) value.append(',');
            value.append("{\"index\":").append(i).append(",\"start\":").append(json(hex(powerModule.segmentaddr[i])))
                .append(",\"size\":").append(json(hex(powerModule.segmentsize[i]))).append('}');
        }
        return value.toString();
    }
    private static int powerExport(int nid, String libraryExpected) {
        Memory memory = Memory.getInstance();
        long end = (powerModule.ent_top & 0xFFFFFFFFL) + (powerModule.ent_size & 0xFFFFFFFFL);
        if (!ram(powerModule.ent_top, powerModule.ent_size) || powerModule.ent_size <= 0 || end > 0x0A000000L)
            throw new IllegalStateException("Power PRX export table is outside guest RAM");
        int headerAddress = powerModule.ent_top, selected = 0; String selectedLibrary = null;
        while ((headerAddress & 0xFFFFFFFFL) < end) {
            Elf32EntHeader header = new Elf32EntHeader(memory, headerAddress);
            int size = header.getSize() > 4 ? header.getSize() * 4 : Elf32EntHeader.sizeof();
            if (size <= 0 || (headerAddress & 0xFFFFFFFFL) + size > end) throw new IllegalStateException("invalid Power export header length");
            String library = Memory.isAddressGood(header.getOffsetModuleName())
                ? Utilities.readStringNZ(header.getOffsetModuleName(), 64) : powerModule.modname;
            int functions = header.getFunctionCount(), variables = header.getVariableCount();
            int nids = header.getOffsetResident(), addresses = nids + (functions + variables) * 4;
            if (functions < 0 || variables < 0 || functions + variables > 8192
                    || !ram(nids, (functions + variables) * 4) || !ram(addresses, functions * 4))
                throw new IllegalStateException("invalid Power export NID/address table");
            for (int i = 0; i < functions; ++i) if (memory.read32(nids + i * 4) == nid) {
                if (selected != 0) throw new IllegalStateException("duplicate Power export NID");
                selected = memory.read32(addresses + i * 4); selectedLibrary = library;
            }
            headerAddress += size;
        }
        if (selected == 0 || !libraryExpected.equals(selectedLibrary)
                || Managers.modules.getModuleByAddress(selected) != powerModule)
            throw new IllegalStateException("Power export is absent, misnamed, or owned by another loaded module");
        return selected;
    }
    private static PowerImport findPowerImport() {
        Memory memory = Memory.getInstance();
        int address = registryModule.stub_top, end = registryModule.stub_top + registryModule.stub_size, matches = 0, selected = 0;
        while (address < end) {
            Elf32StubHeader header = new Elf32StubHeader(memory, address);
            int words = header.getSize();
            if (words <= 0 || address + words * 4 > end) throw new IllegalStateException("invalid VSH import header length");
            String library = Memory.isAddressGood(header.getOffsetModuleName())
                ? Utilities.readStringNZ(header.getOffsetModuleName(), 64) : registryModule.modname;
            for (int i = 0; i < header.getImports(); ++i) {
                int nid = memory.read32(header.getOffsetNid() + i * 4);
                if (nid == 0xBA566CD0) {
                    if (!"scePower_driver".equals(library)) throw new IllegalStateException("Power NID appears under an unexpected VSH import library");
                    selected = header.getOffsetText() + i * 8; matches++;
                }
            }
            address += words * 4;
        }
        if (matches != 1 || selected != registryModule.text_addr + 0x5960)
            throw new IllegalStateException("expected exactly one scePower_driver[BA566CD0] import at VSH text+0x5960");
        return new PowerImport(selected);
    }
    private static ImportCall powerExactImport(int address, int nid, String library, String function) {
        ImportCall found = null;
        for (ImportCall call : imports.values()) {
            if (call.address == address) {
                if (found != null) throw new IllegalStateException("duplicate import stub address at " + hex(address));
                found = call;
            }
        }
        if (found == null || found.nid != nid || found.function.getNid() != nid
                || !library.equals(found.library) || !function.equals(found.function.getFunctionName()))
            throw new IllegalStateException("exact VSH import mapping differs at " + hex(address));
        return found;
    }
    private static int powerJumpTarget(int pc, int opcode) {
        return ((pc + 4) & 0xF0000000) | ((opcode & 0x03FFFFFF) << 2);
    }
    private static int powerExpectedBridgeWord(int pc, int word) {
        int offset = pc - powerCallEntryAddress;
        if ((offset & 3) != 0 || offset < 0 || offset >= POWER_BRIDGE_RAW_WORDS.length * 4)
            throw new IllegalStateException("PC is outside exact source-pinned C949 body: " + hex(pc));
        int index = offset >>> 2;
        int source = POWER_BRIDGE_RAW_WORDS[index];
        if (index == 4 || index == 10) {
            ImportCall target = index == 4
                ? powerExactImport(registryModule.text_addr + 0x5598, 0xF6427665, "ThreadManForKernel", "sceKernelGetUserLevel")
                : powerExactImport(powerImportAddress, POWER_EXPORT_NID, "scePower_driver", "scePowerSetWakeupCondition");
            if ((word >>> 26) != 3 || powerJumpTarget(pc, word) != target.address)
                throw new IllegalStateException("relocated C949 JAL no longer targets its exact imported stub at " + hex(pc));
            return word;
        }
        if (word != source)
            throw new IllegalStateException("loaded C949 instruction differs from its pinned PRX word at " + hex(pc)
                + " (loaded=" + hex(word) + ", source=" + hex(source) + ")");
        return word;
    }
    private static void verifyPowerBridgeBody() {
        if (powerCallEntryAddress != registryModule.text_addr + 0x1790
                || POWER_BRIDGE_RAW_WORDS.length != 22)
            throw new IllegalStateException("C949 export address or source-bound body length changed");
        powerExactImport(registryModule.text_addr + 0x5598, 0xF6427665,
            "ThreadManForKernel", "sceKernelGetUserLevel");
        powerExactImport(powerImportAddress, POWER_EXPORT_NID,
            "scePower_driver", "scePowerSetWakeupCondition");
        // Only the observed level-8 success path is interpreted. The pinned PRX
        // hash and emitted raw words retain provenance for the unexecuted error tail.
        for (int i = 0; i < 18; ++i) {
            int pc = powerCallEntryAddress + i * 4;
            int word = Memory.getInstance().read32(pc);
            powerExpectedBridgeWord(pc, word);
        }
    }
    private static void requirePowerManualOwner(CpuState cpu, String phase) {
        jpcsp.Allegrex.compiler.RuntimeThread runtime = RuntimeContext.getRuntimeThread();
        SceKernelThreadInfo owner = runtime == null ? null : runtime.getThreadInfo();
        SceKernelThreadInfo selected = Modules.ThreadManForUserModule.getCurrentThread();
        int selectedUid = selected == null ? 0 : selected.uid;
        int ownerUid = owner == null ? 0 : owner.uid;
        int stack = fixtureThread == null ? 0 : fixtureThread.getStackAddr();
        int stackSize = fixtureThread == null ? 0 : fixtureThread.stackSize;
        boolean runtimeThread = "jpcsp.Allegrex.compiler.RuntimeThread".equals(Thread.currentThread().getClass().getName());
        if (!runtimeThread || runtime == null || selectedUid != fixtureThreadUid || ownerUid != fixtureThreadUid
                || fixtureThread == null || selected != fixtureThread || runtime.getThreadInfo() != fixtureThread
                || cpu == null || cpu != Emulator.getProcessor().cpu || cpu != RuntimeContext.cpu
                || cpu != fixtureThread.cpuContext || fixtureThread.attr != 0x00105000
                || !ram(stack, stackSize) || !stackPointerInRange(cpu._sp, stack, stackSize)
                || cpu._gp != registryModule.gp_value)
            throw new IllegalStateException("Power interpreter " + phase + " lost the existing scheduled RuntimeThread/CPU/stack/GP owner"
                + " (selected=" + hex(selectedUid) + ", owner=" + hex(ownerUid) + ", sp="
                + (cpu == null ? "null" : hex(cpu._sp)) + ", gp=" + (cpu == null ? "null" : hex(cpu._gp)) + ")");
        if (powerManualStarted && (cpu != powerManualCpu || selectedUid != powerManualCallerUid
                || System.identityHashCode(runtime) != powerManualRuntimeThreadIdentity))
            throw new IllegalStateException("Power interpreter " + phase + " changed the captured caller CPU/thread identity");
    }
    private static boolean powerManualBeforeInstruction(Processor processor, int pc, int opcode) {
        CpuState cpu = processor.cpu;
        requirePowerManualOwner(cpu, "instruction-entry");
        if (powerManualStepPc < 0) throw new IllegalStateException("Processor.step executed outside the bounded Power loop");
        boolean delay;
        if (pc == powerManualStepPc && !powerManualDelaySeen) {
            delay = false;
            powerManualStepHasDelay = Processor.isDelaySlotInstruction(opcode);
            if (powerManualStepHasDelay) powerManualDelaySeen = false;
        } else if (powerManualStepHasDelay && !powerManualDelaySeen && pc == powerManualStepPc + 4) {
            delay = true;
            powerManualDelaySeen = true;
        } else {
            throw new IllegalStateException("Processor.step instruction/delay order escaped the guarded PC pair: step="
                + hex(powerManualStepPc) + " fetched=" + hex(pc));
        }
        if (++powerManualGuardedInstructions > POWER_MANUAL_INSTRUCTION_BUDGET)
            throw new IllegalStateException("Power interpreter guarded-instruction budget exceeded");
        int memoryWord = Memory.getInstance().read32(pc);
        if (memoryWord != opcode) throw new IllegalStateException("Processor.step decoded word differs from loaded guest memory at " + hex(pc));
        boolean skip = false;
        if (helperWords.containsKey(Integer.valueOf(pc))) {
            int expected = helperWords.get(Integer.valueOf(pc)).intValue();
            if (expected != opcode) throw new IllegalStateException("hash-bound caller helper word changed at " + hex(pc));
            if (pc == powerHelperCallPc && opcode != mipsR(25, 0, 31, 0, 9))
                throw new IllegalStateException("authored C949 caller link instruction is not the pinned JALR t9");
            if (pc == powerHelperCallPc + 4 && opcode != 0)
                throw new IllegalStateException("authored C949 JALR delay slot is not the pinned NOP");
        } else if (pc >= powerCallEntryAddress && pc < powerCallEntryAddress + 0x48) {
            powerExpectedBridgeWord(pc, opcode);
            if (pc == powerCallEntryAddress) vshBridgeMarker(pc);
            if (activeOriginalExport != null) recordOriginalExportInstruction(pc, opcode, memoryWord, "Processor.step");
        } else if (pc >= powerEntry && pc < powerEntry + 16) {
            if (opcode != powerLoadedWords[(pc - powerEntry) >>> 2])
                throw new IllegalStateException("Power export instruction changed before Processor.step at " + hex(pc));
        } else {
            ImportCall imported = importForGuestPc(pc);
            if (imported == null || imported.nid != 0xF6427665 && imported.nid != POWER_EXPORT_NID)
                throw new IllegalStateException("Power interpreter escaped exact C949/F642/BA/helper instruction ranges at " + hex(pc));
            if (imported.nid == 0xF6427665) {
                if (pc == imported.address && opcode != 0x03E00008)
                    throw new IllegalStateException("GetUserLevel import JR stub word changed");
                if (pc == imported.address + 4) {
                    if ((opcode & 0xFC00003F) != 0x0000000C
                            || ((opcode >>> 6) & 0xFFFFF) != imported.syscall)
                        throw new IllegalStateException("GetUserLevel import syscall-delay word changed");
                    skip = executePowerGetUserLevel(processor, imported, pc);
                }
            } else if (imported.nid == POWER_EXPORT_NID) {
                if (pc == powerImportAddress) {
                    if ((opcode >>> 26) != 2 || powerJumpTarget(pc, opcode) != powerEntry)
                        throw new IllegalStateException("patched Power import does not J to the exact loaded BA export");
                } else if (pc == powerImportAddress + 4) {
                    if (opcode != 0) throw new IllegalStateException("patched Power import delay slot changed");
                } else {
                    throw new IllegalStateException("Power import helper reached an unexpected instruction");
                }
            }
        }
        if (pc == powerCallEntryAddress + 0x30) vshBridgeMarker(pc);
        if (pc >= powerEntry && pc < powerEntry + 16) {
            vshBridgeMarker(pc);
        }
        if (pc == powerHelperResumePc) vshBridgeMarker(pc);
        powerInterpreterTrace.add("{\"pc\":" + json(hex(pc)) + ",\"word\":" + json(hex(opcode))
            + ",\"slot\":" + json(delay ? "delay" : "instruction") + ",\"step\":" + powerManualTopLevelSteps
            + ",\"memory_word\":" + json(hex(memoryWord)) + "}");
        if (powerInterpreterTrace.size() > POWER_MANUAL_INSTRUCTION_BUDGET)
            throw new IllegalStateException("Power interpreter trace exceeded its bounded capacity");
        if (pc == helperTerminalPc) {
            powerManualTerminalObserved = true;
            finishScheduledOperation();
        }
        return skip;
    }
    private static boolean executePowerGetUserLevel(Processor processor, ImportCall call, int instructionPc) {
        CpuState cpu = processor.cpu;
        requirePowerManualOwner(cpu, "GetUserLevel-provider-entry");
        if (call.address != registryModule.text_addr + 0x5598 || call.nid != 0xF6427665
                || call.function.getNid() != 0xF6427665 || !"ThreadManForKernel".equals(call.library)
                || !"sceKernelGetUserLevel".equals(call.function.getFunctionName())
                || call.function.getHLEModule() != Modules.ThreadManForUserModule
                || call.function.isUnimplemented() || call.function.getHLEModuleMethod() == null
                || call.function.getHLEModuleMethod().getParameterTypes().length != 0
                || call.function.getHLEModuleMethod().getReturnType() != Integer.TYPE)
            throw new IllegalStateException("interpreted syscall slot is not the exact pinned GetUserLevel HLE mapping");
        activeGuestPc = instructionPc;
        activeGuestImport = call;
        activeImport = call;
        activeProviderNid = call.nid;
        activeProviderCpu = cpu;
        activeProviderCallerUid = fixtureThreadUid;
        activeProviderReturnRa = cpu._ra;
        activeProviderResultSeen = false;
        activeProviderResult = Integer.MIN_VALUE;
        activeProviderSavedContextSeen = false;
        activeProviderSavedContext = "null";
        providerEntered = false;
        providerReturned = false;
        bridging = true;
        int entrySp = cpu._sp, entryGp = cpu._gp, entryK1 = cpu._k1, entryRa = cpu._ra;
        int entryPc = cpu.pc, entryNpc = cpu.npc;
        try {
            providerEnter(call.nid, cpu);
            Object value = call.function.getHLEModuleMethod().invoke(call.function.getHLEModule());
            if (!(value instanceof Integer)) throw new IllegalStateException("GetUserLevel HLE method returned a non-integer object");
            int raw = ((Integer) value).intValue();
            cpu._v0 = raw;
            providerReturn(call.nid, cpu, raw);
            if (!providerEntered || !providerReturned || raw != 4 || powerUserLevelRawResult != 4
                    || powerUserLevelInput != 8 || activeProviderResult != 8)
                throw new IllegalStateException("pinned GetUserLevel raw/input provider witnesses did not match 4 -> explicit 8");
            if (powerProviderOrder.size() != 1 || !"\"C949966C\"".equals(powerProviderOrder.get(0)))
                throw new IllegalStateException("GetUserLevel was not reached inside the single observed C949 export");
            powerProviderOrder.add("\"F6427665\"");
            if (Emulator.getProcessor().cpu != cpu || RuntimeContext.cpu != cpu || fixtureThread.cpuContext != cpu
                    || Modules.ThreadManForUserModule.getCurrentThreadID() != fixtureThreadUid
                    || cpu._sp != entrySp || cpu._gp != entryGp || cpu._k1 != entryK1 || cpu._ra != entryRa
                    || entryNpc != entryRa
                    || cpu.pc != entryPc || cpu.npc != entryNpc)
                throw new IllegalStateException("GetUserLevel provider changed the active scheduled CPU bank/context");
            callJson.add("{\"case\":\"interpreter_routed_hle_dependency\",\"nid\":\"0xF6427665\",\"stub\":"
                + json(hex(call.address)) + ",\"syscall_instruction\":" + json(hex(instructionPc))
                + ",\"provider\":\"ThreadManForUser.sceKernelGetUserLevel\",\"raw_result\":\"0x00000004\",\"effective_input\":\"0x00000008\""
                + ",\"cpu_identity\":" + System.identityHashCode(cpu) + ",\"caller_uid\":" + json(hex(fixtureThreadUid))
                + ",\"entry_sp\":" + json(hex(entrySp)) + ",\"entry_gp\":" + json(hex(entryGp))
                + ",\"entry_k1\":" + json(hex(entryK1)) + ",\"entry_ra\":" + json(hex(entryRa))
                + ",\"pc_after_syscall_return\":" + json(hex(entryRa))
                + ",\"native_delay_slot_completion\":\"Processor.interpretDelayslot advances to the JR-selected npc after this hook skips only the mapped syscall instruction\""
                + ",\"dispatcher\":\"exact mapped HLE method invoked at this verified stub because pinned interpreter SyscallHandler routes HLE to unsupportedSyscall\"}");
            return true;
        } catch (Throwable failure) {
            throw new IllegalStateException("exact GetUserLevel interpreter dependency failed at " + hex(instructionPc), failure);
        } finally {
            bridging = false;
            activeProviderNid = 0;
            activeImport = null;
            activeGuestImport = null;
            providerEntered = false;
            providerReturned = false;
        }
    }
    private static void startPowerManualInterpreter(int pc, int opcode, String instructionClass) {
        try {
            if (powerManualStarted || pc != helperAddress || !helperGuardRecorded
                    || helperMemoryUid <= 0 || helperSize <= 0 || helperWords.get(Integer.valueOf(pc)) == null
                    || !isGuestInstructionClass(instructionClass))
                throw new IllegalStateException("Power interpreter did not start immediately after the first hash-bound helper instruction validation");
            Processor processor = Emulator.getProcessor();
            CpuState cpu = processor.cpu;
            requirePowerManualOwner(cpu, "first-authored-helper-instruction");
            int memoryWord = Memory.getInstance().read32(pc);
            int expectedWord = helperWords.get(Integer.valueOf(pc)).intValue();
            if (opcode != memoryWord || opcode != expectedWord)
                throw new IllegalStateException("first hash-bound helper instruction changed after compiled-hook validation");
            int rawPc = cpu.pc, rawNpc = cpu.npc, rawSp = cpu._sp, rawGp = cpu._gp;
            int rawK1 = cpu._k1, rawRa = cpu._ra, callerUid = Modules.ThreadManForUserModule.getCurrentThreadID();
            powerManualStarted = true;
            powerManualStepping = true;
            powerManualCpu = cpu;
            powerManualCallerUid = fixtureThreadUid;
            powerManualRuntimeThreadIdentity = System.identityHashCode(RuntimeContext.getRuntimeThread());
            powerManualStepPc = -1;
            powerManualTopLevelSteps = 0;
            powerManualGuardedInstructions = 0;
            powerInterpreterTrace.clear();
            callJson.add("{\"case\":\"power_manual_interpreter_entry\",\"backend\":\"Processor.step from first validated helper instruction on the existing scheduled RuntimeThread\""
                + ",\"helper_pc\":" + json(hex(pc)) + ",\"instruction_class\":" + json(instructionClass)
                + ",\"compiled_opcode\":" + json(hex(opcode)) + ",\"memory_word\":" + json(hex(memoryWord))
                + ",\"raw_cpu_pc\":" + json(hex(rawPc)) + ",\"raw_cpu_npc\":" + json(hex(rawNpc))
                + ",\"entry_sp\":" + json(hex(rawSp)) + ",\"entry_gp\":" + json(hex(rawGp))
                + ",\"entry_k1\":" + json(hex(rawK1)) + ",\"entry_ra\":" + json(hex(rawRa))
                + ",\"caller_uid\":" + json(hex(callerUid)) + ",\"selected_thread_uid\":" + json(hex(powerManualCallerUid))
                + ",\"cpu_identity\":" + System.identityHashCode(cpu)
                + ",\"runtime_thread_identity\":" + powerManualRuntimeThreadIdentity
                + ",\"selected_start_pc\":" + json(hex(helperAddress))
                + ",\"pc_selection\":\"select the already validated authored helper address; Processor.fetchOpcode derives NPC; no register bank or memory snapshot is copied\"}");
            cpu.pc = pc;
            while (true) {
                requirePowerManualOwner(cpu, "before-Processor.step");
                if (powerManualTopLevelSteps >= POWER_MANUAL_INSTRUCTION_BUDGET)
                    throw new IllegalStateException("Power Processor.step top-level budget exceeded");
                int stepPc = cpu.pc;
                if (!powerManualAllowedAddress(stepPc))
                    throw new IllegalStateException("Power Processor.step next PC is outside exact eligible instructions: " + hex(stepPc));
                powerManualStepPc = stepPc;
                powerManualStepHasDelay = false;
                powerManualDelaySeen = false;
                powerManualTopLevelSteps++;
                processor.step();
                requirePowerManualOwner(cpu, "after-Processor.step");
                if (powerManualStepHasDelay != powerManualDelaySeen)
                    throw new IllegalStateException("Processor.step did not expose exactly its source-defined delay-slot instruction at " + hex(stepPc));
                powerManualStepPc = -1;
                if (scheduledFixtureFinished) return;
            }
        } catch (Throwable failure) {
            String reason = "bounded Power interpreter rejected: " + failure.getClass().getName() + ": " + failure.getMessage();
            failScheduled(reason);
        }
    }
    private static boolean powerManualAllowedAddress(int pc) {
        return helperWords.containsKey(Integer.valueOf(pc))
            || (pc >= powerCallEntryAddress && pc < powerCallEntryAddress + 0x48)
            || (pc >= powerEntry && pc < powerEntry + 16)
            || pc == registryModule.text_addr + 0x5598 || pc == registryModule.text_addr + 0x559C
            || pc == powerImportAddress || pc == powerImportAddress + 4;
    }
    private static String powerTraceJson() {
        if (powerTraceEntryJson == null || "null".equals(powerTraceEntryJson)) return "null";
        return "{" + powerTraceEntryJson.substring(1, powerTraceEntryJson.length() - 1)
            + ",\"instruction_addresses\":[" + json(hex(powerEntry)) + "," + json(hex(powerEntry + 4))
            + "," + json(hex(powerEntry + 8)) + "," + json(hex(powerEntry + 12)) + "]"
            + ",\"executed_words\":[" + json(hex(powerExecutedWords[0])) + "," + json(hex(powerExecutedWords[1]))
            + "," + json(hex(powerExecutedWords[2])) + "," + json(hex(powerExecutedWords[3]))
            + "],\"trace_complete\":" + (powerTraceCount == 4) + "}";
    }
    private static String powerWordsJson(int[] values) {
        StringBuilder output = new StringBuilder();
        for (int i = 0; i < values.length; ++i) {
            if (i != 0) output.append(',');
            output.append(json(hex(values[i])));
        }
        return output.toString();
    }
    private static String powerRawPrxWordsJson() { return "[" + powerWordsJson(new int[] {POWER_EXPORT_WORDS_INT_PIN}) + "]"; }
    private static String powerBridgeRawWordsJson() { return powerWordsJson(POWER_BRIDGE_RAW_WORDS); }

''')

    # The non-default template's trace-bound ranges include the exact Power function body only.
    generated = generated.replace('POWER_BRIDGE_WORDS_PIN', ','.join(f'0x{word:08X}' for word in POWER_BRIDGE_WORDS))
    generated = generated.replace('POWER_EXPORT_WORDS_INT_PIN', ','.join(f'0x{word:08X}' for word in POWER_EXPORT_WORDS))
    generated = replace_once(generated,
        '            if ("power-wakeup".equals(CASE) && pc == helperAddress) rtcCallbacksCreated = true;\n'
        '            if (scheduledFixtureFinished) return;',
        '            if ("power-wakeup".equals(CASE) && pc == helperAddress) rtcCallbacksCreated = true;\n'
        '            if ("power-wakeup".equals(CASE) && !powerManualStarted && pc == helperAddress) {\n'
        '                startPowerManualInterpreter(pc, opcode, instructionClass);\n'
        '                if (!scheduledFixtureFinished) failScheduled("bounded Processor.step helper execution returned before its terminal");\n'
        '                return;\n'
        '            }\n'
        '            if (scheduledFixtureFinished) return;',
        'start stepping only after the first owned helper instruction and allocation have passed compiled-hook validation')
    generated = replace_once(generated,
        '    public static boolean beforeInstruction(Processor processor, int pc, int opcode) {\n'
        '        if (scheduledFixtureRunning && !executingRegistry) {',
        '    public static boolean beforeInstruction(Processor processor, int pc, int opcode) {\n'
        '        if (powerManualStepping) return powerManualBeforeInstruction(processor, pc, opcode);\n'
        '        if (scheduledFixtureRunning && !executingRegistry) {',
        'route only the bounded Power Processor.step instructions through the exact manual guard')
    generated = replace_once(generated,
        '        boolean callReached = powerCallEntryCpu != null && powerHelperReturned;',
        '        boolean callReached = powerCallEntryCpu != null && powerHelperReturned;\n'
        '        boolean interpreterComplete = powerManualStarted && powerManualTopLevelSteps > 0\n'
        '            && powerManualGuardedInstructions > 0 && powerManualTerminalObserved\n'
        '            && powerC949TraceComplete && powerC949InstructionCount == 18;',
        'require a completed owner-guarded Processor.step trace before accepting the Power case')
    generated = replace_once(generated,
        '        boolean complete = callReached && traceComplete && providerReached && abi && globalSemantics\n'
        '            && powerC949TraceComplete && powerC949InstructionCount == 18 && powerManualTerminalObserved\n'
        '            && result == 0 && powerProviderOrder.equals(java.util.Arrays.asList("\\\"C949966C\\\"", "\\\"F6427665\\\"", "\\\"BA566CD0\\\""))\n'
        '            && error == null;',
        '        boolean complete = callReached && traceComplete && providerReached && abi && globalSemantics\n'
        '            && powerC949TraceComplete && powerC949InstructionCount == 18 && powerManualTerminalObserved\n'
        '            && interpreterComplete && result == 0 && powerProviderOrder.equals(java.util.Arrays.asList("\\\"C949966C\\\"", "\\\"F6427665\\\"", "\\\"BA566CD0\\\""))\n'
        '            && error == null;',
        'require witnessed provider order including the exact ThreadMan HLE dependency')
    generated = replace_once(generated,
        '            writer.println(",\\\"power_module\\\":" + powerModuleJson + ",\\\"vshbridge_module\\\":{\\\"import\\\":" + vshPowerImportJson + "}");',
        '            writer.println(",\\\"power_module\\\":" + powerModuleJson + ",\\\"vshbridge_module\\\":{\\\"c949_address\\\":" + json(hex(powerCallEntryAddress)) + ",\\\"c949_file_offset\\\":\\\"0x1830\\\",\\\"c949_raw_words\\\":[" + powerBridgeRawWordsJson() + "],\\\"import\\\":" + vshPowerImportJson + "}");',
        'include pinned source C949 body and resolved import ownership in the report')
    generated = replace_once(generated,
        '                + ",\\\"calls\\\":[" + join(callJson) + "],\\\"original_export_traces\\\":[" + join(originalExportTraces) + "]"',
        '                + ",\\\"calls\\\":[" + join(callJson) + "],\\\"original_export_traces\\\":[" + join(originalExportTraces) + "]"\n'
        '                + ",\\\"interpreter_execution\\\":{\\\"backend\\\":\\\"Processor.step on same scheduled RuntimeThread\\\",\\\"top_level_steps\\\":" + powerManualTopLevelSteps\n'
        '                + ",\\\"guarded_instruction_fetches_including_delay_slots\\\":[" + join(powerInterpreterTrace) + "],\\\"instruction_count\\\":" + powerManualGuardedInstructions\n'
        '                + ",\\\"c949_trace_complete\\\":" + powerC949TraceComplete + ",\\\"c949_instruction_count\\\":" + powerC949InstructionCount\n'
        '                + ",\\\"terminal_helper_observed_before_execution\\\":" + powerManualTerminalObserved\n'
        '                + ",\\\"complete\\\":" + (powerManualStarted && powerManualTerminalObserved && powerC949TraceComplete) + "}"',
        'report actual bounded interpreter steps and their individually guarded delay slots')
    generated = replace_once(generated,
        '        if (registryModule != null && registryModule.text_size > 0) {\n'
        '            long registryStart = registryModule.text_addr & 0xFFFFFFFFL;\n'
        '            long registryEnd = registryStart + registryModule.text_size - 1L;\n'
        '            if (lowest <= registryEnd && highest >= registryStart) return true;\n'
        '        }\n'
        '        return false;',
        '        if (registryModule != null && registryModule.text_size > 0) {\n'
        '            long registryStart = registryModule.text_addr & 0xFFFFFFFFL;\n'
        '            long registryEnd = registryStart + registryModule.text_size - 1L;\n'
        '            if (lowest <= registryEnd && highest >= registryStart) return true;\n'
        '        }\n'
        '        long powerStart = powerEntry & 0xFFFFFFFFL;\n'
        '        long powerEnd = powerStart + 12L;\n'
        '        if (powerEntry != 0 && lowest <= powerEnd && highest >= powerStart) return true;\n'
        '        return false;', 'allow compilation hooks over the four exact Power export instructions')

    # Keep the compiled/interpreted fence's existing instruction accounting and add no wider Power range.
    generated = generated.replace('POWER_SHA_PIN', POWER_PRX_SHA256)
    if 'power-wakeup'.replace('\\', '') not in generated or 'powerTraceJson()' not in generated:
        raise ValueError('Power-family transformation did not install its case/report path')
    changes += [
        'load exact owned power_01g.prx through pinned delayed Jpcsp loader without module_start',
        'prove the loaded C949 import and replace only its HLE-resolved Power stub with the owned relocated export',
        'record actual GetUserLevel raw result 4 separately from explicit dependency input 8',
        'capture actual four-instruction Power body and global store under the scheduled caller',
    ]
    return generated, changes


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


def prx_file_offset(loads: list[dict], address: int, length: int = 1) -> int:
    for segment in loads:
        start = segment['vaddr']
        if start <= address and address + length <= start + segment['filesz']:
            return segment['offset'] + address - start
    raise ValueError(f'PRX virtual range is not file-backed: 0x{address:x}+0x{length:x}')


def verify_power_prx(path: Path) -> dict:
    image = path.read_bytes()
    if digest(path).lower() != POWER_PRX_SHA256 or len(image) != 32458 or image[:6] != b'\x7fELF\x01\x01':
        raise ValueError('Owned power_01g.prx hash/length/ELF identity changed')
    phoff = struct.unpack_from('<I', image, 28)[0]
    phentsize, phnum = struct.unpack_from('<HH', image, 42)
    if phentsize != 32 or phnum > 32 or phoff + phentsize * phnum > len(image):
        raise ValueError('Owned Power ELF program-header bounds are invalid')
    loads = []
    for index in range(phnum):
        values = struct.unpack_from('<IIIIIIII', image, phoff + index * phentsize)
        if values[0] == 1:
            _, offset, vaddr, paddr, filesz, memsz, flags, align = values
            if offset + filesz > len(image) or filesz > memsz:
                raise ValueError(f'Power PT_LOAD[{index}] has invalid bounds')
            loads.append({'index': index, 'offset': offset, 'vaddr': vaddr, 'paddr': paddr,
                          'filesz': filesz, 'memsz': memsz, 'flags': flags, 'align': align})
    if loads != POWER_PT_LOADS:
        raise ValueError(f'Owned Power PT_LOAD headers changed: {loads!r}')
    module_info_offset = POWER_PT_LOADS[0]['paddr'] & 0x1FFFFFFF
    if module_info_offset + 56 > len(image):
        raise ValueError('Power module-info file pointer is outside the PRX')
    _, _, module_name, gp, export_start, export_end, import_start, import_end = struct.unpack_from(
        '<HH28sIIIII', image, module_info_offset)
    decoded_name = module_name.split(b'\0', 1)[0].decode('ascii', errors='strict')
    if decoded_name != 'scePower_Service':
        raise ValueError(f'Power module name changed: {decoded_name!r}')
    exports = []
    position = export_start
    while position < export_end:
        off = prx_file_offset(loads, position, 16)
        name_addr, version, attr, size, variable_count, function_count, resident = struct.unpack_from('<IHHBBHI', image, off)
        header_size = size * 4 if size > 4 else 16
        if size <= 0 or position + header_size > export_end:
            raise ValueError('Power export header has invalid size')
        name = 'scePower_Service'
        if name_addr:
            name_off = prx_file_offset(loads, name_addr, 1)
            end = image.find(b'\0', name_off, min(name_off + 64, len(image)))
            if end < 0:
                raise ValueError('Power export library name is unterminated')
            name = image[name_off:end].decode('ascii', errors='strict')
        count = function_count + variable_count
        resident_off = prx_file_offset(loads, resident, max(4, count * 4))
        nids = struct.unpack_from('<' + 'I' * count, image, resident_off) if count else ()
        function_off = resident_off + count * 4
        functions = struct.unpack_from('<' + 'I' * function_count, image, function_off) if function_count else ()
        for nid, address in zip(nids[:function_count], functions):
            if nid == POWER_EXPORT_NID:
                exports.append({'library': name, 'nid': f'0x{nid:08X}', 'relative_vaddr': address,
                                'file_offset': prx_file_offset(loads, address, 16)})
        position += header_size
    expected_export = {'library': 'scePower_driver', 'nid': '0xBA566CD0',
                       'relative_vaddr': POWER_EXPORT_RELATIVE_VADDR, 'file_offset': 0x2EAC}
    if exports != [expected_export]:
        raise ValueError(f'Power BA566CD0 export identity changed: {exports!r}')
    raw_words = struct.unpack_from('<IIII', image, 0x2EAC)
    if raw_words != POWER_EXPORT_WORDS:
        raise ValueError(f'Power BA566CD0 raw body changed: {raw_words!r}')
    return {'sha256': digest(path), 'bytes': len(image), 'module_name': decoded_name,
            'pt_loads': loads, 'export': expected_export,
            'raw_export_words': [f'0x{word:08X}' for word in raw_words],
            'loader_setup': 'pinned Jpcsp delayed load helper; module_start is not called'}


def verify_power_import(path: Path) -> dict:
    image = path.read_bytes()
    phoff = struct.unpack_from('<I', image, 28)[0]
    phentsize, phnum = struct.unpack_from('<HH', image, 42)
    loads = []
    for index in range(phnum):
        values = struct.unpack_from('<IIIIIIII', image, phoff + index * phentsize)
        if values[0] == 1:
            _, offset, vaddr, paddr, filesz, memsz, flags, align = values
            loads.append({'index': index, 'offset': offset, 'vaddr': vaddr, 'paddr': paddr,
                          'filesz': filesz, 'memsz': memsz, 'flags': flags, 'align': align})
    _, _, module_name, gp, export_start, export_end, import_start, import_end = struct.unpack_from(
        '<HH28sIIIII', image, 0x5DB0)
    if module_name.split(b'\0', 1)[0] != b'sceVshBridge_Driver':
        raise ValueError('VSH bridge module identity changed')
    matches = []
    position = import_start
    while position < import_end:
        off = prx_file_offset(loads, position, 20)
        name_addr, version, flags, size, vstub_size, import_count, nid_addr, text_addr = struct.unpack_from('<IHHBBHII', image, off)
        header_size = size * 4 if size > 4 else 20
        if size <= 0 or position + header_size > import_end:
            raise ValueError('VSH import header has invalid variable length')
        name_off = prx_file_offset(loads, name_addr, 1) if name_addr else None
        if name_off is not None:
            end = image.find(b'\0', name_off, min(name_off + 64, len(image)))
            if end < 0: raise ValueError('VSH import library name is unterminated')
            library = image[name_off:end].decode('ascii', errors='strict')
        else: library = 'sceVshBridge_Driver'
        nid_off = prx_file_offset(loads, nid_addr, import_count * 4) if import_count else 0
        for index in range(import_count):
            if struct.unpack_from('<I', image, nid_off + index * 4)[0] == POWER_EXPORT_NID:
                stub = text_addr + index * 8
                words = struct.unpack_from('<II', image, prx_file_offset(loads, stub, 8))
                matches.append({'owner_module': 'sceVshBridge_Driver', 'library': library,
                                'nid': f'0x{POWER_EXPORT_NID:08X}', 'relative_vaddr': stub,
                                'file_offset': prx_file_offset(loads, stub, 8),
                                'raw_words': [f'0x{word:08X}' for word in words]})
        position += header_size
    expected = {'owner_module': 'sceVshBridge_Driver', 'library': 'scePower_driver',
                'nid': '0xBA566CD0', 'relative_vaddr': POWER_IMPORT_RELATIVE_VADDR,
                'file_offset': 0x5A00, 'raw_words': ['0x03E00008', '0x00000000']}
    if matches != [expected]:
        raise ValueError(f'VSH BA566CD0 import table changed: {matches!r}')
    bridge_words = struct.unpack_from('<' + 'I' * len(POWER_BRIDGE_WORDS), image, POWER_BRIDGE_FILE_OFFSET)
    if bridge_words != POWER_BRIDGE_WORDS:
        raise ValueError(f'VSH C949966C source body changed: {bridge_words!r}')
    if POWER_BRIDGE_FILE_OFFSET != 0xA0 + POWER_BRIDGE_RELATIVE_VADDR:
        raise ValueError('VSH C949 source file offset no longer maps through PT_LOAD0')
    return {'import': expected,
            'c949_export': {'owner_module': 'sceVshBridge_Driver', 'library': 'sceVshBridge',
                'nid': '0xC949966C', 'relative_vaddr': POWER_BRIDGE_RELATIVE_VADDR,
                'file_offset': POWER_BRIDGE_FILE_OFFSET,
                'raw_words': [f'0x{word:08X}' for word in bridge_words]}}


def verify_get_user_level(source: Path) -> str:
    path = source / 'src/jpcsp/HLE/modules/ThreadManForUser.java'
    if digest(path).lower() != THREADMAN_SHA256:
        raise ValueError('Pinned ThreadManForUser source changed')
    text = path.read_text(encoding='utf-8')
    pattern = re.compile(r'@HLEFunction\(nid\s*=\s*0xF6427665[^)]*\)\s*public\s+int\s+sceKernelGetUserLevel\(\)\s*\{\s*return\s+4\s*;\s*\}', re.S)
    if not pattern.search(text):
        raise ValueError('Pinned Jpcsp GetUserLevel no longer has the reviewed constant-4 body')
    return digest(path)


def verify_power_sources(source: Path) -> dict[str, str]:
    observed = {}
    for relative, expected in POWER_SOURCE_PINS.items():
        path = source / relative
        actual = digest(path).lower()
        if actual != expected:
            raise ValueError(f'Pinned Power setup dependency source changed: {relative}')
        observed[relative] = actual
    return observed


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
    power_source_pins = verify_power_sources(source) if args.family == 'power-wakeup' else None
    prx_input = inputs / 'flash0-decrypted' / 'kd' / 'vshbridge.prx'
    prx = verify_prx(prx_input)
    power_prx_input = inputs / 'flash0-decrypted' / 'kd' / 'power_01g.prx'
    power_prx = verify_power_prx(power_prx_input) if args.family == 'power-wakeup' else None
    power_import = verify_power_import(prx_input) if args.family == 'power-wakeup' else None
    flash1_input = inputs / 'hardware-660me-flash1-02' / 'flash1'
    if not flash1_input.is_dir():
        raise ValueError('Pinned private flash1 input is absent')

    if args.family == 'power-wakeup':
        fixture_source, transformation = transform_power_fixture(
            template_path.read_text(encoding='utf-8'), user_level, args.inject_power_target_mismatch)
    else:
        fixture_source, transformation = transform_fixture(template_path.read_text(encoding='utf-8'), user_level)
    staged_source = out / 'generated' / 'RegistrySubsystemReference.java'
    write_text(staged_source, fixture_source)
    receipt = {
        'schema': 'psprecomp.vshbridge.original-export-reference-receipt.v1',
        'family': args.family,
        'status': 'building', 'mode': 'deny-suspend-dispatch' if args.deny_suspend_dispatch else
                  'inject-helper-word-mismatch' if args.inject_helper_word_mismatch else
                  'inject-power-target-mismatch' if args.inject_power_target_mismatch else 'positive',
        'command': sys.argv, 'output': str(out), 'reference_root': str(args.reference_root),
        'runner_sha256': digest(Path(__file__)),
        'source_revision': manifest['source_revision'], 'base_jar_sha256': digest(source / 'bin/jpcsp.jar'),
        'build_helper_sha256': digest(helper_path), 'build_helper_identity_required': BUILD_HELPER_SHA256,
        'template_path': str(template_path), 'template_sha256': digest(template_path),
        'generated_fixture_path': str(staged_source), 'generated_fixture_sha256': digest(staged_source),
        'fixture_transformations': transformation, 'rtc_runner_sha256': digest(rtc_runner_path),
        'original_prx_path': str(prx_input), 'original_prx': prx,
        'power_prx_path': str(power_prx_input) if power_prx is not None else None,
        'power_prx': power_prx,
        'vshbridge_power_import': power_import,
        'power_setup_source_pins': power_source_pins,
        'caller_profile': 'vsh-created-worker',
        'requested_thread_attribute': '0x00104000',
        'get_user_level_dependency': {'nid': '0xF6427665', 'provider': 'ThreadManForUser.sceKernelGetUserLevel',
            'pinned_source_sha256': threadman_sha, 'pinned_jpcsp_method_result': 4,
            'explicit_fixture_input_before_original_branch': user_level,
            'attribute_derived_or_original_threadman_claim': False},
        'dispatch_dependencies': [{'nid': f'0x{SUSPEND_DISPATCH_NID:08X}', 'provider': 'ThreadManForUser.sceKernelSuspendDispatchThread'},
                                  {'nid': f'0x{RESUME_DISPATCH_NID:08X}', 'provider': 'ThreadManForUser.sceKernelResumeDispatchThread'}],
        'callback_id_0x122_is_opaque_input': True, 'callback_identity_qualified': False,
        'module_start_invoked': False, 'initial_table_must_be_loader_zeroed': args.family == 'registration',
        'power_module_start_invoked': False if power_prx is not None else None,
        'power_dependency_setup': 'pinned Jpcsp delayedKernelLoadModuleNow reflection call; same Loader, UID, SysMem and NIDMapper domain; no module_start' if power_prx is not None else None,
        'get_user_level_result_and_input_are_distinct': args.family == 'power-wakeup',
        'permission_profile': 'pinned ThreadMan HLE returns raw 4; fixture provider hook explicitly supplies 8 before original C949 branch' if args.family == 'power-wakeup' else None,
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
    staged_power_prx = None
    if args.family == 'power-wakeup':
        power_kd = work / 'flash0' / 'kd'
        power_kd.mkdir(parents=True)
        staged_power_prx = power_kd / 'power_01g.prx'
        shutil.copyfile(power_prx_input, staged_power_prx)
        if digest(staged_power_prx).lower() != POWER_PRX_SHA256:
            raise ValueError('Staged Power PRX differs from the owned input')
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
                    'staged_prx_sha256': digest(staged_prx),
                    'staged_power_prx_path': str(staged_power_prx) if staged_power_prx else None,
                    'staged_power_prx_sha256': digest(staged_power_prx) if staged_power_prx else None})
    report_path = out / 'reference.json'
    command = helper.java_base(args.jdk, source, classes, cp, out, out / 'tmp')
    command += ['-Dpsprecomp.registry.output=' + str(report_path), '-Dpsprecomp.registry.sha256=' + PRX_SHA256,
                '-Dpsprecomp.registry.mode=scheduled', '-Dpsprecomp.registry.case=' + ('power-wakeup' if args.family == 'power-wakeup' else 'rtc-callback'),
                '-Dpsprecomp.registry.caller_profile=vsh-created-worker',
                '-Dpsprecomp.registry.trace_limit=1000000', '-Dpsprecomp.registry.user_level=' + str(user_level)]
    if args.deny_suspend_dispatch:
        command.append(f'-Dpsprecomp.registry.deny_nid=0x{SUSPEND_DISPATCH_NID:08X}')
    if args.inject_helper_word_mismatch:
        command.append('-Dpsprecomp.registry.inject_helper_word_mismatch=true')
    if args.inject_power_target_mismatch:
        command.append('-Dpsprecomp.registry.inject_power_target_mismatch=true')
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
        receipt['power_calls'] = observed.get('power_calls')
        receipt['power_trace'] = observed.get('power_trace')
        receipt['power_module_runtime'] = observed.get('power_module')
        receipt['vshbridge_module_runtime'] = observed.get('vshbridge_module')
        receipt['provider_order'] = observed.get('provider_order')
        receipt['original_export_traces'] = observed.get('original_export_traces')
        receipt['graphics'] = observed.get('graphics')

    if args.family == 'power-wakeup' and args.inject_power_target_mismatch:
        providers = (observed or {}).get('provider_calls') or []
        target_witnesses = [x for x in (observed or {}).get('calls', [])
                            if x.get('case') == 'power_import_resolution_witness']
        rejected = observed is not None and observed.get('status') == 'error'
        negative_ok = (rejected and java_code == 2 and not timed_out
                       and 'dependency jump target is not the registered HLE provider' in (observed or {}).get('error', '')
                       and len(target_witnesses) == 1 and target_witnesses[0].get('target')
                       and not providers and not (observed or {}).get('original_export_traces')
                       and not (observed or {}).get('power_calls'))
    elif args.deny_suspend_dispatch:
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
    elif args.family == 'registration' and args.inject_helper_word_mismatch:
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
    elif args.family == 'power-wakeup' and args.inject_helper_word_mismatch:
        rejected = observed is not None and observed.get('status') == 'error'
        events = (observed or {}).get('calls', [])
        injected = [x for x in events if x.get('case') == 'authored_helper_word_corruption_injected']
        provider_events = (observed or {}).get('provider_calls') or []
        expected_error_prefix = 'fixture MIPS helper differs from its hash-bound instruction at '
        negative_ok = (rejected and java_code == 2 and not timed_out and len(injected) == 1
                       and injected[0].get('expected') != injected[0].get('actual')
                       and (observed or {}).get('error', '').startswith(expected_error_prefix)
                       and not provider_events and not (observed or {}).get('original_export_traces')
                       and not (observed or {}).get('power_calls'))
    elif args.family == 'power-wakeup':
        calls = (observed or {}).get('power_calls') or []
        providers = (observed or {}).get('provider_calls') or []
        get_user_level_enters = [x for x in providers if x.get('phase') == 'enter' and x.get('nid') == '0xf6427665']
        get_user_level_raw = [x for x in providers if x.get('phase') == 'return' and x.get('nid') == '0xf6427665']
        get_user_level_input = [x for x in providers if x.get('phase') == 'explicit_get_user_level_fixture_input']
        power = (observed or {}).get('power_module') or {}
        imported = ((observed or {}).get('vshbridge_module') or {}).get('import') or {}
        trace = (observed or {}).get('power_trace') or {}
        interpreter = (observed or {}).get('interpreter_execution') or {}
        bridge = (observed or {}).get('vshbridge_module') or {}
        call = calls[0] if len(calls) == 1 else {}
        entry = call.get('entry') or {}; returned = call.get('return') or {}
        argument_tuple = call.get('args') == ['0x00000028', '0x00000000', '0x00000000', '0x00000000', '0x00000000']
        expected_loaded = trace.get('loaded_words')
        c949_traces = [x for x in (observed or {}).get('original_export_traces', [])
                       if x.get('export') == 'original.sceVshBridge.C949966C']
        c949 = c949_traces[0] if len(c949_traces) == 1 else {}
        c949_instructions = c949.get('instructions') or []
        c949_address = int(bridge.get('c949_address', '0'), 16)
        c949_expected_offsets = list(range(0, 0x48, 4))
        c949_raw = bridge.get('c949_raw_words') or []
        c949_path_ok = (len(c949_instructions) == 18 and len(c949_raw) == 22
            and c949.get('instruction_count') == 18 and c949.get('trace_truncated') is False
            and [int(x.get('pc', '0'), 16) - c949_address for x in c949_instructions] == c949_expected_offsets
            and all(x.get('instruction_class') == 'Processor.step'
                    and x.get('opcode') == x.get('memory_word') for x in c949_instructions))
        if c949_path_ok:
            for index, instruction in enumerate(c949_instructions):
                actual_word = int(instruction['memory_word'], 16)
                source_word = int(c949_raw[index], 16)
                if index in (4, 10):
                    target_address = (c949_address + index * 4 + 4) & 0xF0000000 | ((actual_word & 0x03FFFFFF) << 2)
                    expected_target = int(imported.get('address', '0'), 16) if index == 10 else next(
                        (int(x.get('stub', '0'), 16) for x in (observed or {}).get('imports', [])
                         if x.get('nid') == '0xf6427665' and x.get('library') == 'ThreadManForKernel'), 0)
                    c949_path_ok = c949_path_ok and (actual_word >> 26) == 3 and target_address == expected_target
                else:
                    c949_path_ok = c949_path_ok and actual_word == source_word
        power_segment_matches = []
        export = power.get('export') or {}
        global_state = power.get('global') or {}
        power_text = power.get('text') or {}
        power_pt_loads = power.get('pt_loads') or []
        loaded_export_words_ok = isinstance(expected_loaded, list) and len(expected_loaded) == 4
        global_derived_address = None
        if loaded_export_words_ok:
            loaded_words_int = [int(x, 16) for x in expected_loaded]
            low = loaded_words_int[3] & 0xFFFF
            if low & 0x8000: low -= 0x10000
            global_derived_address = (((loaded_words_int[0] & 0xFFFF) << 16) + low) & 0xFFFFFFFF
            loaded_export_words_ok = ((loaded_words_int[0] >> 26) == 0x0F
                and ((loaded_words_int[0] >> 16) & 31) == 3 and loaded_words_int[1] == 0x00001021
                and loaded_words_int[2] == 0x03E00008 and (loaded_words_int[3] >> 26) == 0x2B
                and ((loaded_words_int[3] >> 21) & 31) == 3 and ((loaded_words_int[3] >> 16) & 31) == 4)
        if global_derived_address is not None:
            target = int(global_state.get('address', '0'), 16)
            for segment in power_pt_loads:
                start = int(segment.get('start', '0'), 16)
                size = int(segment.get('size', '0'), 16)
                if start <= target and target + 4 <= start + size:
                    power_segment_matches.append(segment)
        power_owner_ok = (global_derived_address is not None
            and int(global_state.get('address', '0'), 16) == global_derived_address
            and len(power_segment_matches) == 1
            and global_state.get('segment_index') == power_segment_matches[0].get('index')
            and global_state.get('segment_start') == power_segment_matches[0].get('start')
            and global_state.get('segment_size') == power_segment_matches[0].get('size'))
        power_export_ok = (int(export.get('address', '0'), 16) ==
            (int(power_text.get('start', '0'), 16) + int(export.get('relative_vaddr', '0'), 16)) & 0xFFFFFFFF
            and export.get('file_offset') == '0x2EAC' and export.get('relative_vaddr') == '0x2E0C'
            and [int(word, 16) for word in export.get('raw_prx_words', [])]
                == [0x3C030000, 0x00001021, 0x03E00008, 0xAC640298])
        dependency_witnesses = [x for x in (observed or {}).get('calls', [])
            if x.get('case') == 'interpreter_routed_hle_dependency' and x.get('nid') == '0xF6427665']
        positive_ok = bool(observed is not None and observed.get('status') == 'complete' and java_code == 0 and not timed_out
            and len(calls) == 1 and call.get('nid') == '0xC949966C' and argument_tuple
            and entry.get('user_level') == 8 and entry.get('user_level_provider_raw_result') == 4
            and entry.get('caller_attr') == '0x00105000' and int(entry.get('caller_uid', '0'), 16) > 0
            and returned.get('result') == '0x00000000' and returned.get('global_before') == power.get('global', {}).get('pre_write_word')
            and returned.get('global_after') == '0x00000028' and returned.get('same_cpu') is True
            and returned.get('same_thread_uid') is True and returned.get('sp_preserved') is True
            and returned.get('gp_preserved') is True and returned.get('k1_preserved') is True
            and returned.get('callee_saved_preserved') is True
            and returned.get('continuation', {}).get('expected') == returned.get('continuation', {}).get('actual')
            and len(get_user_level_enters) == 1 and len(get_user_level_raw) == 1 and len(get_user_level_input) == 1
            and get_user_level_raw[0].get('result') == '0x00000004'
            and get_user_level_input[0].get('raw_pinned_jpcsp_result') == 4
            and get_user_level_input[0].get('supplied_before_original_branch') == 8
            and (observed or {}).get('provider_order') == ['C949966C', 'F6427665', 'BA566CD0']
            and len(dependency_witnesses) == 1 and dependency_witnesses[0].get('stub')
            and dependency_witnesses[0].get('raw_result') == '0x00000004'
            and dependency_witnesses[0].get('effective_input') == '0x00000008'
            and dependency_witnesses[0].get('caller_uid') == entry.get('caller_uid')
            and trace.get('trace_complete') is True and expected_loaded == trace.get('executed_words')
            and [int(address, 16) for address in trace.get('instruction_addresses', [])]
                == [(int(trace.get('entry', '0'), 16) + offset) & 0xFFFFFFFF for offset in (0, 4, 8, 12)]
            and power.get('prx_sha256') == POWER_PRX_SHA256 and power_export_ok and loaded_export_words_ok and power_owner_ok
            and imported.get('owner_module') == 'sceVshBridge_Driver' and imported.get('resolved_target') == power.get('export', {}).get('address')
            and int(imported.get('address', '0'), 16)
                == (int((observed or {}).get('module', {}).get('text_start', '0'), 16) + 0x5960) & 0xFFFFFFFF
            and imported.get('stub_vaddr') == '0x5960' and imported.get('stub_file_offset') == '0x5A00'
            and c949_path_ok and interpreter.get('complete') is True
            and interpreter.get('c949_trace_complete') is True and interpreter.get('c949_instruction_count') == 18
            and interpreter.get('terminal_helper_observed_before_execution') is True
            and observed.get('scheduled_thread', {}).get('requested_profile_observed') is True
            and observed.get('graphics', {}).get('rejected_calls') == 0)
        negative_ok = positive_ok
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
    receipt['contract_matched'] = accepted and not args.deny_suspend_dispatch and not args.inject_helper_word_mismatch and not args.inject_power_target_mismatch
    receipt['expected_negative_matched'] = accepted if (args.deny_suspend_dispatch or args.inject_helper_word_mismatch or args.inject_power_target_mismatch) else None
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
