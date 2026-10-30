#!/usr/bin/env python3
"""Validate and deterministically generate the Allegrex C++17 decode API."""

import argparse
import importlib.util
import os
import pathlib
import sys

MAX_DECODED_OPERANDS = 5

# These names and geometries are generator-owned validation contracts. They
# intentionally do not derive from the mutable spec tables: otherwise deleting
# a table and rebuilding the spec's required-name tuple could erase the check.
REQUIRED_SELECTOR_CONTRACT = {
    "primary": (0x00000000, 0x00000000, 26, 6),
    "special_funct": (0xFC000000, 0x00000000, 0, 6),
    "regimm_rt": (0xFC000000, 0x04000000, 16, 5),
    "cop0_rs": (0xFC000000, 0x40000000, 21, 5),
    "cop1_rs": (0xFC000000, 0x44000000, 21, 5),
    "cop2_rs": (0xFC000000, 0x48000000, 21, 5),
    "special2_funct": (0xFC000000, 0x70000000, 0, 6),
    "special3_funct": (0xFC000000, 0x7C000000, 0, 6),
}

# This contract is expanded only alongside concrete interpreter semantics.
# It is deliberately generator-owned: mutable spec metadata cannot promote an
# instruction or swap its binding while retaining execution authorization.
_INTEGER_CORE_INSTRUCTIONS = (
    "sll", "srl", "rotr", "sra", "sllv", "srlv", "rotrv", "srav",
    "jr", "jalr", "movz", "movn", "mfhi", "mthi", "mflo", "mtlo",
    "clz", "clo", "mult", "multu", "div", "divu", "madd", "maddu",
    "add", "addu", "sub", "subu", "and", "or", "xor", "nor", "slt", "sltu",
    "max", "min", "msub", "msubu", "bltz", "bgez", "bltzl", "bgezl",
    "bltzal", "bgezal", "bltzall", "bgezall", "j", "jal", "beq", "bne",
    "blez", "bgtz", "addi", "addiu", "slti", "sltiu", "andi", "ori", "xori",
    "lui", "beql", "bnel", "blezl", "bgtzl", "lb", "lh", "lwl", "lw",
    "lbu", "lhu", "lwr", "sb", "sh", "swl", "sw", "swr", "ext", "ins",
    "seb", "seh", "bitrev", "wsbh", "wsbw", "ll", "sc",
)
IMPLEMENTED_SEMANTICS_CONTRACT = {
    **{name: "integer_core_v1" for name in _INTEGER_CORE_INSTRUCTIONS},
    "syscall": "syscall_exception_v1",
    "break": "breakpoint_exception_v1",
    "sync": "sync_barrier_v1",
    "cache": "cache_barrier_v1",
    "mfc0_status": "cop0_transfer_v1",
    "mfc0_cause": "cop0_transfer_v1",
    "mfc0_config": "cop0_transfer_v1",
    "mfc0_register24": "cop0_transfer_v1",
    "mfc0_epc": "cop0_transfer_v1",
    "mfc0_ebase": "cop0_transfer_v1",
    "mfc0_error_epc": "cop0_transfer_v1",
    "mfc0_cpuid": "cop0_transfer_v1",
    "mfc0_count": "cop0_transfer_v1",
    "mtc0_count": "cop0_transfer_v1",
    "mtc0_compare": "cop0_transfer_v1",
    "mtc0_status": "cop0_transfer_v1",
    "mtc0_cause": "cop0_transfer_v1",
    "mtc0_tag_lo": "cop0_transfer_v1",
    "mtc0_tag_hi": "cop0_transfer_v1",
    "mtc0_epc": "cop0_transfer_v1",
    "mtc0_ebase": "cop0_transfer_v1",
    "mtc0_error_epc": "cop0_transfer_v1",
    "cfc0": "cop0_transfer_v1",
    "ctc0": "cop0_transfer_v1",
    "eret": "exception_return_v1",
    "mfc1": "cop1_transfer_v1",
    "mtc1": "cop1_transfer_v1",
    "lwc1": "cop1_memory_v1",
    "swc1": "cop1_memory_v1",
    "movs": "cop1_move_v1",
    "abss": "cop1_sign_v1",
    "negs": "cop1_sign_v1",
    "cfs": "cop1_compare_v1",
    "cuns": "cop1_compare_v1",
    "ceqs": "cop1_compare_v1",
    "cueqs": "cop1_compare_v1",
    "colts": "cop1_compare_v1",
    "cults": "cop1_compare_v1",
    "coles": "cop1_compare_v1",
    "cules": "cop1_compare_v1",
    "csfs": "cop1_compare_v1",
    "cngles": "cop1_compare_v1",
    "cseqs": "cop1_compare_v1",
    "cngls": "cop1_compare_v1",
    "clts": "cop1_compare_v1",
    "cnges": "cop1_compare_v1",
    "cles": "cop1_compare_v1",
    "cngts": "cop1_compare_v1",
    "truncws": "cop1_convert_v1",
    "ceilws": "cop1_convert_v1",
    "floorws": "cop1_convert_v1",
    "cvtws": "cop1_convert_v1",
    "cvtsw": "cop1_convert_v1",
    "adds": "cop1_arith_v1",
    "subs": "cop1_arith_v1",
    "muls": "cop1_arith_v1",
    "divs": "cop1_arith_v1",
    "sqrts": "cop1_arith_v1",
    "cfc1_fcr0": "cop1_control_v1",
    "cfc1_fcr25": "cop1_control_v1",
    "cfc1_fcr26": "cop1_control_v1",
    "cfc1_fcr27": "cop1_control_v1",
    "cfc1_fcr28": "cop1_control_v1",
    "cfc1_fcr31": "cop1_control_v1",
    "ctc1_fcr0": "cop1_control_v1",
    "ctc1_fcr31": "cop1_control_v1",
    "bc1f": "cop1_branch_v1",
    "bc1t": "cop1_branch_v1",
    "bc1fl": "cop1_branch_v1",
    "bc1tl": "cop1_branch_v1",
    "mfv": "vfpu_transport_v1",
    "mtv": "vfpu_transport_v1",
    "lvs": "vfpu_memory_v1",
    "svs": "vfpu_memory_v1",
    "lvq": "vfpu_memory_v1",
    "svq": "vfpu_memory_v1",
    "lvlq": "vfpu_partial_memory_v1",
    "lvrq": "vfpu_partial_memory_v1",
    "svlq": "vfpu_partial_memory_v1",
    "svrq": "vfpu_partial_memory_v1",
    "vpfxs": "vfpu_prefix_v1",
    "vpfxt": "vfpu_prefix_v1",
    "vpfxd": "vfpu_prefix_v1",
    "mfic": "interrupt_control_v1",
    "mtic": "interrupt_control_v1",
}
IMPLEMENTED_SEMANTICS_BINDINGS = frozenset(
    IMPLEMENTED_SEMANTICS_CONTRACT.values())
