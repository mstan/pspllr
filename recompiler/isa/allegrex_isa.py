"""Clean-room declarative Allegrex ISA metadata.

Encodings were independently described here and audited against architecture
manuals and clean-room evidence.  This file is not generated from or linked to
third-party implementations.
"""

from dataclasses import dataclass


@dataclass(frozen=True)
class Operand:
    name: str
    shift: int
    width: int
    signed: bool = False

    @property
    def mask(self):
        return ((1 << self.width) - 1) << self.shift


@dataclass(frozen=True)
class Row:
    name: str
    match: int
    operands: tuple
    profiles: tuple = ("main", "me")
    readiness: str = "metadata_only"
    semantics_binding: object = None
    control: str = "linear"
    vectors: tuple = ()  # (raw word, expected canonical encoding)
    mask_override: object = None

    @property
    def mask(self):
        if self.mask_override is not None:
            return self.mask_override
        operand_bits = 0
        for operand in self.operands:
            operand_bits |= operand.mask
        return (~operand_bits) & 0xFFFFFFFF


RS = Operand("rs", 21, 5)
RT = Operand("rt", 16, 5)
RD = Operand("rd", 11, 5)
SA = Operand("sa", 6, 5)
IMM = Operand("imm16", 0, 16, True)
UIMM = Operand("uimm16", 0, 16)
TARGET = Operand("target26", 0, 26)
CODE20 = Operand("code20", 6, 20)
MSB = Operand("msb", 11, 5)
EXT_SIZE_MINUS_ONE = Operand("ext_size_minus_one", 11, 5)
LSB = Operand("lsb", 6, 5)
CACHE_OP = Operand("cache_op", 16, 5)
VME_INDEX = Operand("vme_index", 0, 16)
FPR = Operand("fpr", 11, 5)
FT = Operand("ft", 16, 5)
FS = Operand("fs", 11, 5)
FD = Operand("fd", 6, 5)
VPR7 = Operand("vpr7", 0, 7)
PREFIX_ST = Operand("prefix_st", 0, 20)
PREFIX_D = Operand("prefix_d", 0, 12)
VT5 = Operand("vt5", 16, 5)
VT2 = Operand("vt2", 0, 2)
VT1 = Operand("vt1", 0, 1)
IMM14 = Operand("imm14", 2, 14, True)


def v(word):
    return ((word, word),)


def r(name, funct, operands=(RS, RT, RD), **kw):
    return Row(name, funct, operands, vectors=v(funct), **kw)


def i(name, opcode, operands=(RS, RT, IMM), **kw):
    word = opcode << 26
    return Row(name, word, operands, vectors=v(word), **kw)


EXEC = {"readiness": "executable", "semantics_binding": "integer_core_v1"}
SYSCALL_EXEC = {
    "readiness": "executable",
    "semantics_binding": "syscall_exception_v1",
}
BREAK_EXEC = {
    "readiness": "executable",
    "semantics_binding": "breakpoint_exception_v1",
}
COP0_TRANSFER_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop0_transfer_v1",
}
EXCEPTION_RETURN_EXEC = {
    "readiness": "executable",
    "semantics_binding": "exception_return_v1",
}
COP1_TRANSFER_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_transfer_v1",
}
COP1_MEMORY_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_memory_v1",
}
COP1_MOVE_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_move_v1",
}
COP1_CONTROL_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_control_v1",
}
COP1_BRANCH_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_branch_v1",
}
VFPU_TRANSPORT_EXEC = {
    "readiness": "executable",
    "semantics_binding": "vfpu_transport_v1",
}
VFPU_MEMORY_EXEC = {
    "readiness": "executable",
    "semantics_binding": "vfpu_memory_v1",
}
VFPU_PREFIX_EXEC = {
    "readiness": "executable",
    "semantics_binding": "vfpu_prefix_v1",
}


