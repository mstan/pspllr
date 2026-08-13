#include "display_surface.hpp"
#include "dynamic_prx_admission.hpp"
#include "framebuffer_execution.hpp"
#include "lifecycle_execution.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace pcore = psprecomp::cpu;
namespace pdisplay = psprecomp::display;
namespace pload = psprecomp::loadcore;
namespace pmem = psprecomp::memory;
namespace pmachine = psprecomp::machine;
namespace pruntime = psprecomp::runtime;

namespace {

template <typename Candidate, typename = void>
struct exposes_lifecycle_transition : std::false_type {};

template <typename Candidate>
struct exposes_lifecycle_transition<
    Candidate,
    std::void_t<decltype(&Candidate::authorize_post_seal_module_execution)>>
    : std::true_type {};

static_assert(!exposes_lifecycle_transition<pmem::MachineMemory>::value,
              "post-seal lifecycle transition must not be externally callable");

[[noreturn]] void fail(const std::string& message) {
  std::cerr << message << '\n';
  std::exit(1);
}

void check(const bool condition, const std::string& message) {
  if (!condition) fail(message);
}

std::uint64_t fnv1a64(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t hash = UINT64_C(14695981039346656037);
  for (const auto byte : bytes) {
    hash ^= static_cast<std::uint64_t>(byte);
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

struct Fixture final {
  Fixture()
      : memory(std::make_shared<pmem::MachineMemory>(
            pmachine::MachineProfile::locked_01g_661(0U))),
        adapter(pload::MemoryAdapter::create(memory)) {
    adapter->seal();
  }

  std::shared_ptr<pmem::MachineMemory> memory;
  std::shared_ptr<pload::MemoryAdapter> adapter;
  pcore::CooperativeScheduler scheduler;
  pcore::CpuState main{pcore::CoreId::Main};
  pcore::CpuState media_engine{pcore::CoreId::MediaEngine};
  pcore::Interpreter interpreter;
};

pcore::SchedulerQuiescenceReceipt receipt(Fixture& fixture) {
  auto value = fixture.scheduler.certify_quiescent(
      *fixture.memory, fixture.memory->admission_epoch(), fixture.main,
      fixture.media_engine, fixture.interpreter);
  check(value.has_value(), "fresh scheduler did not certify quiescence");
  return std::move(*value);
}

void check_unchanged(const pmem::CosimMemoryCheckpoint& before,
                     const Fixture& fixture, const std::size_t instances,
                     const std::string& label) {
  check(before == fixture.memory->cosim_checkpoint(),
        label + " changed bytes or cache state");
  check(instances == fixture.memory->post_seal_modules().size(),
        label + " changed the module-instance table");
}

void seed_cached_word(Fixture& fixture, const std::uint32_t address) {
  pcore::MemoryFault fault;
  check(fixture.memory->cpu_write(fixture.main, address, 0x11223344U, 4U,
                                  fault),
        "test could not seed a cached Main-RAM word");
}

void test_lifecycle_admission_and_one_shot_receipt() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto result = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(result.admitted() && result.memory_result.instance.instance_id == 1U &&
            result.memory_result.instance.memory_epoch == 1U &&
            result.memory_result.instance.module_id ==
                "psprecomp/m4a/lifecycle.prx" &&
            result.memory_result.instance.machine_profile_digest ==
                pload::registered_lifecycle_prx_manifest().machine_profile_digest &&
            fixture.memory->post_seal_modules().size() == 1U,
        "fixed no-import lifecycle PRX was not admitted with fresh identity: status=" +
            std::to_string(static_cast<unsigned>(result.status)) +
            " memory=" +
            std::to_string(static_cast<unsigned>(result.memory_result.status)) +
            " detail=" + result.detail + "/" + result.memory_result.detail);
  const auto before = fixture.memory->cosim_checkpoint();
  const auto instances = fixture.memory->post_seal_modules().size();
  const auto reused = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(reused.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            reused.memory_result.status == pmem::PostSealModuleStatus::ReceiptRejected,
        "reused receipt did not fail closed");
  check_unchanged(before, fixture, instances, "reused receipt");
  auto overlap_token = receipt(fixture);
  const auto overlap = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      overlap_token, PSP_LIFECYCLE_PRX);
  check(overlap.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            overlap.memory_result.status == pmem::PostSealModuleStatus::OverlapRejected,
        "overlapping fixed lifecycle PRX was admitted");
  check_unchanged(before, fixture, instances, "overlap rejection");
}

void test_framebuffer_manifest_identity_probe() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto result = pload::admit_framebuffer_blit_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_FRAMEBUFFER_BLIT_PRX);
  check(result.admitted(), "framebuffer identity probe failed: " + result.detail);

  auto manifest = pload::registered_framebuffer_blit_prx_manifest();
  manifest.relocated_image_digest = "not-the-loader-identity";
  check(!pload::validate_framebuffer_blit_prx_manifest(manifest),
        "framebuffer relocated manifest drift passed the fixed registration boundary");

  std::ifstream input(PSP_FRAMEBUFFER_BLIT_PRX, std::ios::binary);
  std::vector<std::uint8_t> bad((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
  check(bad.size() == 1614U, "verified framebuffer fixture size drifted before mutation");
  bad.front() ^= 0x01U;
  const auto temporary = std::filesystem::temp_directory_path() /
                         "psprecomp-framebuffer-admission-test";
  std::filesystem::create_directories(temporary);
  const auto bad_path = temporary / "wrong-raw-sha.prx";
  {
    std::ofstream output(bad_path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bad.data()),
                 static_cast<std::streamsize>(bad.size()));
    check(static_cast<bool>(output), "test could not write mutated framebuffer fixture");
  }
  Fixture rejected_fixture;
  const auto before = rejected_fixture.memory->cosim_checkpoint();
  auto rejected_token = receipt(rejected_fixture);
  const auto rejected = pload::admit_framebuffer_blit_prx(
      *rejected_fixture.memory, rejected_fixture.scheduler, rejected_fixture.main,
      rejected_fixture.media_engine, rejected_token, bad_path.string());
  check(rejected.status == pload::DynamicPrxAdmissionStatus::ArtifactRejected,
        "wrong framebuffer raw SHA was accepted");
  check_unchanged(before, rejected_fixture, 0U, "wrong framebuffer raw SHA");
  std::filesystem::remove_all(temporary);
}