MAIN_ONLY_PROFILE_CONTRACT = frozenset(
    ("mfv", "mtv", "lvs", "svs", "lvq", "svq", "vpfxs", "vpfxt",
     "vpfxd", "vwbq", "cfc0", "ctc0", "mtc0_ebase", "cfc1_fcr0",
     "cfc1_fcr25", "cfc1_fcr26", "cfc1_fcr27", "cfc1_fcr28",
     "cfc1_fcr31", "ctc1_fcr0", "ctc1_fcr31", "lvlq", "lvrq",
     "svlq", "svrq"))
MAIN_ONLY_PRIMARY_CONTRACT = frozenset(
    (0x12, 0x18, 0x19, 0x1B, 0x34, 0x37, 0x3C))
SHARED_COP1_PROFILE_CONTRACT = frozenset(
    ("mfc1", "mtc1", "lwc1", "swc1", "movs", "bc1f", "bc1t",
     "bc1fl", "bc1tl"))
# Scalar arithmetic formats are architecturally shared by both Allegrex cores.
# Keep this geometry generator-owned so mutable row names cannot hide a
# Main-only profile regression in the recognition-only COP1 surface.
SHARED_COP1_FORMAT_CONTRACT = frozenset((16, 20))
SHARED_TRAPPING_INTEGER_PROFILE_CONTRACT = frozenset(
    ("add", "addi", "sub", "sync"))
