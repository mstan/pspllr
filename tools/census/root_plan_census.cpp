// Root-plan every catalog entry in every Flash0 module and group the
// rejections by the ISA row that actually blocked them.
//
// The earlier one-off census grouped blocking words by major opcode. That
// conflates disjoint populations: opcode 0x11 is the COP1 major opcode, and
// the ISA table splits it into rows the C emitter admits (MFC1, MTC1, MOV.S,
// the pinned CFC1 control reads, and CTC1 to FCR0) and rows that are
// executable at the ISA/interpreter level but not admitted into any compiled
// block (single-precision arithmetic, the unary and conversion forms, every
// C.cond.S comparison, and CTC1 to FCR31 -- the last gated fail-closed on any
// write that would enable a floating-point exception). Only the
// emitter-admitted rows are candidates for further emitter work; admitting
// the rest would attach semantics the project has not measured for the
// compiled tier specifically (the interpreter has already measured them).
//
// So this reports the mnemonic and execution readiness of each blocking word
// rather than its opcode field, which is the resolution the prioritisation
// decision actually needs. It reads the locked dump only and writes nothing
// derived from it.

#include "allegrex_isa.generated.h"
#include "prx_entry_catalog.hpp"
#include "prx_loader.hpp"
#include "rooted_block_planner.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace pa = psprecomp::allegrex;
namespace pb = psprecomp::baremetal;
namespace pd = psprecomp::recompiler::discovery;
namespace pr = psprecomp::recompiler;

constexpr std::uint32_t kKernelBase = 0x88000000U;

// The stem becomes a generated C symbol, so every character outside the
// identifier alphabet has to be folded. A module filename carries a dot,
// which silently turns every request into an InvalidRequest rejection that
// looks exactly like a real planner refusal.
std::string symbol_stem(const std::string& text) {
  std::string stem;
  stem.reserve(text.size());
  for (const auto character : text) {
    const auto value = static_cast<unsigned char>(character);
    stem.push_back((std::isalnum(value) != 0) ? static_cast<char>(value) : '_');
  }
  return stem;
}

pr::CBlockIdentity identity(const std::string& stem) {
  return {symbol_stem(stem), "", "", "", "", "PrxImage", 1U};
}

std::string hex32(const std::uint32_t value) {
  std::ostringstream stream;
  stream << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
  return stream.str();
}

std::string readiness_name(const pa::ExecutionReadiness readiness) {
  switch (readiness) {
    case pa::ExecutionReadiness::kExecutable:
      return "executable";
    case pa::ExecutionReadiness::kRecognizedUnimplemented:
      return "recognized-unimplemented";
    case pa::ExecutionReadiness::kMetadataOnly:
      return "metadata-only";
  }
  return "unknown-readiness";
}

// A blocking word is attributed to the ISA row that decodes it, so that an
// executable row and a recognition-only row sharing a major opcode never
// collapse into one bucket.
struct RowKey final {
  std::string mnemonic;
  std::string readiness;

  bool operator<(const RowKey& other) const {
    if (mnemonic != other.mnemonic) return mnemonic < other.mnemonic;
    return readiness < other.readiness;
  }
};

