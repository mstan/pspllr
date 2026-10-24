# SPDX-License-Identifier: GPL-3.0-or-later
"""Bounded original model getter at the existing natural VSH boundary."""
import hashlib
from pathlib import Path
import subprocess

BASE_REVISION='a45dff52958cf49446c01b6151d9cc9c79ac8386'
BASE_SHA='4975ea92c33f945fbb7d1a9affb77b3a0591232db9ceb538cfd7ff3325d43d89'


def base_bytes(name,expected):
    # Read immutable committed inputs, preserving the owner's parked SysMem WIP.
    root=Path(__file__).resolve().parents[3]
    git='C:/Program Files/Git/mingw64/bin/git.exe'
    raw=subprocess.check_output([git,'-C',str(root),'show',BASE_REVISION+':tools/pspref/sysmem/'+name])
    if hashlib.sha256(raw).hexdigest()!=expected:raise ValueError('Committed model driver base changed')
    return raw


def replace(s,old,new):
    if s.count(old)!=1:raise ValueError('Model reference anchor differs: '+old[:70])
    return s.replace(old,new)


def source():
    s=base_bytes('SysMemContractReference.java',BASE_SHA).decode('utf-8')
    s=replace(s,'    private static final int ALLOC = 0x237DBD4F;',
              '    private static final int MODEL = 0x864EBFD7;\n    private static final int ALLOC = 0x237DBD4F;')
    s=replace(s,'int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST };',
              'int[] wanted = { 0x6373995D, 0x07C586A1, 0x458A70B5, 0xDA07DC6E, 0x4823B9D9, 0x864EBFD7 };')
    s=replace(s,'if (exports.size() != wanted.length) throw new IllegalStateException("SysMem exports missing");',
              'if (exports.isEmpty()) throw new IllegalStateException("Original model aliases missing");')
    s=replace(s,'    private static int instructions;',
              '    private static int instructions;\n    private static final List<String> originalTrace = new ArrayList<String>();')
    s=replace(s,'        int page = physical & ~0xFFF;',r'''
        int word = Memory.getInstance().internalRead32(pc);
        if (word != opcode) throw new IllegalStateException("Original model instruction differs from RAM");
        int op = opcode >>> 26;
        String load = "null";
        if (op == 35) {
            int address = processor.cpu.getRegister((opcode >>> 21) & 31) + (short)opcode;
            if (!ram(address, 4)) throw new IllegalStateException("Model getter load left kernel RAM");
            load = "{\"address\":" + "\"" + hex(address) + "\",\"value\":\""
                + hex(Memory.getInstance().internalRead32(address)) + "\"}";
        }
        originalTrace.add("{\"pc\":\"" + hex(pc) + "\",\"opcode\":\"" + hex(opcode)
            + "\",\"memory_word\":\"" + hex(word) + "\",\"load\":" + load + "}");
        int page = physical & ~0xFFF;''')
    s=replace(s,'        instructions = 0;','        instructions = 0;\n        originalTrace.clear();')
    s=replace(s,'boolean preserved = cpu._sp == saved._sp && cpu._gp == saved._gp && cpu._fp == saved._fp;',
              'boolean preserved = cpu._sp == saved._sp && cpu._gp == saved._gp && cpu._fp == saved._fp && cpu._k1 == saved._k1;')
    s=replace(s,'+ ",\\\"pages\\\":{" + pageJson + "}}");',
              '+ ",\\\"pages\\\":{" + pageJson + "},\\\"trace\\\":[" + String.join(",", originalTrace) + "]}");')
    begin=s.index('    private static void run()')
    end=s.index('    public static void boundary(',begin)
    s=s[:begin]+'''    private static void run() throws Exception {
        resolve();
        CpuState cpu = Emulator.getProcessor().cpu;
        boundarySp = cpu._sp; boundaryK1 = cpu._k1;
        for (int nid : exports.keySet()) {
            call("model.original.first", nid);
            call("model.original.repeat", nid);
        }
    }

'''+s[end:]
    s=s.replace('psprecomp.sysmem.reference.v1','psprecomp.hardware-model.reference.v1')
    marker='            writer.print("],\\\"memory_checks\\\":[");'
    s=replace(s,marker,'            writer.print("],\\\"bootstrap_model\\\":" + jpcsp.hardware.Model.getModel() + ",\\\"memory_checks\\\":[");')
    return s
