// SPDX-License-Identifier: GPL-3.0-or-later
// Original PSPRecomp test driver for the separately built GPL reference.
// This class is never linked into either PSPRecomp runtime target.
package jpcsp.trace;

import java.io.File;
import java.io.PrintWriter;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import jpcsp.Emulator;
import jpcsp.Memory;
import jpcsp.Processor;
import jpcsp.Allegrex.CpuState;
import jpcsp.HLE.Modules;

/** Execute live firmware exports directly; never call Java SysMem handlers. */
public final class SysMemContractReference {
    private static final String OUTPUT = System.getProperty("psprecomp.contract.output");
    private static final int RETURN = 0x0BADF00C;
    private static final int ALLOC = 0x237DBD4F;
    private static final int HEAD = 0x9D9A5BA1;
    private static final int FREE = 0xB6D61D02;
    private static final int TOTAL = 0xF919F628;
    private static final int LARGEST = 0xA291F107;
    private static final int LIMIT = 1000000;
    private static final Map<Integer, Integer> exports = new LinkedHashMap<Integer, Integer>();
    private static final List<String> calls = new ArrayList<String>();
    private static final List<String> memoryChecks = new ArrayList<String>();
    private static final int[] pcs = new int[128];
    private static final int[] words = new int[128];
    private static final Map<Integer, Integer> pages = new LinkedHashMap<Integer, Integer>();
    private static boolean entered;
    private static boolean executing;
    private static int ringCount;
    private static int instructions;
    private static int nameAddress;
    private static int lastAllocationAddress;
    private static String boundary;
    private static int boundarySp;
    private static int boundaryK1;
    private static String failure;

    private SysMemContractReference() { }

    private static String hex(int value) {
        return String.format("0x%08x", value);
    }

    private static String jsonString(String value) {
        return value.replace("\\", "\\\\").replace("\"", "\\\"")
            .replace("\r", "\\r").replace("\n", "\\n").replace("\t", "\\t");
    }

    private static boolean ram(int address, int length) {
        long physical = address & 0x1FFFFFFFL;
        return physical >= 0x08000000L && physical + length <= 0x0A000000L;
    }

    /** Called at actual interpreter fetches, including branch delay slots. */
    public static void instruction(Processor processor, int pc, int opcode) {
        if (OUTPUT == null) return;
        int slot = ringCount++ & 127;
        pcs[slot] = pc;
        words[slot] = opcode;
        if (!executing) return;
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

    private static void resolve() throws Exception {
        Field field = Modules.LoadCoreForKernelModule.getClass().getDeclaredField("traceLoadCoreBase");
        field.setAccessible(true);
        int base = field.getInt(Modules.LoadCoreForKernelModule);
        Memory memory = Memory.getInstance();
        if (!ram(base, 528)) throw new IllegalStateException("live LoadCore table unavailable");
        int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST };
        // 6.61 registered-library hash buckets. Read only; do not invoke the
        // emulator's diagnostic NID resolver, which maintains mutable caches.
        for (int bucket = 0; bucket < 128; ++bucket) {
            int library = memory.internalRead32(base + bucket * 4);
            for (int depth = 0; library != 0 && depth < 256; ++depth) {
                if (!ram(library, 36)) throw new IllegalStateException("invalid library chain");
                int count = memory.internalRead32(library + 16);
                int table = memory.internalRead32(library + 32);
                if (count >= 0 && count <= 1000 && ram(table, count * 8)) {
                    for (int index = 0; index < count; ++index) {
                        int nid = memory.internalRead32(table + index * 4);
                        for (int target : wanted) {
                            if (nid != target) continue;
                            int address = memory.internalRead32(table + (count + index) * 4);
                            if (!ram(address, 4) || (address & 3) != 0) {
                                throw new IllegalStateException("invalid original export");
                            }
                            Integer previous = exports.put(target, address);
                            if (previous != null && previous.intValue() != address) {
                                throw new IllegalStateException("ambiguous original export");
                            }
                        }
                    }
                }
                library = memory.internalRead32(library);
            }
        }
        if (exports.size() != wanted.length) throw new IllegalStateException("SysMem exports missing");
    }

    private static int call(String name, int nid, int... arguments) {
        Processor processor = Emulator.getProcessor();
        CpuState cpu = processor.cpu;
        CpuState saved = new CpuState(cpu);
        int statusBefore = processor.cp0.getStatus();
        cpu.pc = exports.get(nid);
        cpu.npc = cpu.pc + 4;
        cpu._ra = RETURN;
        for (int index = 0; index < arguments.length; ++index) cpu.setRegister(4 + index, arguments[index]);
        instructions = 0;
        pages.clear();
        executing = true;
        try {
            while (cpu.pc != RETURN) processor.step();
            int result = cpu._v0;
            boolean preserved = cpu._sp == saved._sp && cpu._gp == saved._gp && cpu._fp == saved._fp;
            for (int register = 16; register <= 23; ++register) {
                preserved &= cpu.getRegister(register) == saved.getRegister(register);
            }
            boolean interruptStatePreserved = processor.cp0.getStatus() == statusBefore;
            StringBuilder args = new StringBuilder();
            for (int index = 0; index < arguments.length; ++index) {
                if (index != 0) args.append(',');
                args.append('"').append(hex(arguments[index])).append('"');
            }
            StringBuilder pageJson = new StringBuilder();
            for (Map.Entry<Integer, Integer> entry : pages.entrySet()) {
                if (pageJson.length() != 0) pageJson.append(',');
                pageJson.append('"').append(hex(entry.getKey())).append("\":").append(entry.getValue());
            }
            calls.add("{\"case\":\"" + name + "\",\"nid\":\"" + hex(nid)
                + "\",\"entry\":\"" + hex(exports.get(nid)) + "\",\"args\":[" + args
                + "],\"result\":\"" + hex(result) + "\",\"instructions\":" + instructions
                + ",\"callee_saved_preserved\":" + preserved
                + ",\"interrupt_state_preserved\":" + interruptStatePreserved
                + ",\"continuation\":\"" + hex(cpu.pc) + "\""
                + ",\"pages\":{" + pageJson + "}}");
            if (!preserved) throw new IllegalStateException("callee-saved state changed");
            if (!interruptStatePreserved) throw new IllegalStateException("interrupt state changed");
            return result;
        } finally {
            executing = false;
            cpu.copy(saved);
        }
    }

