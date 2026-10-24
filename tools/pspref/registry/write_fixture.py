# SPDX-License-Identifier: GPL-3.0-or-later
"""Extend the guarded original key caller with reached integer write/flush calls."""
import hashlib
import importlib.util
from pathlib import Path

BASE=Path(__file__).with_name('key_fixture.py')
BASE_SHA='e071f8039d1f88e66d4a0116720de0fb2b9cbc8ad35409da9d35376438553758'


def replace(source,old,new):
    if source.count(old)!=1:raise ValueError('Writer fixture anchor differs: '+old[:100])
    return source.replace(old,new)


def source():
    if hashlib.sha256(BASE.read_bytes()).hexdigest()!=BASE_SHA:
        raise ValueError('Original key fixture identity changed')
    spec=importlib.util.spec_from_file_location('registry_writer_key_base',BASE)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    s=module.source().replace('exh_mode','slideshow_speed').replace('/CONFIG/SYSTEM','/CONFIG/PHOTO')
    setup='        if (!registryInitGatePassed && "open".equals(marker.kind)) {\n'
    s=replace(s,setup,setup+'''        String disk = System.getProperty("psprecomp.registry.flash1_mount");
        File privateFlash = new File(disk).getAbsoluteFile();
        if (!privateFlash.isDirectory() || !new File(privateFlash, "registry/system.dreg").isFile())
            throw new IllegalStateException("Private Registry VFS input missing");
        Modules.IoFileMgrForUserModule.getVirtualFileSystemManager().register("flash1",
            new jpcsp.HLE.VFS.local.LocalVirtualFileSystem(privateFlash.getPath(), false));
''')
    s=replace(s,'    private static final int KEY_VALUE_NID = 0x30BE0259;\n',
        '''    private static final int KEY_VALUE_NID = 0x30BE0259;
    private static final int SET_NID = 0x17768E14, FLUSH_CATEGORY_NID = 0x0D69BF40, FLUSH_REGISTRY_NID = 0x39461B4D;
    private static int setEntry, flushCategoryEntry, flushRegistryEntry;
    private static final int WRITE_VALUE = (int)Long.parseLong(System.getProperty("psprecomp.registry.write_value", "0"), 16);
''')
    s=replace(s,'            activeProviderEntryCpu = cpuStateJson(compiledCpu);\n',r'''            activeProviderEntryCpu = cpuStateJson(compiledCpu);
            if ("sceIoOpen".equals(call.function.getFunctionName()) || "sceIoIoctl".equals(call.function.getFunctionName())) {
                jpcsp.HLE.modules.IoFileMgrForUser.IoInfo info = Modules.IoFileMgrForUserModule.fileIds.get(cpu.getRegister(4));
                jpcsp.HLE.VFS.IVirtualFileSystem configured = Modules.IoFileMgrForUserModule.getVirtualFileSystemManager().getVirtualFileSystem("flash1:/registry/system.dreg", null);
                callJson.add("{\"case\":\"writer_file_backend_entry\",\"method\":" + json(call.function.getFunctionName())
                    + ",\"path\":" + ("sceIoOpen".equals(call.function.getFunctionName()) ? json(Utilities.readStringNZ(cpu.getRegister(4), 256)) : "null")
                    + ",\"t0\":" + json(hex(cpu.getRegister(8))) + ",\"t1\":" + json(hex(cpu.getRegister(9)))
                    + ",\"same_io_module\":" + (call.function.getHLEModule() == Modules.IoFileMgrForUserModule)
                    + ",\"configured_vfs\":" + json(configured == null ? null : configured.getClass().getName())
                    + ",\"file_backend\":" + json(info == null || info.vFile == null ? null : info.vFile.getClass().getName()) + "}");
            }
''')
    s=replace(s,'            keyValueEntry = export(KEY_VALUE_NID, "sceRegGetKeyValueByName");\n',
        '''            keyValueEntry = export(KEY_VALUE_NID, "sceRegGetKeyValueByName");
            setEntry = export(SET_NID, "sceRegSetKeyValue");
            flushCategoryEntry = export(FLUSH_CATEGORY_NID, "sceRegFlushCategory");
            flushRegistryEntry = export(FLUSH_REGISTRY_NID, "sceRegFlushRegistry");
''')
    begin='        } else if ("key-info".equals(marker.kind) || "key-value".equals(marker.kind)) {\n'
    s=replace(s,begin,'''        } else if ("key-write".equals(marker.kind)) {
            param = args[1]; output = args[2];
            if (args[0] != Memory.getInstance().read32(cpu._sp + CATEGORY_OUTPUT_OFFSET)
                    || param != cpu._sp + marker.paramOffset || output != cpu._sp + marker.outputOffset
                    || args[3] != 4 || !"slideshow_speed".equals(Utilities.readStringNZ(param, 64))
                    || !callerMemoryWindow(param - 16, 0x148) || Memory.getInstance().read32(output) != WRITE_VALUE) {
                failScheduled("original Registry write input differs from authored integer caller"); return false;
            }
            windowAddress = param - 16;
            paramBefore = readBytes(param, "slideshow_speed".length() + 1);
            windowBefore = readBytes(windowAddress, 0x148);
        } else if ("category-flush".equals(marker.kind) || "registry-flush".equals(marker.kind)) {
            boolean category = "category-flush".equals(marker.kind);
            int offset = category ? CATEGORY_OUTPUT_OFFSET : helperOutputOffset;
            windowAddress = cpu._sp + (category ? CATEGORY_PATH_OFFSET - 16 : 0);
            if (args[0] != Memory.getInstance().read32(cpu._sp + offset)
                    || !callerMemoryWindow(windowAddress, 0x148)) {
                failScheduled("original Registry flush handle/window differs from authored caller"); return false;
            }
            windowBefore = readBytes(windowAddress, 0x148);
'''+begin)
    end='        } else if ("key-info".equals(marker.kind)) {\n'
    s=replace(s,end,r'''        } else if ("key-write".equals(marker.kind) || "category-flush".equals(marker.kind) || "registry-flush".equals(marker.kind)) {
            byte[] after = readBytes(active.windowAddress, 0x148);
            if ("key-write".equals(marker.kind)) {
                int offset = active.output - active.windowAddress;
                inputJson = "{\"key\":\"slideshow_speed\",\"key_before_hex\":" + json(bytesHex(active.paramBefore))
                    + ",\"key_after_hex\":" + json(bytesHex(readBytes(active.param, active.paramBefore.length)))
                    + ",\"value_address\":" + json(hex(active.output))
                    + ",\"before_hex\":" + json(bytesHex(active.windowBefore, offset, 4))
                    + ",\"after_hex\":" + json(bytesHex(after, offset, 4)) + "}";
            }
            guardsJson = "{\"window_address\":" + json(hex(active.windowAddress)) + ",\"window_length\":328"
                + ",\"before_hex\":" + json(bytesHex(active.windowBefore)) + ",\"after_hex\":" + json(bytesHex(after)) + "}";
'''+end)
    s=replace(s,'    private static String operationExportName(OperationMarker marker) {\n',
        '''    private static String operationExportName(OperationMarker marker) {
        if ("key-write".equals(marker.kind)) return "sceRegSetKeyValue";
        if ("category-flush".equals(marker.kind)) return "sceRegFlushCategory";
        if ("registry-flush".equals(marker.kind)) return "sceRegFlushRegistry";
''')
    s=replace(s,'    private static int operationExportNid(OperationMarker marker) {\n',
        '''    private static int operationExportNid(OperationMarker marker) {
        if ("key-write".equals(marker.kind)) return SET_NID;
        if ("category-flush".equals(marker.kind)) return FLUSH_CATEGORY_NID;
        if ("registry-flush".equals(marker.kind)) return FLUSH_REGISTRY_NID;
''')
    marker='    private static int[] makeKeyReadHelper(int address, int moduleStart, int open, int close,\n'
    s=replace(s,marker,'''    private static void emitMutationCall(List<Integer> words, int address, String kind, String label,
            int entry, int resultOffset, int conditionResult) {
        boolean write = "key-write".equals(kind);
        int handleOffset = "registry-flush".equals(kind) ? helperOutputOffset : CATEGORY_OUTPUT_OFFSET;
        emit(words, mipsI(35, 29, 4, handleOffset));
        emit(words, mipsI(9, write ? 29 : 0, 5, write ? 0x240 : 0));
        emit(words, mipsI(9, write ? 29 : 0, 6, write ? 0x300 : 0));
        emit(words, mipsI(9, 0, 7, write ? 4 : 0));
        emitAddress(words, 25, entry);
        int callPc = address + words.size() * 4;
        OperationMarker marker = new OperationMarker(label, kind, 0x240, 0x300, 4, "category_open_a");
        operationCallMarkers.put(callPc, marker);
        emit(words, mipsR(25, 0, 31, 0, 9)); emit(words, 0);
        operationResumeMarkers.put(address + words.size() * 4, marker);
        emit(words, mipsI(43, 29, 2, resultOffset));
        operationPlansAdd(label, "original.sceRegGetKeyInfoByName.slideshow_speed", conditionResult);
    }

'''+marker)
    insert='''        emitKeyValueCall(words, address, keyValue,
            "original.sceRegGetKeyValueByName.slideshow_speed.small_capacity", 0x240, 0x300, 2, smallResult,
'''
    s=replace(s,insert,'''        if (!Boolean.getBoolean("psprecomp.registry.write_read_only")) {
            for (int extra : new int[] { 0x728, 0x72C, 0x730, 0x734, 0x738 }) {
                emitAddress(words, 9, 0xDEADBEEF); emit(words, mipsI(43, 29, 9, extra));
            }
            emitAddress(words, 9, WRITE_VALUE); emit(words, mipsI(43, 29, 9, 0x300));
            emitMutationCall(words, address, "key-write", "original.sceRegSetKeyValue.slideshow_speed", setEntry, 0x728, infoResult);
            emitAddress(words, 9, 0xA55AA501); emit(words, mipsI(43, 29, 9, 0x2C0));
            emitKeyValueCall(words, address, keyValue, "original.sceRegGetKeyValueByName.slideshow_speed.after_set",
                0x240, 0x2C0, 4, 0x734, "original.sceRegGetKeyInfoByName.slideshow_speed", infoResult);
            emitMutationCall(words, address, "category-flush", "original.sceRegFlushCategory.slideshow_speed", flushCategoryEntry, 0x72C, infoResult);
            emitMutationCall(words, address, "registry-flush", "original.sceRegFlushRegistry.slideshow_speed", flushRegistryEntry, 0x730, infoResult);
            emitAddress(words, 9, 0xA55AA501); emit(words, mipsI(43, 29, 9, 0x2C0));
            emitKeyValueCall(words, address, keyValue, "original.sceRegGetKeyValueByName.slideshow_speed.after_flush",
                0x240, 0x2C0, 4, 0x738, "original.sceRegGetKeyInfoByName.slideshow_speed", infoResult);
        }
        emitAddress(words, 9, 0xA55AA502); emit(words, mipsI(43, 29, 9, 0x300));
'''+insert)
    return s