void test_framebuffer_writer_reaches_post_store_boundary() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_framebuffer_blit_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_FRAMEBUFFER_BLIT_PRX);
  check(admitted.admitted(), "framebuffer execution setup was not admitted: " +
                                admitted.detail);
  pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                             fixture.interpreter);
  const auto report = session.start(admitted.memory_result.instance.instance_id,
                                    admitted.memory_result.instance.memory_epoch);
  pcore::CpuState expected(pcore::CoreId::Main, 0x08804008U,
                           pcore::EntryContext::PspProcess);
  expected.write_gpr(3U, 272U);
  expected.write_gpr(4U, 480U);
  expected.write_gpr(5U, 0x04087f80U);
  expected.write_gpr(6U, 0x00000f00U);
  expected.write_gpr(7U, 0x000000d0U);
  expected.write_gpr(8U, 0x04000000U);
  expected.write_gpr(9U, 0x00ff0000U);
  expected.write_gpr(10U, 0xff000000U);
  expected.write_gpr(11U, 480U);
  expected.write_gpr(12U, 272U);
  expected.write_gpr(29U, 0x09ffeff8U);
  expected.write_gpr(31U, 0x0880407cU);
  expected.pc = 0x08804000U;
  expected.next_pc = 0x08804004U;
  expected.retired_cycles = 1438074U;
  expected.provenance = {"psprecomp/m4a/framebuffer_blit.prx", ".text",
                         "admitted framebuffer writer",
                         admitted.memory_result.instance.relocated_image_digest,
                         "MachineMemory",
                         admitted.memory_result.instance.memory_epoch};
  const auto checkpoint = fixture.memory->cosim_checkpoint();
  check(report.status == pload::FramebufferExecutionStatus::BoundaryReached &&
            report.retired_instructions == 1438074U &&
            pcore::same_cpu_state(report.main, expected) &&
            report.checkpoint_digest ==
                "5ac87163815f53ee6cec9321190e74a2b70b57912fc78420c0a4ecbb08607ef2" &&
            report.detail ==
                " pc+0=1 pc+8=1 pc+12=1 pc+16=1 pc+20=1 pc+24=1 pc+28=1"
                " pc+32=1 pc+36=1 pc+40=1 pc+44=272 pc+48=272 pc+52=272"
                " pc+56=272 pc+60=130560 pc+64=130560 pc+68=130560"
                " pc+72=130560 pc+76=130560 pc+80=130560 pc+84=130560"
                " pc+88=130560 pc+92=130560 pc+96=130560 pc+100=130560"
                " pc+104=272 pc+108=272 pc+112=271 pc+116=1 pc+120=1" &&
            checkpoint.aggregate_digest.lower_hex() == report.checkpoint_digest &&
            checkpoint.physical_ram_digest.lower_hex() ==
                "7d0e3c2160f369298cd6a4701bd97061ed3e5974197f1d91b049b340926a230f" &&
            checkpoint.physical_vram_digest.lower_hex() ==
                "fb267483aa09f425104a75617a81211ab48408e73929c94f66226b260ece7fb7" &&
            checkpoint.main_data_cache_digest.lower_hex() ==
                "ccbd9eaeca134345ee4866cf924a7d8ad74f39e3771b1cc2be98f30d246ee4e6" &&
            checkpoint.main_instruction_cache_digest.lower_hex() ==
                "c816474ba71303ef5c9273e652645f4c3af4f240a71681f293ab44abc8dbe60d" &&
            checkpoint.control_state_digest.lower_hex() ==
                "f0fe93f9c9701128e3e1bca4e96b658d7cfc4b8b8de589fc5f12ef2877b309ea" &&
            !checkpoint.media_engine_present,
        "framebuffer writer terminal CPU/cache witness drifted");

  // The pre-drain checkpoint above is the authoritative terminal witness.
  // These visibility reads deliberately follow it: CPU data-cache visibility
  // still includes the final dirty row, while physical VRAM does not until
  // the explicit test-owned writeback/drain below.  An early evicted row is
  // already physically visible; padding was never written.
  pcore::MemoryFault visibility_fault;
  std::uint32_t cached_final{};
  std::uint32_t physical_final{};
  std::uint32_t early_physical{};
  std::uint32_t pre_drain_padding{};
  check(fixture.memory->cpu_read(report.main, pmem::CpuReadKind::Data,
                                 0x04000000U + 556924U, 4U, cached_final,
                                 visibility_fault) &&
            fixture.memory->device_read(pmem::kVramPhysicalBase + 556924U, 4U,
                                        physical_final, visibility_fault) &&
            fixture.memory->device_read(pmem::kVramPhysicalBase, 4U,
                                        early_physical, visibility_fault) &&
            fixture.memory->device_read(pmem::kVramPhysicalBase + 1920U, 4U,
                                        pre_drain_padding, visibility_fault) &&
            cached_final == 0xffdf0fd0U && physical_final == 0U &&
            early_physical == 0xff000000U && pre_drain_padding == 0U,
        "pre-drain cache and physical VRAM visibility roles drifted");
  static_cast<void>(fixture.memory->drain_and_snapshot());
  const auto drained = fixture.memory->cosim_checkpoint();
  pcore::MemoryFault drain_fault;
  std::uint32_t final_pixel{};
  std::uint32_t first_padding{};
  check(fixture.memory->device_read(pmem::kVramPhysicalBase + 556924U, 4U,
                                    final_pixel, drain_fault) &&
            fixture.memory->device_read(pmem::kVramPhysicalBase + 1920U, 4U,
                                        first_padding, drain_fault),
        "test could not read drained framebuffer pixels");
  check(drained.physical_vram_digest.lower_hex() ==
                "5f7ea62a183563dcaa4d3d92bf764ad727dca1e9f4dcd17484e83a5a4df90bde" &&
            final_pixel == 0xffdf0fd0U && first_padding == 0U,
        "explicit test-only framebuffer writeback/drain witness drifted");
  pruntime::RuntimeDisplaySurface display;
  pdisplay::GuestFramebufferConfiguration display_request;
  display_request.framebuffer_address = pmem::kVramPhysicalBase | 0x40000000U;
  display_request.stride_pixels = 512U;
  const auto display_latch =
      display.set_guest_framebuffer(*fixture.memory, display_request,
                                    pdisplay::DisplaySetBufferSync::Immediate) ==
          pdisplay::DisplayControllerStatus::Ok;
  const auto scanout = display.scanout_latched_ppm(*fixture.memory);
  const auto rgb_scanout = display.scanout_latched_rgb(*fixture.memory);
  constexpr std::size_t kPpmHeaderBytes = 15U;
  constexpr std::size_t kVisiblePixels = 480U * 272U;
  const auto last_pixel = kPpmHeaderBytes + (kVisiblePixels - 1U) * 3U;
  check(display_latch && scanout.status == pdisplay::DisplayControllerStatus::Ok &&
            rgb_scanout.status == pdisplay::DisplayControllerStatus::Ok &&
            rgb_scanout.frame.width == 480U &&
            rgb_scanout.frame.height == 272U &&
            rgb_scanout.frame.bytes.size() == kVisiblePixels * 3U &&
            std::equal(rgb_scanout.frame.bytes.begin(),
                       rgb_scanout.frame.bytes.end(),
                       scanout.ppm.begin() +
                           static_cast<std::ptrdiff_t>(kPpmHeaderBytes)) &&
            scanout.ppm.size() == kPpmHeaderBytes + kVisiblePixels * 3U &&
            fnv1a64(scanout.ppm) == UINT64_C(0x69d734b58e2e70ee) &&
            scanout.ppm[kPpmHeaderBytes] == 0U &&
            scanout.ppm[kPpmHeaderBytes + 1U] == 0U &&
            scanout.ppm[kPpmHeaderBytes + 2U] == 0U &&
            scanout.ppm[last_pixel] == 0xd0U &&
            scanout.ppm[last_pixel + 1U] == 0x0fU &&
            scanout.ppm[last_pixel + 2U] == 0xdfU,
        "latched framebuffer PRX scanout drifted from the visible PPM oracle");
  check(report.status == pload::FramebufferExecutionStatus::BoundaryReached &&
            report.retired_instructions == 1438074U && report.main.pc == 0x08804000U &&
            report.main.read_gpr(31U) == 0x0880407cU,
        "framebuffer writer did not reach the named post-store boundary: " + report.detail +
            " status=" + std::to_string(static_cast<unsigned>(report.status)) +
            " retired=" + std::to_string(report.retired_instructions) +
            " pc=" + std::to_string(report.main.pc));
}