SHARED_INTERRUPT_CONTROL_PROFILE_CONTRACT = frozenset(("mfic", "mtic"))
SHARED_CP0_PROFILE_CONTRACT = frozenset(
    ("mfc0_status", "mfc0_cause", "mfc0_epc", "mfc0_ebase",
     "mfc0_error_epc", "mfc0_cpuid", "mtc0_epc", "mtc0_error_epc",
     "eret",
     "mfc0_count", "mtc0_count", "mtc0_compare", "mtc0_status",
     "mtc0_cause"))


class GenError(Exception):
    """A deterministic validation or generation failure."""


def fail(message):
    raise GenError(message)


def load_spec(path):
    module_spec = importlib.util.spec_from_file_location("allegrex_spec", path)
    if module_spec is None or module_spec.loader is None:
        fail("cannot load ISA spec")
    module = importlib.util.module_from_spec(module_spec)
    sys.modules[module_spec.name] = module
    module_spec.loader.exec_module(module)
    return module


def validate(spec):
    rows = spec.ROWS
    if not rows:
        fail("ISA table is empty")
    names = set()
    for row in rows:
        if not row.name or row.name in names:
            fail("missing or duplicate instruction name: %r" % row.name)
        names.add(row.name)
        if not isinstance(row.mask, int) or not 0 <= row.mask <= 0xFFFFFFFF:
            fail("%s: mask is not a 32-bit unsigned value" % row.name)
        if not isinstance(row.match, int) or not 0 <= row.match <= 0xFFFFFFFF:
            fail("%s: match is not a 32-bit unsigned value" % row.name)
        if row.match & ~row.mask:
            fail("%s: match contains operand bits" % row.name)
        if len(row.operands) > MAX_DECODED_OPERANDS:
            fail("%s: too many operands for DecodeResult" % row.name)
        operand_bits = 0
        operand_names = set()
        for operand in row.operands:
            if (operand.name in operand_names or operand.shift < 0 or operand.width <= 0 or
                    operand.shift + operand.width > 32):
                fail("%s: invalid/duplicate operand %s" % (row.name, operand.name))
            operand_names.add(operand.name)
            if operand_bits & operand.mask:
                fail("%s: overlapping operands" % row.name)
            if operand.mask & row.mask:
                fail("%s: operand bits overlap fixed mask" % row.name)
            operand_bits |= operand.mask
        if (row.mask | operand_bits) != 0xFFFFFFFF:
            fail("%s: encoding has undeclared bits" % row.name)
        if not row.vectors:
            fail("%s: missing canonical vectors" % row.name)
        if row.profiles == () or any(profile not in spec.PROFILES for profile in row.profiles):
            fail("%s: profile violation: invalid profile set" % row.name)
        if row.readiness not in spec.READINESS or row.control not in spec.CONTROL:
            fail("%s: invalid readiness/control metadata" % row.name)
        if row.semantics_binding is not None and row.semantics_binding not in spec.SEMANTICS_BINDINGS:
            fail("%s: unknown semantics binding" % row.name)
        if row.readiness == "executable":
            if row.semantics_binding is None:
                fail("%s: executable readiness requires a semantics binding" % row.name)
            if row.semantics_binding not in IMPLEMENTED_SEMANTICS_BINDINGS:
                fail("%s: executable readiness has no implemented semantics binding" % row.name)
        elif row.semantics_binding is not None:
            fail("%s: semantics binding requires executable readiness" % row.name)
        expected_binding = IMPLEMENTED_SEMANTICS_CONTRACT.get(row.name)
        if expected_binding is None:
            if row.readiness == "executable":
                fail("%s: executable instruction is absent from generator semantics contract" %
                     row.name)
        elif (row.readiness != "executable" or
              row.semantics_binding != expected_binding):
            fail("%s: semantics binding differs from generator contract" % row.name)
        if row.name in ("mfvme", "mtvme", "dbreak") and row.profiles != ("me",):
            fail("%s: profile violation: ME instruction exposed outside ME" % row.name)
        if (row.name in MAIN_ONLY_PROFILE_CONTRACT and
                row.profiles != ("main",)):
            fail("%s: profile violation: main-only instruction exposed outside main" %
                 row.name)
        if (row.match >> 26 in MAIN_ONLY_PRIMARY_CONTRACT and
                row.profiles != ("main",)):
            fail("%s: profile violation: main-only opcode region exposed outside main" %
                 row.name)
        if (row.name in SHARED_COP1_PROFILE_CONTRACT and
                row.profiles != ("main", "me")):
            fail("%s: profile violation: shared COP1 instruction hidden from a core" %
                 row.name)
        if (row.match >> 26 == 0x11 and
                ((row.match >> 21) & 0x1F) in SHARED_COP1_FORMAT_CONTRACT and
                row.profiles != ("main", "me")):
            fail("%s: profile violation: shared COP1 format hidden from a core" %
                 row.name)
        if (row.name in SHARED_TRAPPING_INTEGER_PROFILE_CONTRACT and
                row.profiles != ("main", "me")):
            fail("%s: profile violation: shared trapping/barrier integer hidden from a core" %
                 row.name)
        if (row.name in SHARED_INTERRUPT_CONTROL_PROFILE_CONTRACT and
                row.profiles != ("main", "me")):
            fail("%s: profile violation: interrupt control hidden from a core" %
                 row.name)
        if (row.name in SHARED_CP0_PROFILE_CONTRACT and
                row.profiles != ("main", "me")):
            fail("%s: profile violation: shared CP0 instruction hidden from a core" %
                 row.name)

    for i, left in enumerate(rows):
        for right in rows[i + 1:]:
            common = left.mask & right.mask
            if ((left.match ^ right.match) & common) == 0:
                fail("ambiguous mask/match overlap: %s and %s" % (left.name, right.name))

    required_names = tuple(REQUIRED_SELECTOR_CONTRACT)
    if tuple(spec.REQUIRED_SELECTOR_TABLES) != required_names:
        fail("required selector contract differs from generator contract")
    for table_name, expected_geometry in REQUIRED_SELECTOR_CONTRACT.items():
        if table_name not in spec.SELECTOR_TABLES:
            fail("selector gap: missing required %s selector table" % table_name)
        table = spec.SELECTOR_TABLES[table_name]
        geometry = (table["parent_mask"], table["parent_match"],
                    table["shift"], table["width"])
        if geometry != expected_geometry:
            fail("required selector %s geometry was redefined" % table_name)
    for table_name, table in spec.SELECTOR_TABLES.items():
        width = table["width"]
        shift = table["shift"]
        values = table["values"]
        parent_mask = table["parent_mask"]
        parent_match = table["parent_match"]
        if width <= 0 or shift + width > 32 or (parent_match & parent_mask) != parent_match:
            fail("selector %s has invalid geometry" % table_name)
        selector_mask = ((1 << width) - 1) << shift
        if selector_mask & parent_mask:
            fail("selector %s overlaps its parent selector" % table_name)
        expected_selectors = set(range(1 << width))
        if set(values) != expected_selectors:
            missing = expected_selectors - set(values)
            if missing:
                fail("selector gap: %s[%d] is not explicitly classified" %
                     (table_name, min(missing)))
            fail("selector %s has out-of-range classifications" % table_name)
        for selector in range(1 << width):
            if values[selector] not in ("rows", "reserved", "incomplete"):
                fail("selector %s[%d] has invalid classification" % (table_name, selector))
            has_row = any((row.match & parent_mask) == parent_match and
                          ((row.match >> shift) & ((1 << width) - 1)) == selector
                          for row in rows)
            if has_row != (values[selector] == "rows"):
                fail("selector %s[%d] classification disagrees with rows" % (table_name, selector))

    def decode_raw(word):
        hits = [row for row in rows if (word & row.mask) == row.match]
        return hits[0] if len(hits) == 1 else None

    for row in rows:
        for raw, expected in row.vectors:
            raw &= 0xFFFFFFFF
            decoded = decode_raw(raw)
            if decoded is not row:
                fail("%s: canonical vector %08X decodes to %s" %
                     (row.name, raw, decoded.name if decoded else "unknown"))
            encoded = row.match
            for operand in row.operands:
                encoded |= raw & operand.mask
            if encoded != (expected & 0xFFFFFFFF):
                fail("%s: re-encode mismatch %08X != %08X" % (row.name, encoded, expected))
    return rows


