#include "dispatch_miss_ring.hpp"

#include <fstream>
#include <sstream>

namespace psprecomp::dispatch {
namespace {

const char* selection_status_name(const std::uint32_t value) noexcept {
  switch (static_cast<CompiledSelectionStatus>(value)) {
    case CompiledSelectionStatus::Found:
      return "Found";
    case CompiledSelectionStatus::NoEntry:
      return "NoEntry";
    case CompiledSelectionStatus::InvalidCpuState:
      return "InvalidCpuState";
    case CompiledSelectionStatus::ProfileMismatch:
      return "ProfileMismatch";
    case CompiledSelectionStatus::ProvenanceMismatch:
      return "ProvenanceMismatch";
    case CompiledSelectionStatus::DelayFrontierMismatch:
      return "DelayFrontierMismatch";
    case CompiledSelectionStatus::Ambiguous:
      return "Ambiguous";
  }
  return "UnknownSelectionStatus";
}

const char* compiled_exit_reason_name(const std::uint32_t value) noexcept {
  switch (value) {
    case PSPRECOMP_COMPILED_EXIT_NONE:
      return "None";
    case PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE:
      return "BlockComplete";
    case PSPRECOMP_COMPILED_EXIT_ABI_MISMATCH:
      return "AbiMismatch";
    case PSPRECOMP_COMPILED_EXIT_ENTRY_MISMATCH:
      return "EntryMismatch";
    case PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH:
      return "DelayStateMismatch";
    case PSPRECOMP_COMPILED_EXIT_PROFILE_MISMATCH:
      return "ProfileMismatch";
    case PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH:
      return "ProvenanceMismatch";
    case PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET:
      return "InstructionBudget";
    case PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY:
      return "EventBoundary";
    case PSPRECOMP_COMPILED_EXIT_CYCLE_EXHAUSTED:
      return "CycleExhausted";
    case PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT:
      return "InstructionFetchFault";
    case PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH:
      return "ContentMismatch";
    case PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION:
      return "UnsupportedInstruction";
    case PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT:
      return "DataStoreFault";
    case PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT:
      return "ControlInDelaySlot";
    case PSPRECOMP_COMPILED_EXIT_PROTOCOL_VIOLATION:
      return "ProtocolViolation";
    case PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE:
      return "InvalidCpuState";
    case PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION:
      return "HostException";
    case PSPRECOMP_COMPILED_EXIT_MEMORY_CLASSIFICATION_MISMATCH:
      return "MemoryClassificationMismatch";
    case PSPRECOMP_COMPILED_EXIT_MEMORY_DISPATCH_REJECTED:
      return "MemoryDispatchRejected";
    case PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER:
      return "RuntimeBarrier";
    case PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT:
      return "DataLoadFault";
    case PSPRECOMP_COMPILED_EXIT_COPROCESSOR_UNUSABLE:
      return "CoprocessorUnusable";
    case PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW:
      return "ArithmeticOverflow";
    default:
      return "UnknownExitReason";
  }
}

}  // namespace

std::string format_dispatch_miss_record(const DispatchMissRecord& record) {
  std::ostringstream out;
  out << "seq=" << record.sequence << " cycle=" << record.cycle
      << " kind=" << (record.kind == DispatchMissKind::RegistryMiss
                          ? "RegistryMiss"
                          : "CompiledDecline")
      << " pc=0x" << std::hex << record.pc;
  if (record.kind == DispatchMissKind::RegistryMiss) {
    out << " reason=" << selection_status_name(record.reason);
  } else {
    out << " reason=" << compiled_exit_reason_name(record.reason)
        << " replayed=" << (record.replayed ? "true" : "false")
        << " detail=" << std::dec << record.detail << " address=0x"
        << std::hex << record.address << " raw_word=0x" << record.raw_word
        << " expected_word=0x" << record.expected_word;
  }
  out << std::dec << " module=" << record.provenance.module
      << " segment=" << record.provenance.segment
      << " edge=" << record.provenance.edge
      << " post_relocation_digest=" << record.provenance.post_relocation_digest
      << " last_executable_writer=" << record.provenance.last_executable_writer
      << " instruction_visibility_epoch="
      << record.provenance.instruction_visibility_epoch;
  return out.str();
}

bool dump_dispatch_misses_log(const DispatchMissRing& ring,
                              const std::string& path) {
  std::ofstream file(path, std::ios::out | std::ios::trunc);
  if (!file.is_open()) return false;
  const auto retained = ring.size();
  const auto total = ring.total_recorded();
  const auto evicted = total - retained;
  file << "# dispatch_misses.log -- post-mortem dump, not a live stream\n";
  file << "# capacity=" << ring.capacity() << " total_recorded=" << total
       << " retained=" << retained << " evicted=" << evicted << '\n';
  for (const auto& record : ring.query_all()) {
    file << format_dispatch_miss_record(record) << '\n';
  }
  return file.good();
}

}  // namespace psprecomp::dispatch