ROWS = [
    # Integer shifts, control and arithmetic.
    r("sll", 0x00, (RT, RD, SA), **EXEC), r("srl", 0x02, (RT, RD, SA), **EXEC),
    Row("rotr", 0x00200002, (RT, RD, SA), vectors=v(0x00200002), **EXEC),
    r("sra", 0x03, (RT, RD, SA), **EXEC), r("sllv", 0x04, **EXEC),
    r("srlv", 0x06, **EXEC),
    Row("rotrv", 0x00000046, (RS, RT, RD), vectors=v(0x46), **EXEC),
    r("srav", 0x07, **EXEC),
    r("jr", 0x08, (RS,), control="jump_register", **EXEC),
    r("jalr", 0x09, (RS, RD), control="call_register", **EXEC),
    r("movz", 0x0A, **EXEC), r("movn", 0x0B, **EXEC),
    Row("syscall", 0x0C, (CODE20,), control="exception", vectors=v(0x0C),
        **SYSCALL_EXEC),
    Row("break", 0x0D, (CODE20,), control="exception", vectors=v(0x0D),
        **BREAK_EXEC),
    # Allegrex defines only the exact zero-stype form of SYNC.
    Row("sync", 0x0F, (), vectors=v(0x0F)),
    r("mfhi", 0x10, (RD,), **EXEC), r("mthi", 0x11, (RS,), **EXEC),
    r("mflo", 0x12, (RD,), **EXEC), r("mtlo", 0x13, (RS,), **EXEC),
    r("clz", 0x16, (RS, RD), **EXEC), r("clo", 0x17, (RS, RD), **EXEC),
    r("mult", 0x18, (RS, RT), **EXEC), r("multu", 0x19, (RS, RT), **EXEC),
    r("div", 0x1A, (RS, RT), **EXEC), r("divu", 0x1B, (RS, RT), **EXEC),
    r("madd", 0x1C, (RS, RT), **EXEC), r("maddu", 0x1D, (RS, RT), **EXEC),
    r("add", 0x20), r("addu", 0x21, **EXEC), r("sub", 0x22), r("subu", 0x23, **EXEC),
    r("and", 0x24, **EXEC), r("or", 0x25, **EXEC),
    r("xor", 0x26, **EXEC), r("nor", 0x27, **EXEC),
    r("slt", 0x2A, **EXEC), r("sltu", 0x2B, **EXEC),
    r("max", 0x2C, **EXEC), r("min", 0x2D, **EXEC),
    r("msub", 0x2E, (RS, RT), **EXEC), r("msubu", 0x2F, (RS, RT), **EXEC),

    Row("bltz", 0x04000000, (RS, IMM), control="branch", vectors=v(0x04000000), **EXEC),
    Row("bgez", 0x04010000, (RS, IMM), control="branch", vectors=v(0x04010000), **EXEC),
    Row("bltzl", 0x04020000, (RS, IMM), control="branch_likely", vectors=v(0x04020000), **EXEC),
    Row("bgezl", 0x04030000, (RS, IMM), control="branch_likely", vectors=v(0x04030000), **EXEC),
    Row("bltzal", 0x04100000, (RS, IMM), control="call", vectors=v(0x04100000), **EXEC),
    Row("bgezal", 0x04110000, (RS, IMM), control="call", vectors=v(0x04110000), **EXEC),
    Row("bltzall", 0x04120000, (RS, IMM), control="call_likely", vectors=v(0x04120000), **EXEC),
    Row("bgezall", 0x04130000, (RS, IMM), control="call_likely", vectors=v(0x04130000), **EXEC),
    i("j", 0x02, (TARGET,), control="jump", **EXEC),
    i("jal", 0x03, (TARGET,), control="call", **EXEC),
    i("beq", 0x04, control="branch", **EXEC),
    i("bne", 0x05, control="branch", **EXEC),
    i("blez", 0x06, (RS, IMM), control="branch", **EXEC),
    i("bgtz", 0x07, (RS, IMM), control="branch", **EXEC),
    i("addi", 0x08), i("addiu", 0x09, **EXEC),
    i("slti", 0x0A, **EXEC), i("sltiu", 0x0B, **EXEC),
    i("andi", 0x0C, (RS, RT, UIMM), **EXEC),
    i("ori", 0x0D, (RS, RT, UIMM), **EXEC),
    i("xori", 0x0E, (RS, RT, UIMM), **EXEC),
    i("lui", 0x0F, (RT, UIMM), **EXEC),
    i("beql", 0x14, control="branch_likely", **EXEC),
    i("bnel", 0x15, control="branch_likely", **EXEC),
    i("blezl", 0x16, (RS, IMM), control="branch_likely", **EXEC),
    i("bgtzl", 0x17, (RS, IMM), control="branch_likely", **EXEC),

    # Exact COP0 state required for a complete exception round trip. Allegrex
    # fixes bits 10..0 and has no generic MIPS select field. Count and writes
    # with PSP-specific masks remain recognized but execution-gated.
    Row("mfc0_status", 0x40006000, (RT,), vectors=v(0x40006000),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_cause", 0x40006800, (RT,), vectors=v(0x40006800),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_epc", 0x40007000, (RT,), vectors=v(0x40007000),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_ebase", 0x4000C800, (RT,), vectors=v(0x4000C800),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_error_epc", 0x4000F000, (RT,), vectors=v(0x4000F000),
        **COP0_TRANSFER_EXEC),
    Row("mtc0_epc", 0x40807000, (RT,), vectors=v(0x40807000),
        **COP0_TRANSFER_EXEC),
    Row("mtc0_error_epc", 0x4080F000, (RT,), vectors=v(0x4080F000),
        **COP0_TRANSFER_EXEC),
    Row("eret", 0x42000018, (), control="exception_return",
        vectors=v(0x42000018), **EXCEPTION_RETURN_EXEC),
    # Firmware saves/restores all 32 Allegrex COP0 control words through these
    # exact rs=2/6 encodings. Their special fields, reset values, and
    # Main-versus-ME semantics remain hardware-queued, so recognition is loud
    # but execution stays closed.
    Row("cfc0", 0x40400000, (RT, RD), ("main",),
        readiness="recognized_unimplemented", vectors=v(0x40400000)),
    Row("ctc0", 0x40C00000, (RT, RD), ("main",),
        readiness="recognized_unimplemented", vectors=v(0x40C00000)),
    Row("mfc0_count", 0x40004800, (RT,),
        readiness="recognized_unimplemented", vectors=v(0x40004800)),
    Row("mtc0_count", 0x40804800, (RT,),
        readiness="recognized_unimplemented", vectors=v(0x40804800)),
    Row("mtc0_status", 0x40806000, (RT,),
        readiness="recognized_unimplemented", vectors=v(0x40806000)),
    Row("mtc0_cause", 0x40806800, (RT,),
        readiness="recognized_unimplemented", vectors=v(0x40806800)),
    Row("mtc0_ebase", 0x4080C800, (RT,),
        readiness="recognized_unimplemented", vectors=v(0x4080C800)),

    # Raw COP1 transport. Floating-point arithmetic and FCSR state are a
    # separate tranche; these operations preserve all 32 payload bits.
    Row("mfc1", 0x44000000, (RT, FPR), vectors=v(0x44000000),
        **COP1_TRANSFER_EXEC),
    Row("mtc1", 0x44800000, (RT, FPR), vectors=v(0x44800000),
        **COP1_TRANSFER_EXEC),
    # MOV.S is an exact raw FPR copy; arithmetic and FCSR remain separate.
    Row("movs", 0x46000006, (FS, FD), vectors=v(0x46000006),
        **COP1_MOVE_EXEC),
    # PSP hardware pins FCR0 and FCR25-28/31 reads. Unsupported control
    # indices and CTC1-to-FCR31 stay unknown until FP trap state is modeled.
    Row("cfc1_fcr0", 0x44400000, (RT,), ("main",), vectors=v(0x44400000),
        **COP1_CONTROL_EXEC),
    Row("cfc1_fcr25", 0x4440C800, (RT,), ("main",), vectors=v(0x4440C800),
        **COP1_CONTROL_EXEC),
    Row("cfc1_fcr26", 0x4440D000, (RT,), ("main",), vectors=v(0x4440D000),
        **COP1_CONTROL_EXEC),
    Row("cfc1_fcr27", 0x4440D800, (RT,), ("main",), vectors=v(0x4440D800),
        **COP1_CONTROL_EXEC),
    Row("cfc1_fcr28", 0x4440E000, (RT,), ("main",), vectors=v(0x4440E000),
        **COP1_CONTROL_EXEC),
    Row("cfc1_fcr31", 0x4440F800, (RT,), ("main",), vectors=v(0x4440F800),
        **COP1_CONTROL_EXEC),
    Row("ctc1_fcr0", 0x44C00000, (RT,), ("main",), vectors=v(0x44C00000),
        **COP1_CONTROL_EXEC),
    Row("ctc1_fcr31", 0x44C0F800, (RT,), ("main",),
        "recognized_unimplemented", vectors=v(0x44C0F800)),
    Row("bc1f", 0x45000000, (IMM,), control="branch",
        vectors=v(0x45000000), **COP1_BRANCH_EXEC),
    Row("bc1t", 0x45010000, (IMM,), control="branch",
        vectors=v(0x45010000), **COP1_BRANCH_EXEC),
    Row("bc1fl", 0x45020000, (IMM,), control="branch_likely",
        vectors=v(0x45020000), **COP1_BRANCH_EXEC),
    Row("bc1tl", 0x45030000, (IMM,), control="branch_likely",
        vectors=v(0x45030000), **COP1_BRANCH_EXEC),

    # Main-core VFPU raw register transport. Control-register moves remain a
    # separate state tranche and retain bit 7 as a fixed discriminator.
    Row("mfv", 0x48600000, (RT, VPR7), ("main",),
        vectors=v(0x48600000), **VFPU_TRANSPORT_EXEC),
    Row("mtv", 0x48E00000, (RT, VPR7), ("main",),
        vectors=v(0x48E00000), **VFPU_TRANSPORT_EXEC),

    # Prefix producers store raw architected state. Consumers remain a
    # separate tranche because they must apply and atomically consume it.
    Row("vpfxs", 0xDC000000, (PREFIX_ST,), ("main",),
        vectors=v(0xDC000000), **VFPU_PREFIX_EXEC),
    Row("vpfxt", 0xDD000000, (PREFIX_ST,), ("main",),
        vectors=v(0xDD000000), **VFPU_PREFIX_EXEC),
    Row("vpfxd", 0xDE000000, (PREFIX_D,), ("main",),
        vectors=v(0xDE000000), **VFPU_PREFIX_EXEC),

    # Loads/stores and cache visibility operations. No memory ABI is implied.
    *[i(name, op, **(EXEC if name in ("lb", "lh", "lwl", "lw", "lbu",
                                      "lhu", "lwr", "sb", "sh", "swl",
                                      "sw", "swr") else {})) for name, op in (
        ("lb", 0x20), ("lh", 0x21), ("lwl", 0x22), ("lw", 0x23),
        ("lbu", 0x24), ("lhu", 0x25), ("lwr", 0x26),
        ("sb", 0x28), ("sh", 0x29), ("swl", 0x2A), ("sw", 0x2B),
        ("swr", 0x2E), ("ll", 0x30), ("sc", 0x38))],
    i("cache", 0x2F, (RS, CACHE_OP, IMM)),
    i("lwc1", 0x31, (RS, FT, IMM), **COP1_MEMORY_EXEC),
    i("swc1", 0x39, (RS, FT, IMM), **COP1_MEMORY_EXEC),
    Row("lvs", 0xC8000000, (RS, VT5, IMM14, VT2), ("main",),
        vectors=v(0xC8000000), **VFPU_MEMORY_EXEC),
    Row("svs", 0xE8000000, (RS, VT5, IMM14, VT2), ("main",),
        vectors=v(0xE8000000), **VFPU_MEMORY_EXEC),
    Row("lvq", 0xD8000000, (RS, VT5, IMM14, VT1), ("main",),
        vectors=v(0xD8000000), **VFPU_MEMORY_EXEC),
    Row("svq", 0xF8000000, (RS, VT5, IMM14, VT1), ("main",),
        vectors=v(0xF8000000), **VFPU_MEMORY_EXEC),
    # GNU Allegrex names bit-1 stores vwb.q (also accepted as sv.q ..., wb).
    # Its write-buffer/cache effects are not yet proven by the runtime model.
    Row("vwbq", 0xF8000002, (RS, VT5, IMM14, VT1), ("main",),
        "recognized_unimplemented", vectors=v(0xF8000002)),
    Row("lvlq", 0xD4000000, (RS, VT5, IMM14, VT1), ("main",),
        "recognized_unimplemented", vectors=v(0xD4000000)),
    Row("lvrq", 0xD4000002, (RS, VT5, IMM14, VT1), ("main",),
        "recognized_unimplemented", vectors=v(0xD4000002)),
    Row("svlq", 0xF4000000, (RS, VT5, IMM14, VT1), ("main",),
        "recognized_unimplemented", vectors=v(0xF4000000)),
    Row("svrq", 0xF4000002, (RS, VT5, IMM14, VT1), ("main",),
        "recognized_unimplemented", vectors=v(0xF4000002)),

    # Allegrex SPECIAL3 extensions.
    Row("ext", 0x7C000000, (RS, RT, EXT_SIZE_MINUS_ONE, LSB),
        vectors=v(0x7C000000), **EXEC),
    Row("ins", 0x7C000004, (RS, RT, MSB, LSB), vectors=v(0x7C000004), **EXEC),
    Row("seb", 0x7C000420, (RT, RD), vectors=v(0x7C000420), **EXEC),
    Row("seh", 0x7C000620, (RT, RD), vectors=v(0x7C000620), **EXEC),
    Row("bitrev", 0x7C000520, (RT, RD), vectors=v(0x7C000520), **EXEC),
    Row("wsbh", 0x7C0000A0, (RT, RD), vectors=v(0x7C0000A0), **EXEC),
    Row("wsbw", 0x7C0000E0, (RT, RD), vectors=v(0x7C0000E0), **EXEC),

    # ME-only encodings. These are recognized but deliberately cannot pass the
    # execution gate until their semantics and hardware vectors land.
    Row("mfvme", 0x68E00000, (RT, VME_INDEX), ("me",), "recognized_unimplemented",
        vectors=v(0x68E00000)),
    Row("mtvme", 0xB0E00000, (RT, VME_INDEX), ("me",), "recognized_unimplemented",
        vectors=v(0xB0E00000)),
    Row("dbreak", 0x7000003F, (), ("me",), "recognized_unimplemented",
        control="exception", vectors=v(0x7000003F)),
    # rd=0 is the only hardware-corpus IC-register selector. Privilege,
    # Status.IE aliasing, and pending-interrupt latency block execution.
    Row("mfic", 0x70000024, (RT,), readiness="recognized_unimplemented",
        vectors=v(0x70000024)),
    Row("mtic", 0x70000026, (RT,), readiness="recognized_unimplemented",
        vectors=v(0x70000026)),
]