def ident(name):
    return "k" + "".join(part.capitalize() for part in name.split("_"))


def generate_header(rows):
    ids = "\n".join("  %s," % ident(row.name) for row in rows)
    bindings = " ".join(
        "%s," % ident(binding)
        for binding in sorted({row.semantics_binding for row in rows
                               if row.semantics_binding is not None}))
    return f'''// Generated by gen_allegrex_isa.py. Do not edit.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace psprecomp::allegrex {{
enum class CpuProfile : std::uint8_t {{ kMain, kMediaEngine }};
enum class DecodeStatus : std::uint8_t {{ kDecoded, kUnknown, kProfileViolation }};
enum class ExecutionReadiness : std::uint8_t {{ kMetadataOnly, kRecognizedUnimplemented, kExecutable }};
enum class ExecutionSemanticsBinding : std::uint8_t {{ kNone, {bindings} }};
enum class ControlFlow : std::uint8_t {{ kLinear, kBranch, kBranchLikely, kCall, kCallLikely, kJump, kJumpRegister, kCallRegister, kException, kExceptionReturn }};
enum class OperandKind : std::uint8_t {{ kRs, kRt, kRd, kSa, kImm16, kUimm16, kTarget26, kCode20, kMsb, kExtSizeMinusOne, kLsb, kCacheOp, kVmeIndex, kFpr, kFt, kFs, kFd, kVpr7, kVfpuPayload16, kVfpuPayload21, kVfpuPayload23, kVfpuPayload24, kVfpuBit20, kVfpuDest8, kVfpuSizeHigh, kPrefixSt, kPrefixD, kVt5, kVt2, kVt1, kImm14 }};
enum class InstructionId : std::uint16_t {{
{ids}
  kCount
}};

struct OperandDescriptor {{ OperandKind kind; std::uint8_t shift; std::uint8_t width; bool is_signed; }};
struct InstructionInfo {{
  InstructionId id; std::string_view mnemonic; std::uint32_t mask; std::uint32_t match;
  std::uint16_t operand_offset; std::uint8_t operand_count; std::uint8_t profile_bits;
  ExecutionReadiness readiness; ExecutionSemanticsBinding semantics_binding; ControlFlow control;
}};
struct DecodedOperand {{ OperandKind kind; std::uint32_t raw; std::int32_t signed_value; }};
struct DecodeContext {{
  std::uint32_t pc = 0; std::string_view module; std::string_view segment;
  std::string_view edge_provenance; std::string_view post_relocation_digest;
  std::string_view last_executable_writer; std::uint64_t instruction_visibility_epoch = 0;
}};
struct Diagnostic {{
  DecodeStatus status = DecodeStatus::kUnknown; std::uint32_t pc = 0; std::uint32_t raw_word = 0;
  CpuProfile profile = CpuProfile::kMain; std::string module; std::string segment;
  std::string edge_provenance; std::string post_relocation_digest;
  std::string last_executable_writer; std::uint64_t instruction_visibility_epoch = 0;
  std::string message;
}};
struct DecodeResult {{
  DecodeStatus status = DecodeStatus::kUnknown; const InstructionInfo* instruction = nullptr;
  std::array<DecodedOperand, 5> operands{{}}; std::uint8_t operand_count = 0; Diagnostic diagnostic;
}};

DecodeResult decode(std::uint32_t word, CpuProfile profile, const DecodeContext& context = {{}});
DecodeResult decode_main(std::uint32_t word, const DecodeContext& context = {{}});
DecodeResult decode_media_engine(std::uint32_t word, const DecodeContext& context = {{}});
std::uint32_t canonical_encoding(const DecodeResult& decoded);
bool execution_gate(const DecodeResult& decoded, Diagnostic& diagnostic);
const InstructionInfo* instruction_table();
std::size_t instruction_count();
}}  // namespace psprecomp::allegrex
'''