void test_framebuffer_execution_rejections_are_fail_closed() {
  {
    Fixture fixture;
    pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                               fixture.interpreter);
    const auto before = fixture.memory->cosim_checkpoint();
    check(session.start(1U, 1U).status == pload::FramebufferExecutionStatus::AuthorizationRejected,
          "unadmitted framebuffer instance entered execution");
    check_unchanged(before, fixture, 0U, "unadmitted framebuffer execution");
  }
  {
    Fixture fixture;
    auto token = receipt(fixture);
    const auto admitted = pload::admit_framebuffer_blit_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_FRAMEBUFFER_BLIT_PRX);
    check(admitted.admitted(), "framebuffer rejection setup was not admitted");
    const auto instance = admitted.memory_result.instance;
    const auto before = fixture.memory->cosim_checkpoint();
    const auto instances = fixture.memory->post_seal_modules().size();
    pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                               fixture.interpreter);
    check(session.start(instance.instance_id + 1U, instance.memory_epoch).status ==
                  pload::FramebufferExecutionStatus::AuthorizationRejected &&
              session.start(instance.instance_id, instance.memory_epoch + 1U).status ==
                  pload::FramebufferExecutionStatus::AuthorizationRejected,
          "wrong framebuffer instance identity entered execution");
    check_unchanged(before, fixture, instances, "wrong framebuffer execution identity");
    fixture.scheduler.schedule(1U, pcore::CoreId::Main, 1U);
    check(session.start(instance.instance_id, instance.memory_epoch).status ==
                  pload::FramebufferExecutionStatus::SchedulerRejected,
          "scheduled event crossed framebuffer entry");
    check_unchanged(before, fixture, instances, "framebuffer scheduled-event rejection");
  }
  {
    Fixture fixture;
    auto token = receipt(fixture);
    const auto admitted = pload::admit_framebuffer_blit_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_FRAMEBUFFER_BLIT_PRX);
    check(admitted.admitted(), "framebuffer IRQ setup was not admitted");
    const auto before = fixture.memory->cosim_checkpoint();
    pload::set_framebuffer_execution_test_probe(
        pload::FramebufferExecutionTestProbe::EligibleInterrupt);
    pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                               fixture.interpreter);
    check(session.start(admitted.memory_result.instance.instance_id,
                        admitted.memory_result.instance.memory_epoch)
                  .status == pload::FramebufferExecutionStatus::SchedulerRejected,
          "eligible IRQ crossed framebuffer entry");
    const auto modules = fixture.memory->post_seal_modules();
    check(before == fixture.memory->cosim_checkpoint() && modules.size() == 1U &&
              modules.front().execution_state == pmem::PostSealModuleExecutionState::Admitted,
          "eligible IRQ changed framebuffer memory or lifecycle state");
  }
  {
    Fixture fixture;
    auto token = receipt(fixture);
    const auto admitted = pload::admit_framebuffer_blit_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_FRAMEBUFFER_BLIT_PRX);
    check(admitted.admitted(), "framebuffer budget setup was not admitted");
    pload::set_framebuffer_execution_test_probe(
        pload::FramebufferExecutionTestProbe::BudgetMinusOne);
    pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                               fixture.interpreter);
    const auto report = session.start(admitted.memory_result.instance.instance_id,
                                      admitted.memory_result.instance.memory_epoch);
    const auto modules = fixture.memory->post_seal_modules();
    check(report.status == pload::FramebufferExecutionStatus::BudgetRejected &&
              report.retired_instructions == 1438073U && modules.size() == 1U &&
              modules.front().execution_state == pmem::PostSealModuleExecutionState::Faulted,
          "N-1 framebuffer budget did not terminate as explicit Faulted state");
  }
  {
    Fixture fixture;
    auto token = receipt(fixture);
    const auto admitted = pload::admit_framebuffer_blit_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_FRAMEBUFFER_BLIT_PRX);
    check(admitted.admitted(), "framebuffer N+1 setup was not admitted");
    pload::set_framebuffer_execution_test_probe(
        pload::FramebufferExecutionTestProbe::BudgetPlusOne);
    pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                               fixture.interpreter);
    const auto report = session.start(admitted.memory_result.instance.instance_id,
                                      admitted.memory_result.instance.memory_epoch);
    check(report.status == pload::FramebufferExecutionStatus::BoundaryReached &&
              report.retired_instructions == 1438074U && report.main.pc == 0x08804000U,
          "N+1 framebuffer scheduler budget did not still stop before boundary");
  }
}