struct RowTally final {
  std::size_t roots = 0U;
  std::set<std::uint32_t> words;
  std::set<std::string> modules;
  // Retained so a bucket can always be traced back to a concrete planner
  // rejection instead of being trusted on its count alone.
  std::string first_diagnostic;
};

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: psprecomp-root-plan-census <flash0-directory>\n";
    return 2;
  }
  const std::filesystem::path root(argv[1]);
  std::vector<std::filesystem::path> modules;
  // A single module is accepted so the sweep can be validated against a case
  // whose root accounting is already pinned by a committed regression before
  // its corpus-wide numbers are believed.
  if (std::filesystem::is_regular_file(root)) {
    modules.push_back(root);
  } else if (!std::filesystem::is_directory(root)) {
    std::cerr << "not a file or directory: " << root.string() << "\n";
    return 2;
  }
  for (const auto& entry :
       std::filesystem::recursive_directory_iterator(
           std::filesystem::is_directory(root) ? root : root.parent_path())) {
    if (!std::filesystem::is_directory(root)) break;
    if (!entry.is_regular_file()) continue;
    auto extension = entry.path().extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char character) {
                     return static_cast<char>(std::tolower(character));
                   });
    if (extension == ".prx") modules.push_back(entry.path());
  }
  std::sort(modules.begin(), modules.end());

  std::size_t modules_loaded = 0U;
  std::size_t modules_failed = 0U;
  std::size_t total_roots = 0U;
  std::size_t planned_roots = 0U;
  std::size_t blocked_roots = 0U;
  std::size_t unattributed_roots = 0U;
  std::map<RowKey, RowTally> tally;

  for (const auto& module : modules) {
    const auto module_name = module.filename().string();
    pb::LoadedPrx loaded;
    try {
      loaded = pb::PrxImage::from_file(module.string(),
                                       pb::RelocationDialect::loadcore)
                   .load(kKernelBase);
    } catch (const std::exception&) {
      ++modules_failed;
      continue;
    }
    const auto catalog = pd::catalog_prx_entries(
        loaded, pd::PrxEntryCore::Main, pd::PrxEntryProfile::Main);
    if (!catalog.succeeded()) {
      ++modules_failed;
      continue;
    }
    ++modules_loaded;

    for (std::size_t index = 0U; index < catalog.entries.size(); ++index) {
      ++total_roots;
      auto stem = identity("census_" + module_name + "_" +
                           std::to_string(index));
      const auto plan = pd::plan_rooted_main_block(
          loaded, catalog, catalog.entries[index].pc, stem);
      if (plan.succeeded()) {
        ++planned_roots;
        continue;
      }
      ++blocked_roots;

      // The planner reports the offending word structurally, so no diagnostic
      // string parsing is involved in the attribution.
      const auto word = plan.grammar_diagnostic.raw_word;
      if (plan.grammar_diagnostic.message.empty()) {
        ++unattributed_roots;
        continue;
      }
      // Window exhaustion implicates no instruction at all. When the prefix
      // planner runs out of window without finding a terminal it rejects with
      // the root's own pc and a literal zero word, so decoding that word would
      // silently file the root under SLL, the canonical all-zero encoding, and
      // make a window-length problem look like an instruction problem. The two
      // demand opposite responses, so they get separate buckets.
      const bool window_exhausted =
          word == 0U && plan.grammar_diagnostic.pc == catalog.entries[index].pc;
      RowKey key;
      const auto decoded = pa::decode_main(word);
      if (window_exhausted) {
        key.mnemonic = "<window-exhausted>";
        key.readiness = "no-row-implicated";
      } else if (decoded.status == pa::DecodeStatus::kDecoded &&
          decoded.instruction != nullptr) {
        key.mnemonic = std::string(decoded.instruction->mnemonic);
        key.readiness = readiness_name(decoded.instruction->readiness);
      } else {
        key.mnemonic = "<undecoded>";
        key.readiness = "not-in-isa-table";
      }
      auto& row = tally[key];
      ++row.roots;
      row.words.insert(word);
      row.modules.insert(module_name);
      if (row.first_diagnostic.empty()) {
        // The outer diagnostic only says the window was not one supported
        // block. The structural grammar message names the rule that actually
        // refused, which is what distinguishes "this row is inadmissible" from
        // "this row is admitted but appeared in a position the grammar forbids".
        row.first_diagnostic = module_name + ": root " +
                               hex32(catalog.entries[index].pc) + " word " +
                               hex32(plan.grammar_diagnostic.pc) + ": " +
                               plan.diagnostic + " [" +
                               plan.grammar_diagnostic.message + "]";
      }
    }
  }

  std::cout << "modules_loaded=" << modules_loaded
            << " modules_failed=" << modules_failed
            << " total_roots=" << total_roots
            << " planned_roots=" << planned_roots
            << " blocked_roots=" << blocked_roots
            << " unattributed_roots=" << unattributed_roots << "\n";

  // Every blocked root lands in exactly one row bucket, or is counted as
  // unattributed. A silent shortfall here would repeat the accounting gap the
  // threadman sweep already had to correct once.
  std::size_t bucketed = unattributed_roots;
  for (const auto& [key, row] : tally) bucketed += row.roots;
  std::cout << "accounted=" << (planned_roots + bucketed)
            << " of " << total_roots
            << (planned_roots + bucketed == total_roots ? " OK" : " MISMATCH")
            << "\n\n";

  std::vector<std::pair<RowKey, RowTally>> ordered(tally.begin(), tally.end());
  std::sort(ordered.begin(), ordered.end(),
            [](const auto& left, const auto& right) {
              if (left.second.roots != right.second.roots) {
                return left.second.roots > right.second.roots;
              }
              return left.first < right.first;
            });

  std::cout << "roots  readiness                 mnemonic     "
               "modules  words\n";
  for (const auto& [key, row] : ordered) {
    std::ostringstream words;
    std::size_t shown = 0U;
    for (const auto word : row.words) {
      if (shown++ != 0U) words << ",";
      if (shown > 4U) {
        words << "...(" << row.words.size() << " distinct)";
        break;
      }
      words << hex32(word);
    }
    std::cout << std::setw(5) << row.roots << "  " << std::setw(24)
              << std::left << key.readiness << std::right << "  "
              << std::setw(10) << std::left << key.mnemonic << std::right
              << "  " << std::setw(5) << row.modules.size() << "  "
              << words.str() << "\n";
    std::cout << "       first: " << row.first_diagnostic << "\n";
  }
  return 0;
}