    private static void query(String label) {
        call(label + ".total", TOTAL);
        call(label + ".largest", LARGEST);
    }

    private static int allocate(String label, int kind, int size, int alignment) {
        int uid = call(label + ".allocate", ALLOC, 2, nameAddress, kind, size, alignment);
        if (uid <= 0) throw new IllegalStateException(label + " allocation failed " + hex(uid));
        int address = call(label + ".head", HEAD, uid);
        lastAllocationAddress = address;
        if ((address & 0x1FFFFFFF) < 0x08800000 || (address & 0x1FFFFFFF) >= 0x0A000000) {
            throw new IllegalStateException("allocation outside user partition");
        }
        checkMemory(address, 0x715A390C, true);
        return uid;
    }

    private static void checkMemory(int address, int expected, boolean write) {
        Memory memory = Memory.getInstance();
        if (write) memory.write32(address, expected);
        int observed = memory.read32(address);
        memoryChecks.add("{\"after_call\":" + calls.size() + ",\"address\":\"" + hex(address)
            + "\",\"write\":" + write + ",\"expected\":\"" + hex(expected)
            + "\",\"observed\":\"" + hex(observed) + "\"}");
        if (observed != expected) throw new IllegalStateException("caller memory content changed");
    }

    private static void run() throws Exception {
        resolve();
        Processor processor = Emulator.getProcessor();
        boundarySp = processor.cpu._sp;
        boundaryK1 = processor.cpu._k1;
        int physicalSp = boundarySp & 0x1FFFFFFF;
        if (physicalSp < 0x08802000 || physicalSp >= 0x0A000000) {
            throw new IllegalStateException("fixture requires an existing user-partition caller stack");
        }
        Memory memory = Memory.getInstance();
        nameAddress = boundarySp - 128;
        byte[] savedName = new byte[32];
        for (int index = 0; index < savedName.length; ++index) savedName[index] = (byte) memory.read8(nameAddress + index);
        byte[] name = "PSPRecomp-contract\0".getBytes("US-ASCII");
        for (int index = 0; index < name.length; ++index) memory.write8(nameAddress + index, name[index]);
        // The string occupies the caller frame above the callee stack pointer.
        CpuState savedCpu = new CpuState(processor.cpu);
        processor.cpu._sp = boundarySp - 256;
        try {
            query("before");
            int first = allocate("low.one", 0, 1, 0);
            int firstAddress = lastAllocationAddress;
            int second = allocate("low.257", 0, 257, 0);
            query("allocated");
            call("low.one.free", FREE, first);
            int liveAddress = call("low.257.live_head", HEAD, second);
            checkMemory(liveAddress, 0x715A390C, false);
            call("freed.head", HEAD, first);
            call("freed.free", FREE, first);
            call("invalid.head", HEAD, 0x12345678);
            call("invalid.free", FREE, 0x12345678);
            call("low.257.free", FREE, second);
            query("restored");
            int reused = allocate("low.reused", 0, 1, 0);
            if (lastAllocationAddress != firstAddress) throw new IllegalStateException("low extent not reusable");
            call("low.reused.stale_head", HEAD, first);
            call("low.reused.free", FREE, reused);
            for (int kind : new int[] { 1, 3, 4 }) {
                int uid = allocate("placement." + kind, kind, 513, 4096);
                call("placement." + kind + ".stale_head", HEAD, first);
                call("placement." + kind + ".free", FREE, uid);
            }
            query("after");
        } finally {
            processor.cpu.copy(savedCpu);
            for (int index = 0; index < savedName.length; ++index) memory.write8(nameAddress + index, savedName[index]);
        }
    }

    public static void boundary(int address, String name) {
        if (OUTPUT == null || entered || !"vsh_module.module_start".equals(name)) return;
        entered = true;
        boundary = name + "@" + hex(address);
        try {
            run();
        } catch (Throwable error) {
            failure = error.toString();
        }
        try {
            File target = new File(OUTPUT);
            target.getParentFile().mkdirs();
            PrintWriter writer = new PrintWriter(target, "UTF-8");
            writer.print("{\"schema\":\"psprecomp.sysmem.reference.v1\",\"execution\":\"original-firmware-interpreter\","
                + "\"boundary\":\"" + boundary + "\",\"caller_sp\":\"" + hex(boundarySp)
                + "\",\"caller_k1\":\"" + hex(boundaryK1) + "\",\"status\":\""
                + (failure == null ? "complete" : "error") + "\",\"error\":\"" + (failure == null ? "" : jsonString(failure))
                + "\",\"calls\":[");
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
            System.exit(3);
        }
        System.exit(failure == null ? 0 : 2);
    }
}