void test_framebuffer_execution_rejects_stale_frontier_and_duplicate() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_framebuffer_blit_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_FRAMEBUFFER_BLIT_PRX);
  check(admitted.admitted(), "framebuffer frontier setup was not admitted");
  const auto instance = admitted.memory_result.instance;
  check(!instance.segments.empty(), "framebuffer admission recorded no code segment");
  const auto boundary_segment = std::find_if(
      instance.segments.begin(), instance.segments.end(), [](const auto& segment) {
        return 0x08804000U >= segment.virtual_address &&
               0x08804004U <= static_cast<std::uint64_t>(segment.virtual_address) +
                                  segment.size;
      });
  check(boundary_segment != instance.segments.end(),
        "framebuffer boundary was not recorded in an admitted segment");
  pcore::MemoryFault fault;
  check(fixture.memory->device_write(
            boundary_segment->physical_address + (0x08804000U - boundary_segment->virtual_address),
            0xffffffffU, 4U, fault),
        "test could not mutate admitted framebuffer boundary code");
  const auto after_mutation = fixture.memory->cosim_checkpoint();
  pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                             fixture.interpreter);
  check(session.start(instance.instance_id, instance.memory_epoch).status ==
                pload::FramebufferExecutionStatus::AuthorizationRejected,
        "mutated framebuffer code/frontier entered execution");
  const auto modules = fixture.memory->post_seal_modules();
  check(after_mutation == fixture.memory->cosim_checkpoint() && modules.size() == 1U &&
            modules.front().execution_state == pmem::PostSealModuleExecutionState::Admitted,
        "stale framebuffer frontier changed post-mutation state");

  Fixture duplicate;
  auto duplicate_token = receipt(duplicate);
  const auto duplicate_admitted = pload::admit_framebuffer_blit_prx(
      *duplicate.memory, duplicate.scheduler, duplicate.main, duplicate.media_engine,
      duplicate_token, PSP_FRAMEBUFFER_BLIT_PRX);
  check(duplicate_admitted.admitted(), "framebuffer duplicate setup was not admitted");
  pload::FramebufferExecutionSession first(*duplicate.memory, duplicate.scheduler,
                                            duplicate.interpreter);
  check(first.start(duplicate_admitted.memory_result.instance.instance_id,
                    duplicate_admitted.memory_result.instance.memory_epoch)
                .status == pload::FramebufferExecutionStatus::BoundaryReached,
        "first framebuffer session did not reach boundary");
  pload::FramebufferExecutionSession second(*duplicate.memory, duplicate.scheduler,
                                             duplicate.interpreter);
  check(second.start(duplicate_admitted.memory_result.instance.instance_id,
                     duplicate_admitted.memory_result.instance.memory_epoch)
                .status == pload::FramebufferExecutionStatus::AlreadyStarted,
        "second framebuffer session re-entered a boundary-reached instance");
}

void test_framebuffer_execution_rejects_active_memory_authority() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_framebuffer_blit_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_FRAMEBUFFER_BLIT_PRX);
  check(admitted.admitted(), "framebuffer authority setup was not admitted");
  const int owner = 0;
  const auto after_release = [&] {
    Fixture baseline;
    auto baseline_token = receipt(baseline);
    check(pload::admit_framebuffer_blit_prx(
              *baseline.memory, baseline.scheduler, baseline.main,
              baseline.media_engine, baseline_token, PSP_FRAMEBUFFER_BLIT_PRX)
              .admitted(),
          "framebuffer authority baseline was not admitted");
    pcore::MemoryDispatchToken baseline_dispatch;
    check(baseline.memory->begin_dispatch(&owner, 1U, baseline.main,
                                          baseline_dispatch) ==
                  pcore::MemoryCapabilityStatus::Success &&
              baseline.memory->release_dispatch(&owner, baseline_dispatch) ==
                  pcore::MemoryCapabilityStatus::Success,
          "framebuffer authority baseline dispatch setup failed");
    return baseline.memory->cosim_checkpoint();
  }();
  pcore::MemoryDispatchToken dispatch;
  check(fixture.memory->begin_dispatch(&owner, 1U, fixture.main, dispatch) ==
            pcore::MemoryCapabilityStatus::Success,
        "test could not create framebuffer active-dispatch authority");
  pload::FramebufferExecutionSession session(*fixture.memory, fixture.scheduler,
                                             fixture.interpreter);
  check(session.start(admitted.memory_result.instance.instance_id,
                      admitted.memory_result.instance.memory_epoch)
                .status == pload::FramebufferExecutionStatus::QuiescenceRejected,
        "active memory authority was allowed into framebuffer entry");
  check(fixture.memory->release_dispatch(&owner, dispatch) ==
            pcore::MemoryCapabilityStatus::Success,
        "test could not release framebuffer active-dispatch authority");
  check(after_release == fixture.memory->cosim_checkpoint() &&
            fixture.memory->post_seal_modules().size() == 1U,
        "framebuffer active-authority rejection changed bytes, cache, or module table");
}

