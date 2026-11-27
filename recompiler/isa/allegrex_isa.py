"""Clean-room declarative Allegrex ISA metadata.

Encodings were independently described here and audited against architecture
manuals and clean-room evidence.  This file is not generated from or linked to
third-party implementations.
"""

from dataclasses import dataclass
import importlib.util
from pathlib import Path

_common_path = Path(__file__).resolve().parents[2] / "external/mips-recomp-core/bindings/python/mips_integer.py"
_common_spec = importlib.util.spec_from_file_location("psp_mips_integer", _common_path)
_common = importlib.util.module_from_spec(_common_spec)
_common_spec.loader.exec_module(_common)


def common_selector(name, table):
    actual, selector = _common.SELECTORS[name]
    if actual != table:
        raise ValueError("wrong integer selector table: " + name)
    return selector


def regimm(name):
    return (1 << 26) | (common_selector(name, "regimm") << 16)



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


RS = Operand("rs", *_common.FIELDS["rs"])
RT = Operand("rt", *_common.FIELDS["rt"])
RD = Operand("rd", *_common.FIELDS["rd"])
SA = Operand("sa", *_common.FIELDS["sa"])
IMM = Operand("imm16", *_common.FIELDS["immediate"], True)
UIMM = Operand("uimm16", *_common.FIELDS["immediate"])
TARGET = Operand("target26", *_common.FIELDS["index"])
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
VFPU_PAYLOAD16 = Operand("vfpu_payload16", 0, 16)
VFPU_PAYLOAD21 = Operand("vfpu_payload21", 0, 21)
VFPU_PAYLOAD23 = Operand("vfpu_payload23", 0, 23)
VFPU_PAYLOAD24 = Operand("vfpu_payload24", 0, 24)
VFPU_BIT20 = Operand("vfpu_bit20", 20, 1)
VFPU_DEST8 = Operand("vfpu_dest8", 0, 8)
VFPU_SIZE_HIGH = Operand("vfpu_size_high", 15, 1)
PREFIX_ST = Operand("prefix_st", 0, 20)
PREFIX_D = Operand("prefix_d", 0, 12)
VT5 = Operand("vt5", 16, 5)
VT2 = Operand("vt2", 0, 2)
VT1 = Operand("vt1", 0, 1)
IMM14 = Operand("imm14", 2, 14, True)


def v(word):
    return ((word, word),)


def r(name, funct=None, operands=(RS, RT, RD), **kw):
    if funct is None:
        funct = common_selector(name, "special")
    kw.setdefault("control", _common.CONTROL.get(name, "linear"))
    return Row(name, funct, operands, vectors=v(funct), **kw)


def i(name, opcode=None, operands=(RS, RT, IMM), **kw):
    if opcode is None:
        opcode = common_selector(name, "primary")
    word = opcode << 26
    kw.setdefault("control", _common.CONTROL.get(name, "linear"))
    return Row(name, word, operands, vectors=v(word), **kw)


def vfpu_payload_row(name, match, payload, **kw):
    return Row(name, match, (payload,), ("main",),
               readiness="recognized_unimplemented", vectors=v(match), **kw)


def vfpu_subtable_rows(base, entries):
    return [
        vfpu_payload_row(name, base | (selector << 16), VFPU_PAYLOAD16)
        for selector, name in entries
    ]


