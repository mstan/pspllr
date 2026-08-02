// Root-plan the *recursive closure* of every catalog entry in every Flash0
// module, not just its first block.
//
// `root_plan_census` (this directory) answers a narrower question: does a
// root's own first block plan at all? That is the D6-level-1/first-block
// question. The M0 authoritative-CFG clause (PLAN.md, decoder gate level 2)
// is stricter: every instruction *reachable* from an authoritative root must
// decode holelessly, which means walking the discovery graph to a fixed
// point, not stopping after one block. This tool answers that question by
// driving each root through `plan_rooted_main_block` ->
// `plan_rooted_discovery_graph` -> `run_rooted_discovery_worklist` and
// bucketing the terminal `RootedWorklistRunStatus` of the whole closure walk.
//
// The worklist run uses one call to `run_rooted_discovery_worklist` per root
// with a caller-owned action budget, not a hand-rolled one-action-at-a-time
// loop: the driver already replays the supplied graph exactly once at entry
// and then mutates a live `GraphReplayState` in place per action (PLAN.md
// measured this ~170x faster than the earlier full-replay-per-action
// shape -- 16.3s for 2,109 actions versus ~2,800s). Calling it once per root
// with the whole budget *is* the efficient path; splitting it into many
// small calls would only reintroduce replay overhead at each split point.
//
// Every root lands in exactly one bucket:
//   - unplanned:        plan_rooted_main_block itself fails (the root's own
//                        first block does not plan; this is what
//                        root_plan_census measures in isolation).
//   - invalid_graph:     the root planned but plan_rooted_discovery_graph, or
//                        the subsequent worklist run, rejects the graph as
//                        InvalidRequest/InvalidGraph. For a freshly minted
//                        root this should not happen; it is tracked rather
//                        than silently folded so a regression here is visible
//                        instead of quietly changing the "unplanned" count.
//   - complete:          run_rooted_discovery_worklist reached
//                        RootedWorklistRunStatus::Complete inside budget.
//   - budget_exhausted:  the closure is still discovering more graph when the
//                        action budget runs out.
//   - requires_policy:   the closure hit an unsupported grammar/ownership
//                        shape. These are further bucketed by the first
//                        blocking ISA row, the same attribution
//                        root_plan_census uses for first-block rejections:
//                        the diagnostic text produced by every rejecting
//                        transaction inside the worklist driver follows the
//                        fixed shape "<message> at 0x<pc> word 0x<word>"
//                        (rooted_block_planner.cpp), so the blocking word is
//                        extracted structurally and decoded, rather than
//                        matching one hardcoded message substring. This is
//                        more general than the CFC0-index-13-only check in
//                        prx_entry_catalog_test.cpp's threadman sweep: that
//                        test intentionally narrows to one exact bit pattern
//                        as a regression tripwire, but a corpus-wide
//                        prioritisation tool needs every row a real firmware
//                        module can hit, not just the one already known from
//                        threadman.
//
// Node and action totals are also accumulated per module and corpus-wide so
// the wall-clock cost of a full 288-module sweep can be extrapolated from a
// small pilot before it is scheduled.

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
#include <optional>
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
constexpr std::size_t kDefaultActionBudget = 4000U;

// The stem becomes a generated C symbol, so every character outside the
// identifier alphabet has to be folded, exactly as in root_plan_census.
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

// Every rejecting transaction inside run_rooted_discovery_worklist appends
// its offending evidence in the fixed shape
// "<message> at 0x<8-hex-pc> word 0x<8-hex-word>" (see
// rooted_block_planner.cpp, e.g. apply_append_rooted_discovery_child_block).
// This walks the diagnostic looking for that literal " word 0x" anchor and
// reads the following 8 hex digits, independent of which message preceded
// it. Diagnostics that never reach an instruction-level rejection (grammar
// or ownership refusals with no single implicated word) have no such anchor
// and this returns nullopt; those roots are still counted, just not
// attributed to an ISA row.
std::optional<std::uint32_t> extract_gate_word(const std::string& diagnostic) {
  constexpr const char* kAnchor = " word 0x";
  const auto at = diagnostic.find(kAnchor);
  if (at == std::string::npos) return std::nullopt;
  const auto digit_start = at + std::string(kAnchor).size();
  if (digit_start + 8U > diagnostic.size()) return std::nullopt;
  const auto digits = diagnostic.substr(digit_start, 8U);
  std::uint32_t value = 0U;
  for (const char digit : digits) {
    const auto lowered = static_cast<char>(
        std::tolower(static_cast<unsigned char>(digit)));
    std::uint32_t nibble = 0U;
    if (lowered >= '0' && lowered <= '9') {
      nibble = static_cast<std::uint32_t>(lowered - '0');
    } else if (lowered >= 'a' && lowered <= 'f') {
      nibble = static_cast<std::uint32_t>(lowered - 'a') + 10U;
    } else {
      return std::nullopt;
    }
    value = (value << 4U) | nibble;
  }
  return value;
}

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
  std::string first_diagnostic;
};