void test_admitted_lifecycle_executes_to_controlled_return() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(admitted.admitted(), "lifecycle execution setup was not admitted");
  pload::LifecycleExecutionSession session(*fixture.memory, fixture.scheduler,
                                           fixture.interpreter);
  const auto report = session.start(admitted.memory_result.instance.instance_id,
                                    admitted.memory_result.instance.memory_epoch,
                                    6U);
  pcore::CpuState expected(pcore::CoreId::Main,
                           admitted.memory_result.instance.entry,
                           pcore::EntryContext::PspProcess);
  expected.write_gpr(29U, 0x09fff000U);
  expected.write_gpr(31U, 0x0badf00dU);
  expected.write_gpr(3U, 0x08800000U);
  expected.pc = 0x0badf00dU;
  expected.next_pc = 0x0badf011U;
  expected.retired_cycles = 6U;
  expected.provenance = {"psprecomp/m4a/lifecycle.prx", ".text",
                         "admitted lifecycle module_start",
                         admitted.memory_result.instance.relocated_image_digest,
                         "MachineMemory",
                         admitted.memory_result.instance.memory_epoch};
  check(report.status == pload::LifecycleExecutionStatus::Returned &&
            report.retired_instructions == 6U && report.main.pc == 0x0badf00dU &&
            report.main.read_gpr(4U) == 0U && report.main.read_gpr(5U) == 0U &&
            report.main.read_gpr(29U) == 0x09fff000U &&
            report.main.read_gpr(31U) == 0x0badf00dU &&
            pcore::same_cpu_state(report.main, expected) &&
            report.memory_digest ==
                "38d62711bc785bcb3017e55d4c4e1d1856cd78f06c4e76f7dbd8da1df0e67014",
        "admitted lifecycle module did not reach the pinned coherent return: status=" +
            std::to_string(static_cast<unsigned>(report.status)) +
            " retired=" + std::to_string(report.retired_instructions) +
            " pc=" + std::to_string(report.main.pc) + " detail=" + report.detail);
  check(session.start(admitted.memory_result.instance.instance_id,
                      admitted.memory_result.instance.memory_epoch, 6U)
                .status == pload::LifecycleExecutionStatus::AlreadyStarted,
        "lifecycle module start was not one-shot");
  pload::LifecycleExecutionSession second_session(*fixture.memory, fixture.scheduler,
                                                  fixture.interpreter);
  check(second_session.start(admitted.memory_result.instance.instance_id,
                             admitted.memory_result.instance.memory_epoch, 6U)
                .status == pload::LifecycleExecutionStatus::AlreadyStarted,
        "a second lifecycle session re-entered an already-started instance");
}

void test_lifecycle_execution_rejections_are_no_effect() {
  {
    Fixture fixture;
    pload::LifecycleExecutionSession unadmitted(*fixture.memory, fixture.scheduler,
                                                fixture.interpreter);
    const auto before = fixture.memory->cosim_checkpoint();
    check(unadmitted.start(1U, 1U, 6U).status ==
              pload::LifecycleExecutionStatus::AuthorizationRejected,
          "unadmitted lifecycle instance entered execution");
    check_unchanged(before, fixture, 0U, "unadmitted lifecycle execution");
  }

  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(admitted.admitted(), "lifecycle rejection setup was not admitted");
  const auto instance = admitted.memory_result.instance;
  const auto before = fixture.memory->cosim_checkpoint();
  const auto instances = fixture.memory->post_seal_modules().size();

  pload::LifecycleExecutionSession session(*fixture.memory, fixture.scheduler,
                                           fixture.interpreter);
  check(session.start(instance.instance_id + 1U, instance.memory_epoch, 6U).status ==
                pload::LifecycleExecutionStatus::AuthorizationRejected &&
            session.start(instance.instance_id, instance.memory_epoch + 1U, 6U).status ==
                pload::LifecycleExecutionStatus::AuthorizationRejected &&
            session.start(instance.instance_id, instance.memory_epoch, 5U).status ==
                pload::LifecycleExecutionStatus::BudgetRejected,
        "wrong lifecycle identity or budget was accepted");
  check_unchanged(before, fixture, instances, "lifecycle identity/budget rejection");

  fixture.scheduler.schedule(1U, pcore::CoreId::Main, 1U);
  check(session.start(instance.instance_id, instance.memory_epoch, 6U).status ==
                pload::LifecycleExecutionStatus::SchedulerRejected,
        "scheduled event was permitted to cross lifecycle entry");
  check_unchanged(before, fixture, instances, "lifecycle scheduled-event rejection");
}

void test_lifecycle_execution_rejects_active_memory_authority() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(admitted.admitted(), "lifecycle authority setup was not admitted");
  const int owner = 0;
  const auto after_release = [&] {
    Fixture baseline;
    auto baseline_token = receipt(baseline);
    check(pload::admit_lifecycle_prx(*baseline.memory, baseline.scheduler,
                                     baseline.main, baseline.media_engine,
                                     baseline_token, PSP_LIFECYCLE_PRX)
                  .admitted(),
          "lifecycle authority baseline was not admitted");
    pcore::MemoryDispatchToken baseline_dispatch;
    check(baseline.memory->begin_dispatch(&owner, 1U, baseline.main,
                                          baseline_dispatch) ==
                  pcore::MemoryCapabilityStatus::Success &&
              baseline.memory->release_dispatch(&owner, baseline_dispatch) ==
                  pcore::MemoryCapabilityStatus::Success,
          "lifecycle authority baseline dispatch setup failed");
    return baseline.memory->cosim_checkpoint();
  }();
  pcore::MemoryDispatchToken dispatch;
  check(fixture.memory->begin_dispatch(&owner, 1U, fixture.main, dispatch) ==
            pcore::MemoryCapabilityStatus::Success,
        "test could not create lifecycle active-dispatch authority");
  pload::LifecycleExecutionSession session(*fixture.memory, fixture.scheduler,
                                           fixture.interpreter);
  check(session.start(admitted.memory_result.instance.instance_id,
                      admitted.memory_result.instance.memory_epoch, 6U)
                .status == pload::LifecycleExecutionStatus::QuiescenceRejected,
        "active memory authority was allowed into lifecycle entry");
  check(fixture.memory->release_dispatch(&owner, dispatch) ==
            pcore::MemoryCapabilityStatus::Success,
        "test could not release lifecycle active-dispatch authority");
  check(after_release == fixture.memory->cosim_checkpoint() &&
            fixture.memory->post_seal_modules().size() == 1U,
        "lifecycle active-authority rejection changed bytes, cache, or module table");
}

void test_lifecycle_execution_rejects_stale_memory_frontier() {
  Fixture fixture;
  auto token = receipt(fixture);
  const auto admitted = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(admitted.admitted(), "lifecycle stale-frontier setup was not admitted");
  pcore::MemoryFault fault;
  std::uint32_t observed = 0U;
  check(fixture.memory->device_read(pmem::kMainRamPhysicalBase, 4U, observed, fault),
        "test could not advance lifecycle memory frontier");
  const auto after_frontier = fixture.memory->cosim_checkpoint();
  pload::LifecycleExecutionSession session(*fixture.memory, fixture.scheduler,
                                           fixture.interpreter);
  check(session.start(admitted.memory_result.instance.instance_id,
                      admitted.memory_result.instance.memory_epoch, 6U)
                .status == pload::LifecycleExecutionStatus::AuthorizationRejected,
        "stale runtime-memory frontier entered lifecycle execution");
  check(after_frontier == fixture.memory->cosim_checkpoint() &&
            fixture.memory->post_seal_modules().size() == 1U,
        "stale lifecycle frontier rejection changed memory or module state");
}