def selector_table(parent_mask, parent_match, shift, width):
    used = {(row.match >> shift) & ((1 << width) - 1) for row in ROWS
            if (row.match & parent_mask) == parent_match}
    return {
        "parent_mask": parent_mask,
        "parent_match": parent_match,
        "shift": shift,
        "width": width,
        "values": {index: ("rows" if index in used else "incomplete")
                   for index in range(1 << width)},
    }


# Every traversed selector is explicit, but this seed is not a complete ISA
# inventory. ``incomplete`` means that a slot has not yet been independently
# classified as an instruction or architecturally reserved. It must not be
# used to claim the M0 selector/decoder gate is complete.
SELECTOR_TABLES = {
    "primary": selector_table(0x00000000, 0x00000000, 26, 6),
    "special_funct": selector_table(0xFC000000, 0x00000000, 0, 6),
    "regimm_rt": selector_table(0xFC000000, 0x04000000, 16, 5),
    "cop0_rs": selector_table(0xFC000000, 0x40000000, 21, 5),
    "cop1_rs": selector_table(0xFC000000, 0x44000000, 21, 5),
    "cop2_rs": selector_table(0xFC000000, 0x48000000, 21, 5),
    "special2_funct": selector_table(0xFC000000, 0x70000000, 0, 6),
    "special3_funct": selector_table(0xFC000000, 0x7C000000, 0, 6),
}
# This is a fixed contract, deliberately independent of SELECTOR_TABLES. A
# missing table must remain detectable instead of disappearing when the table
# dictionary is accidentally shortened and this tuple is regenerated.
REQUIRED_SELECTOR_TABLES = (
    "primary",
    "special_funct",
    "regimm_rt",
    "cop0_rs",
    "cop1_rs",
    "cop2_rs",
    "special2_funct",
    "special3_funct",
)

PROFILES = ("main", "me")
READINESS = ("metadata_only", "recognized_unimplemented", "executable")
# A row may become executable only after the generator has a corresponding
# concrete semantics binding. Adding a name here alone is not sufficient to
# implement semantics; the generator also owns the implemented-binding set.
SEMANTICS_BINDINGS = (
    "integer_core_v1",
    "syscall_exception_v1",
    "breakpoint_exception_v1",
    "cop0_transfer_v1",
    "exception_return_v1",
    "cop1_transfer_v1",
    "cop1_memory_v1",
    "cop1_move_v1",
    "cop1_control_v1",
    "cop1_branch_v1",
    "vfpu_transport_v1",
    "vfpu_memory_v1",
    "vfpu_prefix_v1",
)
CONTROL = ("linear", "branch", "branch_likely", "call", "call_likely",
           "jump", "jump_register", "call_register", "exception",
           "exception_return")