EXEC = {"readiness": "executable", "semantics_binding": "integer_core_v1"}
SYSCALL_EXEC = {
    "readiness": "executable",
    "semantics_binding": "syscall_exception_v1",
}
BREAK_EXEC = {
    "readiness": "executable",
    "semantics_binding": "breakpoint_exception_v1",
}
SYNC_EXEC = {
    "readiness": "executable",
    "semantics_binding": "sync_barrier_v1",
}
CACHE_BARRIER_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cache_barrier_v1",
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
COP1_SIGN_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_sign_v1",
}
COP1_COMPARE_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_compare_v1",
}
COP1_CONVERT_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_convert_v1",
}
COP1_ARITH_EXEC = {
    "readiness": "executable",
    "semantics_binding": "cop1_arith_v1",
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
VFPU_PARTIAL_MEMORY_EXEC = {
    "readiness": "executable",
    "semantics_binding": "vfpu_partial_memory_v1",
}
VFPU_PREFIX_EXEC = {
    "readiness": "executable",
    "semantics_binding": "vfpu_prefix_v1",
}
IRQ_CONTROL_EXEC = {
    "readiness": "executable",
    "semantics_binding": "interrupt_control_v1",
}


ROWS = [
    # Integer shifts, control and arithmetic.
    r("sll", operands=(RT, RD, SA), **EXEC), r("srl", operands=(RT, RD, SA), **EXEC),
    Row("rotr", 0x00200002, (RT, RD, SA), vectors=v(0x00200002), **EXEC),
    r("sra", operands=(RT, RD, SA), **EXEC), r("sllv", **EXEC),
    r("srlv", **EXEC),
    Row("rotrv", 0x00000046, (RS, RT, RD), vectors=v(0x46), **EXEC),
    r("srav", **EXEC),
    r("jr", operands=(RS,), control=_common.CONTROL['jr'], **EXEC),
    r("jalr", operands=(RS, RD), control=_common.CONTROL['jalr'], **EXEC),
    r("movz", 0x0A, **EXEC), r("movn", 0x0B, **EXEC),
    Row("syscall", common_selector("syscall", "special"), (CODE20,), control=_common.CONTROL['syscall'], vectors=v(0x0C),
        **SYSCALL_EXEC),
    Row("break", common_selector("break", "special"), (CODE20,), control=_common.CONTROL['break'], vectors=v(0x0D),
        **BREAK_EXEC),
    # Allegrex defines only the exact zero-stype form of SYNC.
    Row("sync", 0x0F, (), vectors=v(0x0F), **SYNC_EXEC),
    r("mfhi", operands=(RD,), **EXEC), r("mthi", operands=(RS,), **EXEC),
    r("mflo", operands=(RD,), **EXEC), r("mtlo", operands=(RS,), **EXEC),
    r("clz", 0x16, (RS, RD), **EXEC), r("clo", 0x17, (RS, RD), **EXEC),
    r("mult", operands=(RS, RT), **EXEC), r("multu", operands=(RS, RT), **EXEC),
    r("div", operands=(RS, RT), **EXEC), r("divu", operands=(RS, RT), **EXEC),
    r("madd", 0x1C, (RS, RT), **EXEC), r("maddu", 0x1D, (RS, RT), **EXEC),
    r("add", **EXEC), r("addu", **EXEC),
    r("sub", **EXEC), r("subu", **EXEC),
    r("and", **EXEC), r("or", **EXEC),
    r("xor", **EXEC), r("nor", **EXEC),
    r("slt", **EXEC), r("sltu", **EXEC),
    r("max", 0x2C, **EXEC), r("min", 0x2D, **EXEC),
    r("msub", 0x2E, (RS, RT), **EXEC), r("msubu", 0x2F, (RS, RT), **EXEC),

    Row("bltz", regimm("bltz"), (RS, IMM), control=_common.CONTROL['bltz'], vectors=v(0x04000000), **EXEC),
    Row("bgez", regimm("bgez"), (RS, IMM), control=_common.CONTROL['bgez'], vectors=v(0x04010000), **EXEC),
    Row("bltzl", 0x04020000, (RS, IMM), control="branch_likely", vectors=v(0x04020000), **EXEC),
    Row("bgezl", 0x04030000, (RS, IMM), control="branch_likely", vectors=v(0x04030000), **EXEC),
    Row("bltzal", regimm("bltzal"), (RS, IMM), control=_common.CONTROL['bltzal'], vectors=v(0x04100000), **EXEC),
    Row("bgezal", regimm("bgezal"), (RS, IMM), control=_common.CONTROL['bgezal'], vectors=v(0x04110000), **EXEC),
    Row("bltzall", 0x04120000, (RS, IMM), control="call_likely", vectors=v(0x04120000), **EXEC),
    Row("bgezall", 0x04130000, (RS, IMM), control="call_likely", vectors=v(0x04130000), **EXEC),
    i("j", operands=(TARGET,), control=_common.CONTROL['j'], **EXEC),
    i("jal", operands=(TARGET,), control=_common.CONTROL['jal'], **EXEC),
    i("beq", control=_common.CONTROL['beq'], **EXEC),
    i("bne", control=_common.CONTROL['bne'], **EXEC),
    i("blez", operands=(RS, IMM), control=_common.CONTROL['blez'], **EXEC),
    i("bgtz", operands=(RS, IMM), control=_common.CONTROL['bgtz'], **EXEC),
    i("addi", **EXEC), i("addiu", **EXEC),
    i("slti", **EXEC), i("sltiu", **EXEC),
    i("andi", operands=(RS, RT, UIMM), **EXEC),
    i("ori", operands=(RS, RT, UIMM), **EXEC),
    i("xori", operands=(RS, RT, UIMM), **EXEC),
    i("lui", operands=(RT, UIMM), **EXEC),
    i("beql", 0x14, control="branch_likely", **EXEC),
    i("bnel", 0x15, control="branch_likely", **EXEC),
    i("blezl", 0x16, (RS, IMM), control="branch_likely", **EXEC),
    i("bgtzl", 0x17, (RS, IMM), control="branch_likely", **EXEC),

    # Exact COP0 state required for a complete exception round trip. Allegrex
    # fixes bits 10..0 and has no generic MIPS select field. Count is
    # interpreter-only behind an explicit active-clock profile; writes with
    # PSP-specific masks remain recognized but execution-gated.
    Row("mfc0_status", 0x40006000, (RT,), vectors=v(0x40006000),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_cause", 0x40006800, (RT,), vectors=v(0x40006800),
        **COP0_TRANSFER_EXEC),
    # Main CP0 Config is admitted only when an explicit reviewed profile seed
    # made CpuState::cop0.config valid. The 20260728 PSP-1000/6.60ME profile
    # accepts rd16 as cp0-config identity evidence; cold/reset values, ME
    # state, kernel semantics, and cache geometry remain outside that scope.
    Row("mfc0_config", 0x40008000, (RT,), ("main",),
        vectors=v(0x40008000), **COP0_TRANSFER_EXEC),
    # Main CP0 state register 24 is admitted only as an explicit reviewed
    # runtime seed. The pspsh COP0 read log for a PSP-1000 records
    # MXC0 $24 = 0xec400000 at runtime; cold/reset value, CXC0 bank state,
    # writes, and ME behavior remain outside this tranche.
    Row("mfc0_register24", 0x4000C000, (RT,), ("main",),
        vectors=v(0x4018C000), **COP0_TRANSFER_EXEC),
    Row("mfc0_epc", 0x40007000, (RT,), vectors=v(0x40007000),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_ebase", 0x4000C800, (RT,), vectors=v(0x4000C800),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_error_epc", 0x4000F000, (RT,), vectors=v(0x4000F000),
        **COP0_TRANSFER_EXEC),
    # CP0 state register 22 is uOFW-documented as CPU ID (0 = Main, 1 = ME)
    # (COP0_STATE_CPUID, include/common/common.S) with six firmware sites
    # branching on it to choose Main-versus-ME vector/config paths; pspsdk
    # independently pins this exact opcode (0x4000B000) as loadexec's
    # plain-module check. Read-only executable: no firmware path writes it,
    # so MTC0-to-22 stays unmodeled.
    Row("mfc0_cpuid", 0x4000B000, (RT,), vectors=v(0x4000B000),
        **COP0_TRANSFER_EXEC),
    Row("mtc0_epc", 0x40807000, (RT,), vectors=v(0x40807000),
        **COP0_TRANSFER_EXEC),
    Row("mtc0_error_epc", 0x4080F000, (RT,), vectors=v(0x4080F000),
        **COP0_TRANSFER_EXEC),
    Row("eret", 0x42000018, (), control="exception_return",
        vectors=v(0x42000018), **EXCEPTION_RETURN_EXEC),
    # Firmware saves/restores all 32 Allegrex COP0 control words through these
    # exact rs=2/6 encodings (uOFW sysmem bulk save/restore proves the full
    # 5-bit index space). Executable with one firmware-pinned exception: the
    # interpreter executes only control index 13 -- uOFW's
    # COP0_CTRL_IS_INTERRUPT, maintained by the kernel as an explicit
    # interrupt-context counter (IntrManInit zero; vector entry/dispatch/
    # completion read-modify-write; sceKernelIsIntrContext returns it
    # verbatim), so plain read/write latch semantics are software-proven for
    # that index while every other index fails closed at execution. Special
    # fields, reset values, and Main-versus-ME semantics for the remaining
    # indices stay hardware-queued under HW-COP0CTL-001.
    Row("cfc0", 0x40400000, (RT, RD), ("main",), vectors=v(0x40400000),
        **COP0_TRANSFER_EXEC),
    Row("ctc0", 0x40C00000, (RT, RD), ("main",), vectors=v(0x40C00000),
        **COP0_TRANSFER_EXEC),
    Row("mfc0_count", 0x40004800, (RT,), vectors=v(0x40004800),
        **COP0_TRANSFER_EXEC),
    Row("mtc0_count", 0x40804800, (RT,), vectors=v(0x40804800),
        **COP0_TRANSFER_EXEC),
    Row("mtc0_compare", 0x40805800, (RT,), vectors=v(0x40805800),
        **COP0_TRANSFER_EXEC),
    # Reboot and uOFW L1 I-cache invalidation paths zero TagLo/TagHi before
    # the paired indexed CACHE1/CACHE3 loop. The interpreter admits only the
    # Main/kernel zero-write state latch; reads, nonzero writes, and cache
    # effects remain separate hardware work.
    Row("mtc0_tag_lo", 0x4080E000, (RT,), ("main",),
        vectors=v(0x4080E000), **COP0_TRANSFER_EXEC),
    Row("mtc0_tag_hi", 0x4080E800, (RT,), ("main",),
        vectors=v(0x4080E800), **COP0_TRANSFER_EXEC),
    # Executable only as a guarded runtime tranche: the interpreter accepts
    # Main-core reboot handoff writes exactly of the form
    # Status := old & 0xffbffff9, with no pending IP bits, no delay slot, no
    # live LL reservation, and raw Status.KSU=0 before/after. Broader Status
    # writes remain fail-closed in the interpreter under HW-CP0-001.
    Row("mtc0_status", 0x40806000, (RT,), vectors=v(0x40806000),
        **COP0_TRANSFER_EXEC),
    # Guarded source-backed software-IP read-modify-write tranche only.
    # Interpreter admission requires the explicit v2 dispatch profile;
    # general Cause writes and interrupt resampling remain unqualified.
    Row("mtc0_cause", 0x40806800, (RT,), vectors=v(0x40806800),
        **COP0_TRANSFER_EXEC),
    # Data-bank register 25 is admitted only under the opt-in ExceptionMan COP0
    # init profile as a direct word-aligned exception-entry pointer write.
    # Generic EBase masks, reset values, and read/write hazards remain outside
    # this runtime tranche.
    Row("mtc0_ebase", 0x4080C800, (RT,), ("main",),
        vectors=v(0x4080C800), **COP0_TRANSFER_EXEC),

    # Raw COP1 transport preserves all 32 payload bits.
    Row("mfc1", 0x44000000, (RT, FPR), vectors=v(0x44000000),
        **COP1_TRANSFER_EXEC),
    Row("mtc1", 0x44800000, (RT, FPR), vectors=v(0x44800000),
        **COP1_TRANSFER_EXEC),
    # MOV.S is an exact raw FPR copy.
    Row("movs", 0x46000006, (FS, FD), vectors=v(0x46000006),
        **COP1_MOVE_EXEC),
    # Recognition-only scalar COP1 breadth, pinned to exact formats and
    # functions present in the locked hardware-derived corpus. Unary and
    # conversion forms retain FT=0. Comparisons retain FCC0 and all reserved
    # bits 10..6 as zero. FCSR behavior, numerical edge cases, exception
    # ordering, and execution semantics remain a separate hardware tranche.
    # ABS.S/NEG.S are the first promoted slice: both are pure sign-bit
    # operations on the raw FPR word (corpus-covered infinities/signed zeros;
    # NaN operands fail closed, see cop1_sign_v1). The 16 C.cond.S compares
    # (functions 0x30-0x3F) are the second promoted slice: they write only
    # FCC0 (fcr31 bit 23) from a transcribed corpus predicate table, take no
    # NaN gate (unlike the sign ops, NaN operands ARE corpus-represented for
    # compares), and never touch any other fcr31 bit -- flag/cause/enable
    # semantics stay open under HW-FPU-001. TRUNC.W.S/CEIL.W.S/FLOOR.W.S/
    # CVT.W.S/CVT.S.W (functions 0x0D/0x0E/0x0F/0x24 and format-20 function
    # 0x20) are the third promoted slice: bit-exact W.S/S.W conversions
    # (cop1_convert_v1) with a transcribed corpus rounding/saturation table;
    # CVT.W.S reads fcr31 bits 1..0 for its rounding mode, the other three
    # apply a fixed rule; none writes fcr31. ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S
    # (functions 0x00-0x04) are the fourth and final promoted slice
    # (cop1_arith_v1): bit-exact IEEE-754 single arithmetic transcribed from
    # fpu.expected's full runOperands cross-product (add.s/sub.s/mul.s/
    # div.s/sqrt.s), gated fail-closed on every corpus-unrepresented operand
    # class (NaN for all five; both-infinite for add/sub; 0*inf for mul;
    # divisor-zero or inf/inf for div; non-positive for sqrt) and on the
    # corpus-unrepresented overflow-result-value class (HW-FPU-003); RM-aware
    # per the same fcr31 bits 1..0 mechanism as CVT.W.S (corpus-proven for
    # MUL.S only; applied uniformly as a single-mechanism judgment call, see
    # the interpreter case comment); none writes fcr31.
    *[
        Row(name, 0x46000000 | function, (FT, FS, FD),
            vectors=v(0x46000000 | function), **COP1_ARITH_EXEC)
        for function, name in (
            (0x00, "adds"), (0x01, "subs"),
            (0x02, "muls"), (0x03, "divs"),
        )
    ],
    *[
        Row(name, 0x46000000 | function, (FS, FD),
            vectors=v(0x46000000 | function), **COP1_SIGN_EXEC)
        for function, name in (
            (0x05, "abss"), (0x07, "negs"),
        )
    ],
    *[
        Row(name, 0x46000000 | function, (FS, FD),
            vectors=v(0x46000000 | function), **COP1_ARITH_EXEC)
        for function, name in (
            (0x04, "sqrts"),
        )
    ],
    *[
        Row(name, 0x46000000 | function, (FS, FD),
            vectors=v(0x46000000 | function), **COP1_CONVERT_EXEC)
        for function, name in (
            (0x0D, "truncws"), (0x0E, "ceilws"), (0x0F, "floorws"),
            (0x24, "cvtws"),
        )
    ],
    *[
        Row(name, 0x46000000 | function, (FT, FS),
            vectors=v(0x46000000 | function), **COP1_COMPARE_EXEC)
        for function, name in (
            (0x30, "cfs"), (0x31, "cuns"),
            (0x32, "ceqs"), (0x33, "cueqs"),
            (0x34, "colts"), (0x35, "cults"),
            (0x36, "coles"), (0x37, "cules"),
            (0x38, "csfs"), (0x39, "cngles"),
            (0x3A, "cseqs"), (0x3B, "cngls"),
            (0x3C, "clts"), (0x3D, "cnges"),
            (0x3E, "cles"), (0x3F, "cngts"),
        )
    ],
    Row("cvtsw", 0x46800020, (FS, FD), vectors=v(0x46800020),
        **COP1_CONVERT_EXEC),
    # PSP hardware pins FCR0 and FCR25-28/31 reads. CTC1-to-FCR31 executes
    # the corpus-proven write mask (fcr.expected); a write that would leave
    # any exception-ENABLE bit nonzero fails closed instead, since the
    # write-before-floating-point-exception path stays corpus-unrepresented.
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
    Row("ctc1_fcr31", 0x44C0F800, (RT,), ("main",), vectors=v(0x44C0F800),
        **COP1_CONTROL_EXEC),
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
    # The locked corpus exercises only VFPU condition control index 3.
    # Other control indices stay unknown until their masks/reset validity are
    # pinned rather than being inferred from a generic seven-bit operand.
    Row("mfvc", 0x48600083, (RT,), ("main",),
        readiness="recognized_unimplemented", vectors=v(0x48600083)),
    Row("mtvc", 0x48E00083, (RT,), ("main",),
        readiness="recognized_unimplemented", vectors=v(0x48E00083)),

    # Prefix producers store raw architected state. Consumers remain a
    # separate tranche because they must apply and atomically consume it.
    Row("vpfxs", 0xDC000000, (PREFIX_ST,), ("main",),
        vectors=v(0xDC000000), **VFPU_PREFIX_EXEC),
    Row("vpfxt", 0xDD000000, (PREFIX_ST,), ("main",),
        vectors=v(0xDD000000), **VFPU_PREFIX_EXEC),
    Row("vpfxd", 0xDE000000, (PREFIX_D,), ("main",),
        vectors=v(0xDE000000), **VFPU_PREFIX_EXEC),

    # Recognition-only VFPU breadth. These selector families are pinned to the
    # exact encodings assembled into the locked pspautotests VFPU corpus. The
    # payloads remain opaque here: control state, prefix consumption, numerical
    # behavior, and exception ordering are deliberately not implied.
    *[
        vfpu_payload_row(name, (primary << 26) | (selector << 23),
                         VFPU_PAYLOAD23)
        for primary, entries in (
            (0x18, (
                (0, "vadd"), (1, "vsub"), (2, "vsbn"), (7, "vdiv"),
            )),
            (0x19, (
                (0, "vmul"), (1, "vdot"), (2, "vscl"),
                (4, "vhdp"), (5, "vcrs"), (6, "vdet"),
            )),
            (0x1B, (
                (0, "vcmp"), (2, "vmin"), (3, "vmax"),
                (5, "vscmp"), (6, "vsge"), (7, "vslt"),
            )),
        )
        for selector, name in entries
    ],
    *vfpu_subtable_rows(0xD0000000, (
        (0, "vmov"), (1, "vabs"), (2, "vneg"), (3, "vidt"),
        (4, "vsat0"), (5, "vsat1"), (6, "vzero"), (7, "vone"),
        (16, "vrcp"), (17, "vrsq"), (18, "vsin"), (19, "vcos"),
        (20, "vexp2"), (21, "vlog2"), (22, "vsqrt"), (23, "vasin"),
        (24, "vnrcp"), (26, "vnsin"), (28, "vrexp2"),
    )),
    *vfpu_subtable_rows(0xD0200000, (
        (0, "vrnds"), (1, "vrndi"), (2, "vrndf1"), (3, "vrndf2"),
        (18, "vf2h"), (19, "vh2f"), (22, "vsbz"), (23, "vlgb"),
        (24, "vuc2ifs"), (25, "vc2i"), (26, "vus2i"), (27, "vs2i"),
        (28, "vi2uc"), (29, "vi2c"), (30, "vi2us"), (31, "vi2s"),
    )),
    *vfpu_subtable_rows(0xD0400000, (
        (0, "vsrt1"), (1, "vsrt2"), (2, "vbfy1"), (3, "vbfy2"),
        (4, "vocp"), (5, "vsocp"), (6, "vfad"), (7, "vavg"),
        (8, "vsrt3"), (9, "vsrt4"), (10, "vsgn"),
        (25, "vt4444"), (26, "vt5551"), (27, "vt5650"),
    )),
    *[
        Row(
            "vcst_%02u" % selector,
            0xD0600000 | (selector << 16),
            (VFPU_DEST8, VFPU_SIZE_HIGH),
            ("main",),
            readiness="recognized_unimplemented",
            vectors=v(0xD0600000 | (selector << 16)),
        )
        for selector in range(1, 20)
    ],
    *[
        vfpu_payload_row(name, 0xD0000000 | (selector << 21),
                         VFPU_PAYLOAD21)
        for selector, name in (
            (16, "vf2in"), (17, "vf2iz"), (18, "vf2iu"),
            (19, "vf2id"), (20, "vi2f"), (21, "vcmov"),
        )
    ],
    vfpu_payload_row("vwbn", 0xD3000000, VFPU_PAYLOAD24),
    vfpu_payload_row("viim", 0xDF000000, VFPU_PAYLOAD23),
    vfpu_payload_row("vfim", 0xDF800000, VFPU_PAYLOAD23),
    vfpu_payload_row("vmmul", 0xF0000000, VFPU_PAYLOAD23),
    vfpu_payload_row("vhtfm2_vtfm2", 0xF0800000, VFPU_PAYLOAD23),
    vfpu_payload_row("vhtfm3_vtfm3", 0xF1000000, VFPU_PAYLOAD23),
    vfpu_payload_row("vhtfm4_vtfm4", 0xF1800000, VFPU_PAYLOAD23),
    vfpu_payload_row("vmscl", 0xF2000000, VFPU_PAYLOAD23),
    vfpu_payload_row("vcrsp_vqmul", 0xF2800000, VFPU_PAYLOAD23),
    *[
        Row(name, 0xF3800000 | (selector << 16),
            (VFPU_PAYLOAD16, VFPU_BIT20), ("main",),
            readiness="recognized_unimplemented",
            vectors=v(0xF3800000 | (selector << 16)))
        for selector, name in (
            (0, "vmmov"), (3, "vmidt"), (6, "vmzero"), (7, "vmone"),
        )
    ],
    vfpu_payload_row("vrot", 0xF3A00000, VFPU_PAYLOAD21),

    # Loads/stores and cache visibility operations. No memory ABI is implied.
    *[i(name, op, **(EXEC if name in ("lb", "lh", "lwl", "lw", "lbu",
                                      "lhu", "lwr", "sb", "sh", "swl",
                                      "sw", "swr", "ll", "sc") else {}))
      for name, op in (
        ("lb", None), ("lh", None), ("lwl", None), ("lw", None),
        ("lbu", None), ("lhu", None), ("lwr", None),
        ("sb", None), ("sh", None), ("swl", None), ("sw", None),
        ("swr", None), ("ll", 0x30), ("sc", 0x38))],
    # The ordering boundary is executable, but selector, geometry, and
    # cross-agent effects remain fail-closed in the interpreter until the
    # HW-CACHE-001/-002 evidence admits them.
    i("cache", 0x2F, (RS, CACHE_OP, IMM), **CACHE_BARRIER_EXEC),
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
        vectors=v(0xD4000000), **VFPU_PARTIAL_MEMORY_EXEC),
    Row("lvrq", 0xD4000002, (RS, VT5, IMM14, VT1), ("main",),
        vectors=v(0xD4000002), **VFPU_PARTIAL_MEMORY_EXEC),
    Row("svlq", 0xF4000000, (RS, VT5, IMM14, VT1), ("main",),
        vectors=v(0xF4000000), **VFPU_PARTIAL_MEMORY_EXEC),
    Row("svrq", 0xF4000002, (RS, VT5, IMM14, VT1), ("main",),
        vectors=v(0xF4000002), **VFPU_PARTIAL_MEMORY_EXEC),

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
    # HW-IRQ-002 pins the rd=0 selector as an independent immediate 0/1
    # interrupt-admission latch for kernel execution. Runtime validity and
    # value gates retain the unproven reset, user, and non-boolean cases.
    Row("mfic", 0x70000024, (RT,), vectors=v(0x70000024),
        **IRQ_CONTROL_EXEC),
    Row("mtic", 0x70000026, (RT,), vectors=v(0x70000026),
        **IRQ_CONTROL_EXEC),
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
    "sync_barrier_v1",
    "cache_barrier_v1",
    "cop0_transfer_v1",
    "exception_return_v1",
    "cop1_transfer_v1",
    "cop1_memory_v1",
    "cop1_move_v1",
    "cop1_sign_v1",
    "cop1_compare_v1",
    "cop1_convert_v1",
    "cop1_arith_v1",
    "cop1_control_v1",
    "cop1_branch_v1",
    "vfpu_transport_v1",
    "vfpu_memory_v1",
    "vfpu_partial_memory_v1",
    "vfpu_prefix_v1",
    "interrupt_control_v1",
)
CONTROL = ("linear", "branch", "branch_likely", "call", "call_likely",
           "jump", "jump_register", "call_register", "exception",
           "exception_return")