void test_lifecycle_execution_irq_and_fault_are_fail_closed() {
  {
    Fixture fixture;
    auto token = receipt(fixture);
    const auto admitted = pload::admit_lifecycle_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_LIFECYCLE_PRX);
    check(admitted.admitted(), "lifecycle IRQ setup was not admitted");
    const auto before = fixture.memory->cosim_checkpoint();
    pload::set_lifecycle_execution_test_probe(
        pload::LifecycleExecutionTestProbe::EligibleInterrupt);
    pload::LifecycleExecutionSession session(*fixture.memory, fixture.scheduler,
                                             fixture.interpreter);
    check(session.start(admitted.memory_result.instance.instance_id,
                        admitted.memory_result.instance.memory_epoch, 6U)
                  .status == pload::LifecycleExecutionStatus::SchedulerRejected,
          "eligible IRQ entered lifecycle execution");
    const auto modules = fixture.memory->post_seal_modules();
    check(before == fixture.memory->cosim_checkpoint() && modules.size() == 1U &&
              modules.front().execution_state ==
                  pmem::PostSealModuleExecutionState::Admitted,
          "eligible IRQ changed lifecycle memory or state machine");
  }
  {
    Fixture fixture;
    auto token = receipt(fixture);
    const auto admitted = pload::admit_lifecycle_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_LIFECYCLE_PRX);
    check(admitted.admitted(), "lifecycle fault setup was not admitted");
    pload::set_lifecycle_execution_test_probe(
        pload::LifecycleExecutionTestProbe::IllegalFetchedInstruction);
    pload::LifecycleExecutionSession session(*fixture.memory, fixture.scheduler,
                                             fixture.interpreter);
    const auto report = session.start(admitted.memory_result.instance.instance_id,
                                      admitted.memory_result.instance.memory_epoch, 6U);
    const auto modules = fixture.memory->post_seal_modules();
    check(report.status == pload::LifecycleExecutionStatus::CpuFault &&
              report.retired_instructions == 0U && modules.size() == 1U &&
              modules.front().execution_state ==
                  pmem::PostSealModuleExecutionState::Faulted,
          "injected execution fault did not terminate as explicit Faulted state: status=" +
              std::to_string(static_cast<unsigned>(report.status)) +
              " retired=" + std::to_string(report.retired_instructions) +
              " state=" + std::to_string(static_cast<unsigned>(
                  modules.empty() ? pmem::PostSealModuleExecutionState::Admitted
                                  : modules.front().execution_state)));
  }
}

void test_stale_and_cross_memory_receipts_reject_before_effects() {
  Fixture stale;
  auto stale_token = receipt(stale);
  stale.scheduler.schedule(1U, pcore::CoreId::Main, 1U);
  const auto before = stale.memory->cosim_checkpoint();
  const auto rejected = pload::admit_lifecycle_prx(
      *stale.memory, stale.scheduler, stale.main, stale.media_engine,
      stale_token, PSP_LIFECYCLE_PRX);
  check(rejected.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            rejected.memory_result.status == pmem::PostSealModuleStatus::ReceiptRejected,
        "stale scheduler receipt was accepted");
  check_unchanged(before, stale, 0U, "stale receipt");

  Fixture left;
  Fixture right;
  auto cross_token = receipt(left);
  const auto right_before = right.memory->cosim_checkpoint();
  const auto cross = pload::admit_lifecycle_prx(
      *right.memory, left.scheduler, right.main, right.media_engine,
      cross_token, PSP_LIFECYCLE_PRX);
  check(cross.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            cross.memory_result.status == pmem::PostSealModuleStatus::ReceiptRejected,
        "cross-memory scheduler receipt was accepted");
  check_unchanged(right_before, right, 0U, "cross-memory receipt");

  Fixture memory_stale;
  auto memory_token = receipt(memory_stale);
  pcore::MemoryFault fault;
  std::uint32_t observed = 0U;
  check(memory_stale.memory->device_read(pmem::kMainRamPhysicalBase, 4U,
                                         observed, fault),
        "test could not advance authoritative memory frontier");
  const auto memory_before = memory_stale.memory->cosim_checkpoint();
  const auto stale_memory = pload::admit_lifecycle_prx(
      *memory_stale.memory, memory_stale.scheduler, memory_stale.main,
      memory_stale.media_engine, memory_token, PSP_LIFECYCLE_PRX);
  check(stale_memory.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            stale_memory.memory_result.status ==
                pmem::PostSealModuleStatus::ReceiptRejected,
        "receipt survived a changed authoritative memory frontier");
  check_unchanged(memory_before, memory_stale, 0U, "stale memory receipt");
}

void test_active_authority_and_callback_fault_reject_before_effects() {
  Fixture active;
  pcore::CpuState main(pcore::CoreId::Main);
  pcore::MemoryDispatchToken dispatch;
  const int owner = 0;
  const auto active_after_release = [&] {
    Fixture baseline;
    pcore::MemoryDispatchToken baseline_dispatch;
    check(baseline.memory->begin_dispatch(&owner, 1U, main,
                                          baseline_dispatch) ==
                  pcore::MemoryCapabilityStatus::Success &&
              baseline.memory->release_dispatch(&owner, baseline_dispatch) ==
                  pcore::MemoryCapabilityStatus::Success,
          "active-dispatch baseline setup failed");
    return baseline.memory->cosim_checkpoint();
  }();
  check(active.memory->begin_dispatch(&owner, 1U, main, dispatch) ==
            pcore::MemoryCapabilityStatus::Success,
        "test could not create active dispatch authority");
  auto token = receipt(active);
  const auto rejected = pload::admit_lifecycle_prx(
      *active.memory, active.scheduler, active.main, active.media_engine,
      token, PSP_LIFECYCLE_PRX);
  check(rejected.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            rejected.memory_result.status == pmem::PostSealModuleStatus::AuthorityActive &&
            active.memory->post_seal_modules().empty(),
        "active dispatch authority did not reject admission");
  check(active.memory->release_dispatch(&owner, dispatch) ==
            pcore::MemoryCapabilityStatus::Success,
        "test could not release active dispatch authority");
  check(active.memory->post_seal_modules().empty(),
        "active authority rejection changed module instances");
  check(active_after_release == active.memory->cosim_checkpoint(),
        "active dispatch rejection changed bytes or cache after release");

  Fixture callback;
  callback.adapter->update({psprecomp::baremetal::LoadCoreCacheUpdateKind::range,
                            0xffffffffU, 1U});
  auto callback_token = receipt(callback);
  const auto callback_before = callback.memory->cosim_checkpoint();
  const auto callback_rejected = pload::admit_lifecycle_prx(
      *callback.memory, callback.scheduler, callback.main,
      callback.media_engine, callback_token, PSP_LIFECYCLE_PRX);
  check(callback_rejected.status == pload::DynamicPrxAdmissionStatus::MemoryRejected &&
            callback_rejected.memory_result.status ==
                pmem::PostSealModuleStatus::CacheCallbackFaulted,
        "cache-callback failure did not reject admission");
  check_unchanged(callback_before, callback, 0U, "cache callback failure");
}