RowKey classify_word(const std::optional<std::uint32_t>& word) {
  if (!word.has_value()) return RowKey{"<unattributed>", "no-word-in-diagnostic"};
  const auto decoded = pa::decode_main(*word);
  if (decoded.status == pa::DecodeStatus::kDecoded &&
      decoded.instruction != nullptr) {
    return RowKey{std::string(decoded.instruction->mnemonic),
                  readiness_name(decoded.instruction->readiness)};
  }
  return RowKey{"<undecoded>", "not-in-isa-table"};
}

void record_row(std::map<RowKey, RowTally>& tally, const RowKey& key,
                const std::optional<std::uint32_t>& word,
                const std::string& module_name,
                const std::string& diagnostic) {
  auto& row = tally[key];
  ++row.roots;
  if (word.has_value()) row.words.insert(*word);
  row.modules.insert(module_name);
  if (row.first_diagnostic.empty()) row.first_diagnostic = diagnostic;
}

struct ModuleTotals final {
  std::string module_name;
  std::size_t total_roots = 0U;
  std::size_t complete = 0U;
  std::size_t budget_exhausted = 0U;
  std::size_t requires_policy = 0U;
  std::size_t unplanned = 0U;
  std::size_t invalid_graph = 0U;
  std::size_t total_nodes = 0U;
  std::size_t total_actions = 0U;

  [[nodiscard]] std::size_t accounted() const {
    return complete + budget_exhausted + requires_policy + unplanned +
           invalid_graph;
  }
};

