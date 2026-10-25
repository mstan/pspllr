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


def source(boundary='vsh',partition_info=False,memory_cases=False,memory_free_bytes=0):
    s=base_bytes('SysMemContractReference.java',BASE_SHA).decode('utf-8')
    s=replace(s,'    private static int instructions;',r'''
    private static final List<String> bootstrapStages = new ArrayList<String>();
    public static synchronized void bootstrapStage(String stage, int first, int second) {
        if (OUTPUT == null) return;
        if (!stage.matches("[a-z0-9-]+") || bootstrapStages.size() >= 32)
            throw new IllegalStateException("Invalid or excessive bootstrap observation");
        bootstrapStages.add("{\"stage\":\"" + stage + "\",\"first\":\"" + hex(first)
            + "\",\"second\":\"" + hex(second) + "\"}");
        try {
            PrintWriter writer = new PrintWriter(OUTPUT + ".bootstrap.json", "UTF-8");
            writer.println("{\"schema\":\"psprecomp.hardware-model.bootstrap.v1\",\"stages\":["
                + String.join(",", bootstrapStages) + "]}");
            writer.close();
        } catch (Exception error) {
            throw new IllegalStateException("Bootstrap observation failed", error);
        }
    }
    private static int instructions;''')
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
    if boundary=='sysmem-ready':
        s=replace(s,'!"vsh_module.module_start".equals(name)',
                  '!"sceInterruptManager.module_bootstart".equals(name)')
    elif boundary!='vsh':raise ValueError('Unknown original model boundary')
    if partition_info or memory_cases:
        s=replace(s,'0x4823B9D9, 0x864EBFD7 };','0x4823B9D9, 0x864EBFD7, 0xC4EEAF20 };')
        s=replace(s,'        for (int nid : exports.keySet()) {',
                  '        for (int nid : exports.keySet()) {\n            if (nid == 0xC4EEAF20) continue;')
        s=replace(s,'            call("model.original.repeat", nid);\n        }',
                  '            call("model.original.repeat", nid);\n        }\n        observePartitions();')
        method=r'''
    private static final List<String> partitionQueries = new ArrayList<String>();
    private static void observePartitions() {
        if (!exports.containsKey(0xC4EEAF20)) throw new IllegalStateException("Original partition query missing");
        Processor processor = Emulator.getProcessor();
        CpuState saved = new CpuState(processor.cpu);
        Memory memory = Memory.getInstance();
        int scratch = saved._sp - 128, info = scratch + 8;
        byte[] original = new byte[32];
        for (int i=0;i<original.length;i++) original[i]=(byte)memory.read8(scratch+i);
        try {
            processor.cpu._sp -= 256;
            for (int partition=0;partition<=12;partition++) {
                for(int i=0;i<32;i++)memory.write8(scratch+i,(byte)0xA5);
                memory.write32(info,16);
                int index = calls.size();
                call("partition.observe."+partition,0xC4EEAF20,partition,info);
                String observation = calls.remove(index);
                StringBuilder words = new StringBuilder();
                for(int i=0;i<4;i++) {
                    if(i!=0)words.append(',');
                    words.append('"').append(hex(memory.read32(info+i*4))).append('"');
                }
                boolean guards = true;
                for(int i=0;i<8;i++)guards &= memory.read8(scratch+i)==0xA5 && memory.read8(info+16+i)==0xA5;
                partitionQueries.add("{\"partition\":"+partition+",\"call\":"+observation
                    +",\"words\":["+words+"],\"guards_preserved\":"+guards+"}");
                if(!guards)throw new IllegalStateException("Partition query caller guard changed");
            }
        } finally {
            processor.cpu.copy(saved);
            for(int i=0;i<original.length;i++)memory.write8(scratch+i,original[i]);
        }
    }
'''
        s=replace(s,'    private static void run() throws Exception {',method+'\n    private static void run() throws Exception {')
        s=replace(s,'            writer.print("],\\\"bootstrap_model\\\":',
                  '            writer.print("],\\\"partition_queries\\\":[" + String.join(",", partitionQueries));\n            writer.print("],\\\"bootstrap_model\\\":')
    if memory_cases:
        from memory_fixture import extend
        s=extend(s,replace,memory_free_bytes)
    return s