void test_lease_and_capture_authorities_reject_before_effects() {
  constexpr std::uint32_t kAddress = 0x08820000U;
  const int owner = 0;
  {
    Fixture fixture;
    seed_cached_word(fixture, kAddress);
    const auto before = fixture.memory->cosim_checkpoint();
    pcore::MemoryDispatchToken token;
    pcore::CachedStoreLease lease;
    check(fixture.memory->begin_dispatch(&owner, 1U, fixture.main, token) ==
                  pcore::MemoryCapabilityStatus::Success &&
              fixture.memory->acquire_cached_store_lease(
                  token, fixture.main, kAddress, 4U, lease) ==
                  pcore::MemoryCapabilityStatus::Success,
          "test could not create outstanding store lease");
    auto token_receipt = receipt(fixture);
    const auto rejected = pload::admit_lifecycle_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token_receipt, PSP_LIFECYCLE_PRX);
    check(rejected.memory_result.status == pmem::PostSealModuleStatus::AuthorityActive &&
              fixture.memory->release_dispatch(&owner, token) ==
                  pcore::MemoryCapabilityStatus::Success,
          "outstanding store lease did not reject admission");
    check_unchanged(before, fixture, 0U, "outstanding store lease");
  }
  {
    Fixture fixture;
    seed_cached_word(fixture, kAddress);
    pcore::MemoryDispatchToken token;
    pcore::CachedStoreLease lease;
    check(fixture.memory->begin_dispatch(&owner, 2U, fixture.main, token) ==
                  pcore::MemoryCapabilityStatus::Success &&
              fixture.memory->acquire_cached_store_lease(
                  token, fixture.main, kAddress, 4U, lease) ==
                  pcore::MemoryCapabilityStatus::Success &&
              fixture.memory->commit_cached_store_lease(token, lease,
                                                         0x55667788U) ==
                  pcore::MemoryCapabilityStatus::Success,
          "test could not create retained store lease");
    const auto expected_after_release = [&] {
      Fixture baseline;
      seed_cached_word(baseline, kAddress);
      pcore::MemoryDispatchToken baseline_token;
      pcore::CachedStoreLease baseline_lease;
      check(baseline.memory->begin_dispatch(&owner, 2U, baseline.main,
                                            baseline_token) ==
                    pcore::MemoryCapabilityStatus::Success &&
                baseline.memory->acquire_cached_store_lease(
                    baseline_token, baseline.main, kAddress, 4U,
                    baseline_lease) == pcore::MemoryCapabilityStatus::Success &&
                baseline.memory->commit_cached_store_lease(
                    baseline_token, baseline_lease, 0x55667788U) ==
                    pcore::MemoryCapabilityStatus::Success &&
                baseline.memory->release_dispatch(&owner, baseline_token) ==
                    pcore::MemoryCapabilityStatus::Success,
            "baseline retained-lease setup failed");
      return baseline.memory->cosim_checkpoint();
    }();
    auto token_receipt = receipt(fixture);
    const auto rejected = pload::admit_lifecycle_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token_receipt, PSP_LIFECYCLE_PRX);
    check(rejected.memory_result.status == pmem::PostSealModuleStatus::AuthorityActive &&
              fixture.memory->release_dispatch(&owner, token) ==
                  pcore::MemoryCapabilityStatus::Success &&
              expected_after_release == fixture.memory->cosim_checkpoint() &&
              fixture.memory->post_seal_modules().empty(),
          "retained store lease rejection changed effects after release");
  }
  {
    Fixture baseline;
    seed_cached_word(baseline, kAddress);
    baseline.main.pc = kAddress;
    baseline.main.next_pc = kAddress + 4U;
    pcore::MemoryDispatchToken baseline_token;
    pcore::CapturedFetchTicket baseline_ticket;
    bool fetched = false;
    std::uint32_t word = 0U;
    pcore::MemoryFault fault;
    check(baseline.memory->begin_dispatch(&owner, 3U, baseline.main,
                                          baseline_token) ==
                  pcore::MemoryCapabilityStatus::Success &&
              baseline.memory->capture_compiled_fetch(
                  &owner, baseline_token, baseline.main, kAddress,
                  baseline_ticket, fetched, word, fault) ==
                  pcore::MemoryCapabilityStatus::Success &&
              baseline.memory->abandon_captured_fetch(&owner, baseline_ticket) ==
                  pcore::MemoryCapabilityStatus::Success &&
              baseline.memory->release_dispatch(&owner, baseline_token) ==
                  pcore::MemoryCapabilityStatus::Success,
          "capture baseline setup failed");
    const auto expected = baseline.memory->cosim_checkpoint();
    Fixture fixture;
    seed_cached_word(fixture, kAddress);
    fixture.main.pc = kAddress;
    fixture.main.next_pc = kAddress + 4U;
    pcore::MemoryDispatchToken token;
    pcore::CapturedFetchTicket ticket;
    fetched = false;
    word = 0U;
    fault = {};
    check(fixture.memory->begin_dispatch(&owner, 3U, fixture.main, token) ==
                  pcore::MemoryCapabilityStatus::Success &&
              fixture.memory->capture_compiled_fetch(
                  &owner, token, fixture.main, kAddress, ticket, fetched, word,
                  fault) == pcore::MemoryCapabilityStatus::Success,
          "test could not create captured fetch authority");
    auto token_receipt = receipt(fixture);
    const auto rejected = pload::admit_lifecycle_prx(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token_receipt, PSP_LIFECYCLE_PRX);
    check(rejected.memory_result.status == pmem::PostSealModuleStatus::AuthorityActive &&
              fixture.memory->abandon_captured_fetch(&owner, ticket) ==
                  pcore::MemoryCapabilityStatus::Success &&
              fixture.memory->release_dispatch(&owner, token) ==
                  pcore::MemoryCapabilityStatus::Success &&
              expected == fixture.memory->cosim_checkpoint() &&
              fixture.memory->post_seal_modules().empty(),
          "captured fetch rejection changed effects after cleanup");
  }
}