void print_module_line(const ModuleTotals& totals) {
  std::cout << totals.module_name << ": total_roots=" << totals.total_roots
            << " complete=" << totals.complete
            << " budget_exhausted=" << totals.budget_exhausted
            << " requires_policy=" << totals.requires_policy
            << " unplanned=" << totals.unplanned
            << " invalid_graph=" << totals.invalid_graph
            << " accounted=" << totals.accounted() << " of "
            << totals.total_roots
            << (totals.accounted() == totals.total_roots ? " OK" : " MISMATCH")
            << " nodes=" << totals.total_nodes
            << " actions=" << totals.total_actions << "\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::size_t action_budget = kDefaultActionBudget;
  std::string path_argument;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    constexpr const char* kBudgetPrefix = "--budget=";
    if (argument.rfind(kBudgetPrefix, 0U) == 0U) {
      const auto value = argument.substr(std::string(kBudgetPrefix).size());
      char* end = nullptr;
      const auto parsed = std::strtoull(value.c_str(), &end, 10);
      if (end == value.c_str() || *end != '\0' || parsed == 0U) {
        std::cerr << "invalid --budget value: " << value << "\n";
        return 2;
      }
      action_budget = static_cast<std::size_t>(parsed);
    } else if (path_argument.empty()) {
      path_argument = argument;
    } else {
      std::cerr << "unexpected extra argument: " << argument << "\n";
      return 2;
    }
  }
  if (path_argument.empty()) {
    std::cerr << "usage: psprecomp-closure-census [--budget=N] "
                 "<flash0-directory-or-single-prx>\n";
    return 2;
  }

  const std::filesystem::path root(path_argument);
  std::vector<std::filesystem::path> modules;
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
  ModuleTotals corpus_totals;
  corpus_totals.module_name = "TOTAL";
  std::map<RowKey, RowTally> requires_policy_tally;
  std::map<RowKey, RowTally> unplanned_tally;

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

    ModuleTotals totals;
    totals.module_name = module_name;

    for (std::size_t index = 0U; index < catalog.entries.size(); ++index) {
      ++totals.total_roots;
      // The worklist driver's own symbol-prefix validation rejects anything
      // outside the identifier alphabet (a bare module filename carries a
      // dot), so the prefix is folded exactly like identity()/symbol_stem
      // folds the block stem below -- otherwise every root would silently
      // land in invalid_graph instead of being measured.
      const auto symbol_prefix =
          symbol_stem("cc_" + module_name + "_" + std::to_string(index));
      auto root_stem = identity(symbol_prefix + "_root");
      const auto root = pd::plan_rooted_main_block(
          loaded, catalog, catalog.entries[index].pc, root_stem);
      if (!root.succeeded()) {
        ++totals.unplanned;
        // Mirrors root_plan_census's own attribution exactly: an empty
        // grammar message means no instruction is implicated at all, and a
        // literal zero word at the root's own pc means the prefix planner
        // exhausted its window before finding a terminal (which would
        // otherwise decode as SLL $0,$0,0 and misreport a window-length
        // problem as an instruction problem).
        const bool window_exhausted =
            root.grammar_diagnostic.raw_word == 0U &&
            root.grammar_diagnostic.pc == catalog.entries[index].pc;
        std::optional<std::uint32_t> word;
        RowKey key{"<unattributed>", "no-diagnostic"};
        if (window_exhausted) {
          key = RowKey{"<window-exhausted>", "no-row-implicated"};
        } else if (!root.grammar_diagnostic.message.empty()) {
          word = root.grammar_diagnostic.raw_word;
          key = classify_word(word);
        }
        record_row(unplanned_tally, key, word, module_name,
                   module_name + ": root " +
                       hex32(catalog.entries[index].pc) + ": " +
                       root.diagnostic + " [" +
                       root.grammar_diagnostic.message + "]");
        continue;
      }

      const auto graph = pd::plan_rooted_discovery_graph(loaded, catalog, root);
      if (!graph.succeeded()) {
        ++totals.invalid_graph;
        continue;
      }

      const auto run = pd::run_rooted_discovery_worklist(
          loaded, catalog, graph, symbol_prefix, action_budget);
      totals.total_nodes += run.graph.nodes.size();
      totals.total_actions += run.actions.size();

      switch (run.status) {
        case pd::RootedWorklistRunStatus::Complete:
          ++totals.complete;
          break;
        case pd::RootedWorklistRunStatus::BudgetExhausted:
          ++totals.budget_exhausted;
          break;
        case pd::RootedWorklistRunStatus::RequiresPolicy: {
          ++totals.requires_policy;
          const auto word = extract_gate_word(run.diagnostic);
          const auto key = classify_word(word);
          record_row(requires_policy_tally, key, word, module_name,
                     module_name + ": root " +
                         hex32(catalog.entries[index].pc) + ": " +
                         run.diagnostic);
          break;
        }
        case pd::RootedWorklistRunStatus::InvalidRequest:
        case pd::RootedWorklistRunStatus::InvalidGraph:
          ++totals.invalid_graph;
          break;
      }
    }

    print_module_line(totals);

    corpus_totals.total_roots += totals.total_roots;
    corpus_totals.complete += totals.complete;
    corpus_totals.budget_exhausted += totals.budget_exhausted;
    corpus_totals.requires_policy += totals.requires_policy;
    corpus_totals.unplanned += totals.unplanned;
    corpus_totals.invalid_graph += totals.invalid_graph;
    corpus_totals.total_nodes += totals.total_nodes;
    corpus_totals.total_actions += totals.total_actions;
  }

  std::cout << "modules_loaded=" << modules_loaded
            << " modules_failed=" << modules_failed
            << " action_budget=" << action_budget << "\n";
  print_module_line(corpus_totals);

  std::cout << "\nrequires_policy roots  readiness                 mnemonic     "
               "modules  words\n";
  std::vector<std::pair<RowKey, RowTally>> ordered_policy(
      requires_policy_tally.begin(), requires_policy_tally.end());
  std::sort(ordered_policy.begin(), ordered_policy.end(),
            [](const auto& left, const auto& right) {
              if (left.second.roots != right.second.roots) {
                return left.second.roots > right.second.roots;
              }
              return left.first < right.first;
            });
  for (const auto& [key, row] : ordered_policy) {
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

  std::cout << "\nunplanned (first-block) roots  readiness                 "
               "mnemonic     modules  words\n";
  std::vector<std::pair<RowKey, RowTally>> ordered_unplanned(
      unplanned_tally.begin(), unplanned_tally.end());
  std::sort(ordered_unplanned.begin(), ordered_unplanned.end(),
            [](const auto& left, const auto& right) {
              if (left.second.roots != right.second.roots) {
                return left.second.roots > right.second.roots;
              }
              return left.first < right.first;
            });
  for (const auto& [key, row] : ordered_unplanned) {
    std::cout << std::setw(5) << row.roots << "  " << std::setw(24)
              << std::left << key.readiness << std::right << "  "
              << std::setw(10) << std::left << key.mnemonic << std::right
              << "  " << std::setw(5) << row.modules.size() << "\n";
    std::cout << "       first: " << row.first_diagnostic << "\n";
  }

  return 0;
}