def generate_source(rows):
    operand_pool = []
    offsets = []
    for row in rows:
        offsets.append(len(operand_pool))
        operand_pool.extend(row.operands)
    kinds = {"rs":"kRs", "rt":"kRt", "rd":"kRd", "sa":"kSa", "imm16":"kImm16",
             "uimm16":"kUimm16", "target26":"kTarget26", "code20":"kCode20",
             "msb":"kMsb", "ext_size_minus_one":"kExtSizeMinusOne",
             "lsb":"kLsb", "cache_op":"kCacheOp",
             "vme_index":"kVmeIndex", "fpr":"kFpr", "ft":"kFt",
             "fs":"kFs", "fd":"kFd",
             "vpr7":"kVpr7",
             "vfpu_payload16":"kVfpuPayload16",
             "vfpu_payload21":"kVfpuPayload21",
             "vfpu_payload23":"kVfpuPayload23",
             "vfpu_payload24":"kVfpuPayload24",
             "vfpu_bit20":"kVfpuBit20",
             "vfpu_dest8":"kVfpuDest8",
             "vfpu_size_high":"kVfpuSizeHigh",
             "prefix_st":"kPrefixSt",
             "prefix_d":"kPrefixD", "vt5":"kVt5", "vt2":"kVt2",
             "vt1":"kVt1", "imm14":"kImm14"}
    controls = {name: "k" + "".join(p.capitalize() for p in name.split("_"))
                for name in ("linear", "branch", "branch_likely", "call", "call_likely", "jump",
                             "jump_register", "call_register", "exception", "exception_return")}
    readiness = {"metadata_only":"kMetadataOnly", "recognized_unimplemented":"kRecognizedUnimplemented", "executable":"kExecutable"}
    ops = "\n".join("  {OperandKind::%s, %d, %d, %s}," %
                    (kinds[o.name], o.shift, o.width, "true" if o.signed else "false") for o in operand_pool)
    infos = []
    for index, row in enumerate(rows):
        profiles = (1 if "main" in row.profiles else 0) | (2 if "me" in row.profiles else 0)
        binding = ident(row.semantics_binding) if row.semantics_binding is not None else "kNone"
        infos.append('  {InstructionId::%s, "%s", 0x%08Xu, 0x%08Xu, %d, %d, %d, ExecutionReadiness::%s, ExecutionSemanticsBinding::%s, ControlFlow::%s},' %
                     (ident(row.name), row.name, row.mask, row.match, offsets[index], len(row.operands),
                      profiles, readiness[row.readiness], binding, controls[row.control]))
    executable_cases = "\n".join(
        "    case InstructionId::%s: return binding == "
        "ExecutionSemanticsBinding::%s;" % (ident(name), ident(binding))
        for name, binding in IMPLEMENTED_SEMANTICS_CONTRACT.items())
    return '''// Generated by gen_allegrex_isa.py. Do not edit.
#include "allegrex_isa.generated.h"
#include <sstream>
#include <utility>

namespace psprecomp::allegrex {
namespace {
constexpr OperandDescriptor kOperands[] = {
%s
};
constexpr InstructionInfo kInstructions[] = {
%s
};

constexpr std::uint32_t field_mask(std::uint8_t width) {
  return width == 32u ? 0xFFFFFFFFu : (std::uint32_t{1} << width) - 1u;
}

// Readiness is descriptive metadata. Execution authorization also requires a
// generator-owned binding to concrete semantics for the decoded instruction.
constexpr bool has_execution_semantics(
    InstructionId id, ExecutionSemanticsBinding binding) {
  switch (id) {
%s
    default: return false;
  }
}

Diagnostic make_diagnostic(DecodeStatus status, std::uint32_t word, CpuProfile profile,
                           const DecodeContext& context, std::string message) {
  return {status, context.pc, word, profile, std::string(context.module), std::string(context.segment),
          std::string(context.edge_provenance), std::string(context.post_relocation_digest),
          std::string(context.last_executable_writer), context.instruction_visibility_epoch, std::move(message)};
}
}  // namespace

DecodeResult decode(std::uint32_t word, CpuProfile profile, const DecodeContext& context) {
  DecodeResult result;
  const InstructionInfo* physical = nullptr;
  for (const auto& info : kInstructions) {
    if ((word & info.mask) == info.match) {
      if (physical != nullptr) {
        result.diagnostic = make_diagnostic(DecodeStatus::kUnknown, word, profile, context, "internal ambiguous Allegrex decode");
        return result;
      }
      physical = &info;
    }
  }
  if (physical == nullptr) {
    std::ostringstream text; text << "unknown Allegrex instruction word 0x" << std::hex << word;
    result.diagnostic = make_diagnostic(DecodeStatus::kUnknown, word, profile, context, text.str());
    return result;
  }
  const std::uint8_t profile_bit = profile == CpuProfile::kMain ? 1u : 2u;
  if ((physical->profile_bits & profile_bit) == 0) {
    result.status = DecodeStatus::kProfileViolation;
    result.instruction = physical;
    result.diagnostic = make_diagnostic(result.status, word, profile, context,
      std::string("instruction '") + std::string(physical->mnemonic) + "' is not valid for this CPU profile");
    return result;
  }
  result.status = DecodeStatus::kDecoded;
  result.instruction = physical;
  result.diagnostic = make_diagnostic(result.status, word, profile, context, "decoded Allegrex instruction");
  result.operand_count = physical->operand_count;
  for (std::uint8_t index = 0; index < physical->operand_count; ++index) {
    const auto& descriptor = kOperands[physical->operand_offset + index];
    const std::uint32_t mask = field_mask(descriptor.width);
    const std::uint32_t raw = (word >> descriptor.shift) & mask;
    std::int32_t signed_value = static_cast<std::int32_t>(raw);
    if (descriptor.is_signed && (raw & (std::uint32_t{1} << (descriptor.width - 1u))) != 0) {
      signed_value = static_cast<std::int32_t>(raw | (~mask));
    }
    result.operands[index] = {descriptor.kind, raw, signed_value};
  }
  return result;
}

DecodeResult decode_main(std::uint32_t word, const DecodeContext& context) { return decode(word, CpuProfile::kMain, context); }
DecodeResult decode_media_engine(std::uint32_t word, const DecodeContext& context) { return decode(word, CpuProfile::kMediaEngine, context); }

std::uint32_t canonical_encoding(const DecodeResult& decoded) {
  if (decoded.status != DecodeStatus::kDecoded || decoded.instruction == nullptr) return 0;
  std::uint32_t word = decoded.instruction->match;
  for (std::uint8_t index = 0; index < decoded.operand_count; ++index) {
    const auto& descriptor = kOperands[decoded.instruction->operand_offset + index];
    const std::uint32_t mask = field_mask(descriptor.width);
    word |= (decoded.operands[index].raw & mask) << descriptor.shift;
  }
  return word;
}

bool execution_gate(const DecodeResult& decoded, Diagnostic& diagnostic) {
  if (decoded.status != DecodeStatus::kDecoded || decoded.instruction == nullptr) {
    diagnostic = decoded.diagnostic;
    return false;
  }
  if (decoded.instruction->readiness != ExecutionReadiness::kExecutable ||
      decoded.instruction->semantics_binding == ExecutionSemanticsBinding::kNone ||
      !has_execution_semantics(decoded.instruction->id,
                               decoded.instruction->semantics_binding)) {
    diagnostic = decoded.diagnostic;
    diagnostic.status = decoded.status;
    diagnostic.raw_word = canonical_encoding(decoded);
    diagnostic.message = std::string("instruction '") + std::string(decoded.instruction->mnemonic) +
      "' is recognized but has no executable semantics";
    return false;
  }
  return true;
}

const InstructionInfo* instruction_table() { return kInstructions; }
std::size_t instruction_count() { return sizeof(kInstructions) / sizeof(kInstructions[0]); }
}  // namespace psprecomp::allegrex
''' % (ops, "\n".join(infos), executable_cases)


def write_if_changed(path, content):
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.read_text(encoding="utf-8") == content:
        return
    path.write_text(content, encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("output_dir", type=pathlib.Path)
    parser.add_argument("--spec", type=pathlib.Path,
                        default=pathlib.Path(__file__).with_name("allegrex_isa.py"))
    args = parser.parse_args()
    try:
        rows = validate(load_spec(args.spec.resolve()))
        write_if_changed(args.output_dir / "allegrex_isa.generated.h", generate_header(rows))
        write_if_changed(args.output_dir / "allegrex_isa.generated.cpp", generate_source(rows))
    except (GenError, OSError, ValueError) as error:
        print("ISA generation failed: %s" % error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