void test_artifact_and_profile_rejections_do_not_mutate() {
  Fixture fixture;
  auto artifact_token = receipt(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  const auto artifact = pload::admit_lifecycle_prx(
      *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
      artifact_token, "missing-lifecycle.prx");
  check(artifact.status == pload::DynamicPrxAdmissionStatus::ArtifactRejected,
        "missing lifecycle artifact did not reject");
  check_unchanged(before, fixture, 0U, "artifact rejection");

  const auto temporary = std::filesystem::temp_directory_path() /
                         "psprecomp-dynamic-prx-admission-test";
  std::filesystem::create_directories(temporary);
  std::ifstream input(PSP_LIFECYCLE_PRX, std::ios::binary);
  const std::vector<std::uint8_t> good((std::istreambuf_iterator<char>(input)),
                                       std::istreambuf_iterator<char>());
  check(!good.empty(), "test could not read verified lifecycle fixture");
  const auto write = [&](const char* name, const std::vector<std::uint8_t>& bytes) {
    const auto path = temporary / name;
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    check(static_cast<bool>(output), "test could not write mutated lifecycle fixture");
    return path.string();
  };
  auto wrong_size = good;
  wrong_size.pop_back();
  auto wrong_hash = good;
  wrong_hash.front() ^= 0x01U;
  for (const auto& path : {write("wrong-size.prx", wrong_size),
                           write("wrong-hash.prx", wrong_hash)}) {
    Fixture mutated;
    const auto mutated_before = mutated.memory->cosim_checkpoint();
    auto mutated_receipt = receipt(mutated);
    const auto rejected = pload::admit_lifecycle_prx(
        *mutated.memory, mutated.scheduler, mutated.main, mutated.media_engine,
        mutated_receipt, path);
    check(rejected.status == pload::DynamicPrxAdmissionStatus::ArtifactRejected,
          "real wrong-size/raw-hash fixture did not reject");
    check_unchanged(mutated_before, mutated, 0U, "mutated raw artifact");
  }
  std::filesystem::remove_all(temporary);

  auto manifest = pload::registered_lifecycle_prx_manifest();
  manifest.machine_profile_digest = "not-the-locked-profile";
  check(!pload::validate_lifecycle_prx_manifest(manifest),
        "profile identity drift did not reject at the fixed manifest boundary");
  check_unchanged(before, fixture, 0U, "profile rejection");
}

void test_trusted_loader_mutation_rejections_are_no_effect() {
  for (const auto mutation : {pload::LifecyclePrxTestMutation::RelocatedIdentity,
                              pload::LifecyclePrxTestMutation::SegmentRange}) {
    Fixture fixture;
    const auto before = fixture.memory->cosim_checkpoint();
    auto token = receipt(fixture);
    const auto result = pload::admit_lifecycle_prx_for_test(
        *fixture.memory, fixture.scheduler, fixture.main, fixture.media_engine,
        token, PSP_LIFECYCLE_PRX, mutation);
    const auto expected = mutation == pload::LifecyclePrxTestMutation::RelocatedIdentity
                              ? pload::DynamicPrxAdmissionStatus::IdentityRejected
                              : pload::DynamicPrxAdmissionStatus::MemoryRejected;
    const auto expected_memory = mutation == pload::LifecyclePrxTestMutation::SegmentRange
                                     ? pmem::PostSealModuleStatus::RangeRejected
                                     : pmem::PostSealModuleStatus::ReceiptRejected;
    check(result.status == expected &&
              (mutation == pload::LifecyclePrxTestMutation::RelocatedIdentity ||
               result.memory_result.status == expected_memory),
          "trusted loader mutation did not reject at its intended boundary");
    check_unchanged(before, fixture, 0U, "trusted loader mutation");
  }
}

void test_eligible_interrupt_cannot_receive_a_receipt() {
  Fixture fixture;
  fixture.main.interrupt_control_valid = true;
  fixture.main.interrupt_control_enabled = true;
  fixture.main.cop0.status = 0x00000101U;
  fixture.main.cop0.cause = 0x00000100U;
  check(!fixture.scheduler
              .certify_quiescent(*fixture.memory,
                                 fixture.memory->admission_epoch(), fixture.main,
                                fixture.media_engine, fixture.interpreter)
             .has_value(),
        "eligible interrupt received a quiescent admission receipt");
}

}  // namespace

int main() {
  static_assert(!std::is_default_constructible_v<pcore::SchedulerQuiescenceReceipt>);
  static_assert(!std::is_copy_constructible_v<pcore::SchedulerQuiescenceReceipt>);
  test_lifecycle_admission_and_one_shot_receipt();
  test_framebuffer_manifest_identity_probe();
  test_framebuffer_writer_reaches_post_store_boundary();
  test_framebuffer_execution_rejections_are_fail_closed();
  test_framebuffer_execution_rejects_stale_frontier_and_duplicate();
  test_framebuffer_execution_rejects_active_memory_authority();
  test_admitted_lifecycle_executes_to_controlled_return();
  test_lifecycle_execution_rejections_are_no_effect();
  test_lifecycle_execution_rejects_active_memory_authority();
  test_lifecycle_execution_rejects_stale_memory_frontier();
  test_lifecycle_execution_irq_and_fault_are_fail_closed();
  test_stale_and_cross_memory_receipts_reject_before_effects();
  test_active_authority_and_callback_fault_reject_before_effects();
  test_lease_and_capture_authorities_reject_before_effects();
  test_artifact_and_profile_rejections_do_not_mutate();
  test_trusted_loader_mutation_rejections_are_no_effect();
  test_eligible_interrupt_cannot_receive_a_receipt();
  std::cout << "Dynamic PRX admission tests passed\n";
  return 0;
}
