#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "address_map.hpp"
#include "crucible/cache.hpp"
#include "crucible/emitted.h"
#include "crucible/emitted_block_workloads.h"
#include "profile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <optional>

#define psp_emitted_load_u32 psp_emitted_canonical_load_u32

namespace {

namespace pc = psp::crucible;
namespace pm = psprecomp::machine;

[[noreturn]] void fail(const char* message) {
  std::cerr << "emitted AddressMap test failure: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

void require(bool condition, const char* message) {
  if (!condition) fail(message);
}

struct AddressClassifier {
  explicit AddressClassifier(const pm::AddressMap& value) : map(value) {}

  static psp_emitted_result classify(
      void* opaque, std::uint32_t address, std::uint32_t size,
      psp_emitted_privilege privilege, std::uint32_t* canonical_address) {
    if (opaque == nullptr || canonical_address == nullptr || size == 0U ||
        (privilege != PSP_EMITTED_PRIVILEGE_USER &&
         privilege != PSP_EMITTED_PRIVILEGE_KERNEL)) {
      return PSP_EMITTED_ERROR;
    }
    const auto* self = static_cast<const AddressClassifier*>(opaque);
    const auto mode = privilege == PSP_EMITTED_PRIVILEGE_KERNEL
                          ? pm::PrivilegeMode::Kernel
                          : pm::PrivilegeMode::User;
    const auto offset =
        self->map.cached_main_ram_span_offset(address, size, mode);
    if (!offset.has_value()) return PSP_EMITTED_DEOPT;
    *canonical_address = *offset;
    if (self->mutate_epoch && self->epoch_to_mutate != nullptr) {
      ++*self->epoch_to_mutate;
    }
    return PSP_EMITTED_FAST;
  }

  const pm::AddressMap& map;
  std::uint64_t* epoch_to_mutate{};
  bool mutate_epoch{};
};

bool same_stats(const pc::EmittedStats& left, const pc::EmittedStats& right) {
  return left.fast_hits == right.fast_hits &&
         left.guard_misses == right.guard_misses &&
         left.generation_rejects == right.generation_rejects &&
         left.slow_replays == right.slow_replays &&
         left.line_crossing_deopts == right.line_crossing_deopts &&
         left.generation_bumps == right.generation_bumps &&
         left.blocks == right.blocks &&
         left.block_entries == right.block_entries &&
         left.block_authorizations == right.block_authorizations &&
         left.block_fast_hits == right.block_fast_hits &&
         left.block_deopts == right.block_deopts &&
         left.block_revocations == right.block_revocations;
}

struct Rejection {
  std::uint32_t address;
  std::uint32_t size;
  psp_emitted_privilege privilege;
};

}  // namespace

int main() {
  const pm::AddressMap map(pm::MachineProfile::locked_01g_661(0x1000U));
  AddressClassifier classifier(map);
  auto model = pc::make_emitted_model();
  auto* context = model->emitted_context();
  context->address_classifier_opaque = &classifier;
  context->classify_address = &AddressClassifier::classify;

  auto data_site = model->make_emitted_site(pc::Cpu::Main,
                                            pc::CacheKind::Data);
  auto instruction_site = model->make_emitted_site(
      pc::Cpu::Main, pc::CacheKind::Instruction);
  auto me_site = model->make_emitted_site(pc::Cpu::MediaEngine,
                                          pc::CacheKind::Data);
  std::uint32_t value = UINT32_C(0xa5a5a5a5);
  require(psp_emitted_load_u32(context, &data_site, 0x100U, &value) ==
              PSP_EMITTED_REPLAYED,
          "data-site canonical fill");
  require(psp_emitted_load_u32(context, &instruction_site, 0x100U, &value) ==
              PSP_EMITTED_REPLAYED,
          "instruction-site canonical fill");
  require(psp_emitted_load_u32(context, &me_site, 0x100U, &value) ==
              PSP_EMITTED_REPLAYED,
          "ME-site canonical fill");

  psp_emitted_span ku0{};
  psp_emitted_span k0{};
  require(psp_emitted_classify_span(context, 0x08000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER, &ku0) ==
              PSP_EMITTED_FAST,
          "KU0 user classification");
  require(psp_emitted_classify_span(context, 0x88000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_KERNEL, &k0) ==
              PSP_EMITTED_FAST,
          "K0 kernel classification");
  require(ku0.canonical_address == 0x100U &&
              k0.canonical_address == ku0.canonical_address,
          "KU0/K0 canonical identity");

  for (const auto* accepted : {&ku0, &k0}) {
    psp_emitted_block block{};
    psp_emitted_lease lease{};
    require(psp_emitted_block_begin(context, 0U, accepted, &block) ==
                PSP_EMITTED_FAST &&
                psp_emitted_block_authorize(
                    &block, &data_site, accepted, PSP_EMITTED_ACCESS_DATA,
                    &lease) == PSP_EMITTED_FAST,
            "accepted alias authorization");
    value = UINT32_C(0x5a5a5a5a);
    require(psp_emitted_block_load_u32(&block, &lease,
                                       accepted->guest_address, &value) ==
                PSP_EMITTED_FAST &&
                value == 0U,
            "accepted alias load");
    psp_emitted_block_release(&block);
  }

  psp_emitted_span full_line{};
  require(psp_emitted_classify_span(context, 0x08000100U,
                                    data_site.line_size,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER, &full_line) ==
              PSP_EMITTED_FAST,
          "aligned complete-line classification");

  psp_emitted_block active_classification_block{};
  require(psp_emitted_block_begin(context, 0U, &ku0,
                                  &active_classification_block) ==
              PSP_EMITTED_FAST,
          "active-classification setup");
  psp_emitted_span active_output{};
  active_output.owner_cookie = UINT64_C(0x8877665544332211);
  const auto active_output_before = active_output;
  require(psp_emitted_classify_span(context, 0x08000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER,
                                    &active_output) == PSP_EMITTED_ERROR &&
              std::memcmp(&active_output, &active_output_before,
                          sizeof(active_output)) == 0,
          "classification ran inside an active block");
  psp_emitted_block_release(&active_classification_block);

  const auto alias_report = psp_emitted_run_lease_distinct_guest_loads(
      context, &data_site, 0x08000100U, 0xA8000100U);
  require(alias_report.accesses == 1U && alias_report.fast == 1U &&
              alias_report.block_entries == 1U &&
              alias_report.authorizations == 1U &&
              alias_report.deopts == 1U && alias_report.errors == 0U &&
              alias_report.terminal_result == PSP_EMITTED_DEOPT &&
              *context->active_block_token == 0U,
          "generated C continued a KU0 lease through a K1 expression");

  const auto site_cache_before = model->architectural_snapshot();
  const auto site_ram_before = model->physical_ram();
  value = UINT32_C(0x13579bdf);
  require(psp_emitted_site_store_u32(
              context, &instruction_site, &ku0, 0U,
              UINT32_C(0xdeadbeef)) == PSP_EMITTED_ERROR &&
              psp_emitted_site_load_u32(context, &me_site, &ku0, 0U,
                                        &value) == PSP_EMITTED_ERROR &&
              psp_emitted_site_fetch_u32(context, &data_site, &ku0, 0U,
                                         &value) == PSP_EMITTED_ERROR &&
              value == UINT32_C(0x13579bdf) &&
              site_cache_before == model->architectural_snapshot() &&
              site_ram_before == model->physical_ram(),
          "classified site core/cache rejection had effects");

  auto foreign_model = pc::make_emitted_model();
  auto foreign_site = foreign_model->make_emitted_site(
      pc::Cpu::Main, pc::CacheKind::Data);
  const auto foreign_epoch_before = *context->address_epoch;
  const auto foreign_stats_before = model->emitted_stats();
  const auto foreign_cache_before = model->architectural_snapshot();
  const auto foreign_ram_before = model->physical_ram();
  std::array<std::uint64_t, PSP_EMITTED_BARRIER_REASON_COUNT>
      foreign_reasons_before{};
  for (std::size_t index = 0; index < foreign_reasons_before.size(); ++index) {
    foreign_reasons_before[index] = context->barrier_reason_counts[index];
  }
  value = UINT32_C(0x2468ace0);
  require(psp_emitted_site_load_u32(context, &foreign_site, &ku0, 0U,
                                    &value) == PSP_EMITTED_ERROR &&
              psp_emitted_site_store_u32(
                  context, &foreign_site, &ku0, 0U,
                  UINT32_C(0xdeadbeef)) == PSP_EMITTED_ERROR &&
              value == UINT32_C(0x2468ace0) &&
              *context->address_epoch == foreign_epoch_before &&
              same_stats(foreign_stats_before, model->emitted_stats()) &&
              foreign_cache_before == model->architectural_snapshot() &&
              foreign_ram_before == model->physical_ram(),
          "foreign classified site changed runtime state");
  for (std::size_t index = 0; index < foreign_reasons_before.size(); ++index) {
    require(context->barrier_reason_counts[index] ==
                foreign_reasons_before[index],
            "foreign classified site attributed a barrier");
  }

  const auto stats_before = model->emitted_stats();
  const auto cache_before = model->architectural_snapshot();
  const auto ram_before = model->physical_ram();
  const auto token_before = *context->active_block_token;
  const auto next_token_before = *context->next_block_token;
  const auto core_before = *context->active_block_core;
  constexpr std::array<Rejection, 20> rejected{{
      {0x88000100U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x48000100U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0xA8000100U, 4U, PSP_EMITTED_PRIVILEGE_KERNEL},
      {0x00010000U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x04000000U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x04200000U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x04400000U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x04600000U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x1C000000U, 4U, PSP_EMITTED_PRIVILEGE_KERNEL},
      {0x1FC00000U, 4U, PSP_EMITTED_PRIVILEGE_KERNEL},
      {0x28000100U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x68000100U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0xC8000100U, 4U, PSP_EMITTED_PRIVILEGE_KERNEL},
      {0xE8000100U, 4U, PSP_EMITTED_PRIVILEGE_KERNEL},
      {0x0A000000U, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x09FFFFFFU, 2U, PSP_EMITTED_PRIVILEGE_USER},
      {0x0800013FU, 2U, PSP_EMITTED_PRIVILEGE_USER},
      {0x0800013EU, 4U, PSP_EMITTED_PRIVILEGE_USER},
      {0x08000101U, 64U, PSP_EMITTED_PRIVILEGE_USER},
      {0xFFFFFFFFU, 2U, PSP_EMITTED_PRIVILEGE_KERNEL},
  }};
  for (const auto& probe : rejected) {
    psp_emitted_span unchanged{};
    unchanged.owner_cookie = UINT64_C(0x1122334455667788);
    const auto original = unchanged;
    require(psp_emitted_classify_span(
                context, probe.address, probe.size, data_site.line_size,
                probe.privilege, &unchanged) == PSP_EMITTED_DEOPT,
            "well-formed unsupported span deopt");
    require(std::memcmp(&unchanged, &original, sizeof(unchanged)) == 0,
            "rejected classification changed proof output");
  }
  psp_emitted_span malformed{};
  require(psp_emitted_classify_span(context, 0x08000100U, 0U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER, &malformed) ==
              PSP_EMITTED_ERROR,
          "zero-size classifier error");
  require(psp_emitted_classify_span(context, 0x08000100U, 4U, 0U,
                                    PSP_EMITTED_PRIVILEGE_USER, &malformed) ==
              PSP_EMITTED_ERROR,
          "zero-line classifier error");
  require(psp_emitted_classify_span(context, 0x08000100U, 4U, 48U,
                                    PSP_EMITTED_PRIVILEGE_USER, &malformed) ==
              PSP_EMITTED_ERROR,
          "non-power-of-two line classifier error");
  require(psp_emitted_classify_span(
              context, 0x08000100U, 4U, data_site.line_size,
              static_cast<psp_emitted_privilege>(2), &malformed) ==
              PSP_EMITTED_ERROR,
          "invalid privilege classifier error");
  const auto original_limit = context->address_limit;
  context->address_limit = 0x100U;
  const auto limit_proof_before = malformed;
  require(psp_emitted_classify_span(context, 0x08000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER, &malformed) ==
              PSP_EMITTED_ERROR &&
              std::memcmp(&malformed, &limit_proof_before,
                          sizeof(malformed)) == 0,
          "AddressMap-valid backing overflow was not atomic ERROR");
  context->address_limit = original_limit;
  require(same_stats(stats_before, model->emitted_stats()) &&
              cache_before == model->architectural_snapshot() &&
              ram_before == model->physical_ram() &&
              token_before == *context->active_block_token &&
              next_token_before == *context->next_block_token &&
              core_before == *context->active_block_core,
          "classification rejection had runtime effects");

  psp_emitted_block wrong_core{};
  psp_emitted_lease rejected_lease{};
  require(psp_emitted_block_begin(context, 0U, &ku0, &wrong_core) ==
              PSP_EMITTED_FAST &&
              psp_emitted_block_authorize(
                  &wrong_core, &me_site, &ku0, PSP_EMITTED_ACCESS_DATA,
                  &rejected_lease) == PSP_EMITTED_ERROR,
          "Main block accepted ME site");
  require(psp_emitted_block_begin(context, 1U, &ku0, &wrong_core) ==
              PSP_EMITTED_FAST &&
              psp_emitted_block_authorize(
                  &wrong_core, &data_site, &ku0, PSP_EMITTED_ACCESS_DATA,
                  &rejected_lease) == PSP_EMITTED_ERROR,
          "ME block accepted Main site");

  psp_emitted_block wrong_cache{};
  require(psp_emitted_block_begin(context, 0U, &ku0, &wrong_cache) ==
              PSP_EMITTED_FAST &&
              psp_emitted_block_authorize(
                  &wrong_cache, &instruction_site, &ku0,
                  PSP_EMITTED_ACCESS_DATA, &rejected_lease) ==
                  PSP_EMITTED_ERROR,
          "data lease accepted instruction site");
  require(psp_emitted_block_begin(context, 0U, &ku0, &wrong_cache) ==
              PSP_EMITTED_FAST &&
              psp_emitted_block_authorize(
                  &wrong_cache, &data_site, &ku0,
                  PSP_EMITTED_ACCESS_INSTRUCTION_FETCH, &rejected_lease) ==
                  PSP_EMITTED_ERROR,
          "fetch lease accepted data site");

  psp_emitted_block alias_block{};
  psp_emitted_lease alias_lease{};
  require(psp_emitted_block_begin(context, 0U, &ku0, &alias_block) ==
              PSP_EMITTED_FAST &&
              psp_emitted_block_authorize(
                  &alias_block, &data_site, &ku0, PSP_EMITTED_ACCESS_DATA,
                  &alias_lease) == PSP_EMITTED_FAST,
          "alias-coalescing setup");
  value = UINT32_C(0xdecafbad);
  require(psp_emitted_block_load_u32(&alias_block, &alias_lease,
                                     0xA8000100U, &value) ==
              PSP_EMITTED_DEOPT &&
              value == UINT32_C(0xdecafbad),
          "accepted KU0 lease consumed a K1 alias");

  psp_emitted_span mutated = ku0;
  mutated.guest_address = 0xA8000100U;
  psp_emitted_block mutated_block{};
  require(psp_emitted_block_begin(context, 0U, &mutated, &mutated_block) ==
              PSP_EMITTED_ERROR &&
              *context->active_block_token == 0U,
          "mutated KU0 proof authorized a K1 alias");
  mutated = ku0;
  mutated.canonical_address = 0x180U;
  require(psp_emitted_block_begin(context, 0U, &mutated, &mutated_block) ==
              PSP_EMITTED_ERROR &&
              *context->active_block_token == 0U,
          "mutated canonical proof authorized");
  require(psp_emitted_block_begin(context, 0U, nullptr, &mutated_block) ==
              PSP_EMITTED_ERROR &&
              *context->active_block_token == 0U,
          "block begin accepted no classification proof");

  const auto epoch_before_exhaustion = *context->address_epoch;
  const auto token_before_exhaustion = *context->active_block_token;
  auto exhausted = ku0;
  *context->address_epoch = UINT64_MAX;
  exhausted.address_epoch = UINT64_MAX;
  require(psp_emitted_block_begin(context, 0U, &exhausted, &mutated_block) ==
              PSP_EMITTED_ERROR &&
              *context->active_block_token == token_before_exhaustion,
          "max-epoch fabricated proof began a block");
  *context->address_epoch = epoch_before_exhaustion;

  classifier.epoch_to_mutate = context->address_epoch;
  classifier.mutate_epoch = true;
  const auto epoch_before_reentrant = *context->address_epoch;
  require(psp_emitted_block_begin(context, 0U, &ku0, &mutated_block) ==
              PSP_EMITTED_ERROR &&
              *context->address_epoch == epoch_before_reentrant + 1U &&
              *context->active_block_token == 0U,
          "epoch mutation during revalidation began a block");
  classifier.mutate_epoch = false;

  psp_emitted_span stale{};
  require(psp_emitted_classify_span(context, 0x08000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER, &stale) ==
              PSP_EMITTED_FAST,
          "stale-proof classification setup");
  const auto classified_epoch = stale.address_epoch;
  require(psp_emitted_context_barrier(
              context, PSP_EMITTED_BARRIER_MAPPING_MUTATION) ==
              PSP_EMITTED_FAST &&
              *context->address_epoch == classified_epoch + 1U,
          "mapping barrier did not advance classification epoch");
  psp_emitted_block stale_block{};
  require(psp_emitted_block_begin(context, 0U, &stale, &stale_block) ==
              PSP_EMITTED_ERROR,
          "mapping barrier did not reject stale classification proof");

  psp_emitted_span exhaustion_span{};
  require(psp_emitted_classify_span(context, 0x08000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER,
                                    &exhaustion_span) == PSP_EMITTED_FAST,
          "epoch-exhaustion classification setup");
  *context->address_epoch = UINT64_MAX - 1U;
  exhaustion_span.address_epoch = UINT64_MAX - 1U;
  psp_emitted_block exhaustion_block{};
  psp_emitted_lease exhaustion_lease{};
  require(psp_emitted_block_begin(context, 0U, &exhaustion_span,
                                  &exhaustion_block) == PSP_EMITTED_FAST &&
              psp_emitted_block_authorize(
                  &exhaustion_block, &data_site, &exhaustion_span,
                  PSP_EMITTED_ACCESS_DATA, &exhaustion_lease) ==
                  PSP_EMITTED_FAST,
          "epoch-exhaustion active lease setup");
  const auto exhaustion_cache_before = model->architectural_snapshot();
  const auto exhaustion_ram_before = model->physical_ram();
  const auto exhaustion_reason_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_MAPPING_MUTATION];
  require(psp_emitted_context_barrier(
              context, PSP_EMITTED_BARRIER_MAPPING_MUTATION) ==
              PSP_EMITTED_ERROR &&
              *context->address_epoch == UINT64_MAX &&
              *context->active_block_token == 0U &&
              *context->active_block_core == UINT8_MAX &&
              context->barrier_reason_counts
                      [PSP_EMITTED_BARRIER_MAPPING_MUTATION] ==
                  exhaustion_reason_before &&
              exhaustion_cache_before == model->architectural_snapshot() &&
              exhaustion_ram_before == model->physical_ram(),
          "max-epoch transition failed to revoke before effects");
  value = UINT32_C(0x12345678);
  require(psp_emitted_block_load_u32(&exhaustion_block, &exhaustion_lease,
                                     0x08000100U, &value) ==
              PSP_EMITTED_DEOPT &&
              value == UINT32_C(0x12345678),
          "max-epoch barrier left its lease usable");
  psp_emitted_span post_exhaustion{};
  require(psp_emitted_classify_span(context, 0x08000100U, 4U,
                                    data_site.line_size,
                                    PSP_EMITTED_PRIVILEGE_USER,
                                    &post_exhaustion) == PSP_EMITTED_ERROR,
          "classification continued after epoch exhaustion");

  std::cout << "PASS emitted ABI v4 AddressMap region/core/cache gate\n";
  return EXIT_SUCCESS;
}
