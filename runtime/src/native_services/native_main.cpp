#include "native_services.hpp"
#include "module_linker.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_image_identity.hpp"
#include "prx_loader.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace pc = psprecomp::cpu;
namespace pb = psprecomp::baremetal;
namespace pn = psprecomp::runtime;
constexpr std::uint32_t kReturn = 0x0badf00cU;
constexpr std::uint32_t kStackBegin = 0x09ff0000U;
constexpr std::uint32_t kStackEnd = 0x0a000000U;

std::uint32_t number(const std::string& value) {
  if (value.empty() || value.front() == '-') throw std::runtime_error("invalid unsigned number");
  std::size_t used{};
  const auto parsed = std::stoull(value, &used, 0);
  if (used != value.size() || parsed > std::numeric_limits<std::uint32_t>::max()) {
    throw std::runtime_error("number is outside uint32 range");
  }
  return static_cast<std::uint32_t>(parsed);
}

std::string hex(const std::uint32_t value) {
  std::ostringstream out;
  out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
  return out.str();
}

std::string json(const std::string& value) {
  std::ostringstream out;
  out << '"';
  for (const unsigned char ch : value) {
    if (ch == '"' || ch == '\\') out << '\\' << ch;
    else if (ch < 32U) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<unsigned int>(ch);
    else out << ch;
  }
  out << '"';
  return out.str();
}

std::string link_errors_json(const pn::NativeModuleLinkResult& linked) {
  constexpr const char* kinds[] = {"invalid_input", "ambiguous_provider", "missing_provider",
      "missing_nid", "version_mismatch", "privilege_conflict", "invalid_relocation",
      "unsupported_syscall_export", "unmapped_target"};
  std::ostringstream result;
  result << '[';
  bool first = true;
  for (const auto& error : linked.errors) {
    if (!first) result << ',';
    first = false;
    const auto kind = static_cast<std::size_t>(error.kind);
    result << "{\"kind\":" << json(kind < std::size(kinds) ? kinds[kind] : "unknown")
           << ",\"library\":" << json(error.library) << ",\"nid\":" << json(hex(error.nid))
           << ",\"module_index\":" << error.location.module_index
           << ",\"import_index\":" << error.location.import_index
           << ",\"symbol_index\":" << error.location.symbol_index
           << ",\"variable\":" << (error.location.variable ? "true" : "false")
           << ",\"detail\":" << json(error.detail) << '}';
  }
  result << ']';
  return result.str();
}

struct Options {
  std::string prx;
  std::filesystem::path output;
  std::uint32_t load = 0x08804000U;
  std::uint32_t heap = 0x09000000U;
  std::uint32_t heap_size = 0x00f00000U;
  std::uint32_t budget = 1000000U;
  bool stage_only{};
  std::vector<std::pair<std::string, std::uint32_t>> modules;
};

Options parse(int argc, char** argv) {
  Options options;
  for (int index = 1; index < argc; ++index) {
    const std::string key(argv[index]);
    if (key == "--stage-only") { options.stage_only = true; continue; }
    if (index + 1 == argc) throw std::runtime_error("missing option value: " + key);
    const std::string value(argv[++index]);
    if (key == "--prx") options.prx = value;
    else if (key == "--output-dir") options.output = value;
    else if (key == "--load-address") options.load = number(value);
    else if (key == "--heap-base") options.heap = number(value);
    else if (key == "--heap-size") options.heap_size = number(value);
    else if (key == "--budget") options.budget = number(value);
    else if (key == "--module") {
      const auto separator = value.rfind('@');
      if (separator == std::string::npos || separator == 0U) throw std::runtime_error("module must be path@load-address");
      options.modules.emplace_back(value.substr(0U, separator), number(value.substr(separator + 1U)));
    }
    else throw std::runtime_error("unknown option: " + key);
  }
  if (options.prx.empty() || options.output.empty() || options.budget == 0U || (options.load & 3U) != 0U) {
    throw std::runtime_error("require --prx and new --output-dir; budget positive, load address word aligned");
  }
  if (std::filesystem::exists(options.output)) throw std::runtime_error("output directory already exists");
  return options;
}

bool overlaps(std::uint64_t begin, std::uint64_t size, std::uint64_t other, std::uint64_t other_size) {
  return begin < other + other_size && other < begin + size;
}

struct Import {
  std::string library;
  std::uint32_t nid{};
};

int export_capsule(const Options& options,
                   const std::vector<pn::NativeModuleInput>& modules,
                   const std::map<std::uint32_t, Import>& imports,
                   const pn::NativeModuleLinkResult& linked) {
  if (!linked.committed || !linked.errors.empty()) {
    throw std::runtime_error("cannot export a rejected module link");
  }
  std::filesystem::create_directories(options.output);
  std::ofstream manifest(options.output / "capsule.txt", std::ios::binary);
  std::ofstream report(options.output / "capsule.json", std::ios::binary);
  if (!manifest || !report) throw std::runtime_error("cannot create staging capsule");
  manifest << "psprecomp-native-capsule 1\n";
  report << "{\"schema\":\"psprecomp.native-capsule.v1\",\"executed\":false,"
         << "\"resolved_imports\":" << linked.resolved.size() << ",\"modules\":[";
  for (std::size_t index = 0; index < modules.size(); ++index) {
    const auto& module = modules[index];
    const auto& image = *module.image;
    const auto name = image.module_info.has_value() ? image.module_info->name : module.identity;
    const auto gp = image.module_info.has_value() ? image.module_info->global_pointer : 0U;
    manifest << "module " << index << ' ' << hex(image.entry) << ' ' << hex(gp)
             << ' ' << std::quoted(name) << '\n';
    if (index != 0U) report << ',';
    report << "{\"name\":" << json(name) << ",\"source_sha256\":" << json(module.identity)
           << ",\"entry\":" << json(hex(image.entry)) << ",\"gp\":" << json(hex(gp))
           << ",\"segments\":[";
    for (std::size_t part = 0; part < image.segments.size(); ++part) {
      const auto& segment = image.segments[part];
      if (image.memory || segment.attached_size != 0U || segment.bytes.size() != segment.size()) {
        throw std::runtime_error("capsule requires offline authoritative segment bytes");
      }
      const auto filename = "segment-" + std::to_string(index) + "-" + std::to_string(part) + ".bin";
      std::ofstream bytes(options.output / filename, std::ios::binary);
      bytes.write(reinterpret_cast<const char*>(segment.bytes.data()),
                  static_cast<std::streamsize>(segment.bytes.size()));
      bytes.flush();
      if (!bytes) throw std::runtime_error("cannot write capsule segment");
      manifest << "segment " << index << ' ' << hex(segment.runtime_address) << ' '
               << segment.size() << ' ' << segment.file_size << ' ' << segment.flags
               << ' ' << std::quoted(filename) << '\n';
      if (part != 0U) report << ',';
      report << "{\"file\":" << json(filename) << ",\"address\":" << json(hex(segment.runtime_address))
             << ",\"size\":" << segment.size() << ",\"file_size\":" << segment.file_size
             << ",\"flags\":" << segment.flags << ",\"sha256\":"
             << json(psprecomp::crypto::sha256(segment.bytes).lower_hex()) << '}';
    }
    report << "]}";
  }
  report << "],\"host_or_unresolved_function_imports\":[";
  bool first = true;
  for (const auto& [address, imported] : imports) {
    manifest << "import " << hex(address) << ' ' << std::quoted(imported.library)
             << ' ' << hex(imported.nid) << '\n';
    if (!first) report << ',';
    first = false;
    report << "{\"address\":" << json(hex(address)) << ",\"library\":" << json(imported.library)
           << ",\"nid\":" << json(hex(imported.nid)) << '}';
  }
  report << "]}\n";
  manifest.flush();
  report.flush();
  if (!manifest || !report) throw std::runtime_error("cannot finish staging capsule");
  return 0;
}

int run(const Options& options) {
  if (std::filesystem::file_size(options.prx) > 32U * 1024U * 1024U) {
    throw std::runtime_error("PRX exceeds 32 MiB limit");
  }
  std::ifstream input(options.prx, std::ios::binary);
  if (!input) throw std::runtime_error("cannot open PRX");
  std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(input)), {});
  if (raw.size() > 32U * 1024U * 1024U) throw std::runtime_error("PRX exceeds 32 MiB limit");
  auto image = pb::PrxImage::parse(raw, pb::RelocationDialect::loadcore).load(options.load);
  const auto image_identity = pb::relocated_prx_image_identity(image);
  if (!image_identity.succeeded()) throw std::runtime_error("cannot identify relocated PRX");
  std::vector<pb::LoadedPrx> providers;
  std::vector<std::string> provider_identities;
  providers.reserve(options.modules.size());
  for (const auto& [path, address] : options.modules) {
    if ((address & 3U) != 0U || std::filesystem::file_size(path) > 32U * 1024U * 1024U) {
      throw std::runtime_error("invalid provider load address or size");
    }
    std::ifstream provider_file(path, std::ios::binary);
    if (!provider_file) throw std::runtime_error("cannot open provider PRX");
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(provider_file)), {});
    providers.push_back(pb::PrxImage::parse(bytes, pb::RelocationDialect::loadcore).load(address));
    provider_identities.push_back(psprecomp::crypto::sha256(bytes).lower_hex());
  }
  std::vector<pn::NativeModuleInput> modules;
  const auto privilege = [](const pb::LoadedPrx& loaded) {
    return loaded.module_info.has_value() && (loaded.module_info->attributes & 0x1000U) != 0U
               ? pb::LibraryPrivilege::kernel : pb::LibraryPrivilege::user;
  };
  for (std::size_t index = 0U; index < providers.size(); ++index) {
    modules.push_back({provider_identities[index], &providers[index], privilege(providers[index])});
  }
  modules.push_back({psprecomp::crypto::sha256(raw).lower_hex(), &image, privilege(image)});
  const std::uint64_t heap_end = static_cast<std::uint64_t>(options.heap) + options.heap_size;
  if (options.heap < 0x08800000U || options.heap_size == 0U || heap_end > kStackBegin) {
    throw std::runtime_error("heap must fit user RAM below the reserved stack");
  }
  for (const auto& module : modules) {
  bool entry_executable = false;
  for (const auto& segment : module.image->segments) {
    const auto physical = segment.runtime_address & 0x1fffffffU;
    if (overlaps(physical, segment.size(), options.heap, options.heap_size) ||
        overlaps(physical, segment.size(), kStackBegin, kStackEnd - kStackBegin)) {
      throw std::runtime_error("PRX overlaps reserved heap or stack");
    }
    if ((module.image->entry & 3U) == 0U && (segment.flags & pb::kElfProgramFlagExecutable) != 0U && module.image->entry >= segment.runtime_address &&
        static_cast<std::uint64_t>(module.image->entry) + 4U <= static_cast<std::uint64_t>(segment.runtime_address) + segment.file_size) {
      entry_executable = true;
    }
  }
  if (!entry_executable) throw std::runtime_error("PRX entry is not file-backed executable code");
  }
  const auto linked = pn::NativeModuleLinker{}.link(modules);
  std::map<std::uint32_t, Import> imports;
  std::ostringstream unresolved_variables;
  std::uint32_t variable_count{};
  for (std::size_t module_index = 0U; module_index < modules.size(); ++module_index) {
  for (std::size_t import_index = 0U; import_index < modules[module_index].image->imports.size(); ++import_index) {
    const auto& library = modules[module_index].image->imports[import_index];
    for (std::size_t index = 0U; index < library.function_nids.size(); ++index) {
      const bool resolved = linked.committed && std::any_of(linked.resolved.begin(), linked.resolved.end(),
          [module_index, import_index, index](const pn::ModuleLinkResolved& value) {
            return !value.location.variable && value.location.module_index == module_index &&
                   value.location.import_index == import_index && value.location.symbol_index == index;
          });
      if (resolved) continue;
      const auto address = static_cast<std::uint64_t>(library.function_stubs) + index * 8U;
      if (address > 0xfffffffbULL || (address & 3U) != 0U ||
          !imports.emplace(static_cast<std::uint32_t>(address), Import{library.name, library.function_nids[index]}).second) {
        throw std::runtime_error("invalid or duplicate import stub address");
      }
    }
    for (const auto nid : library.variable_nids) {
      const bool resolved = linked.committed && std::any_of(linked.resolved.begin(), linked.resolved.end(),
          [module_index, import_index, nid](const pn::ModuleLinkResolved& value) {
            return value.location.variable && value.location.module_index == module_index &&
                   value.location.import_index == import_index && value.nid == nid;
          });
      if (resolved) continue;
      if (variable_count++ != 0U) unresolved_variables << ',';
      unresolved_variables << "{\"library\":" << json(library.name)
                           << ",\"nid\":" << json(hex(nid)) << '}';
    }
  }
  }
  const auto function_link_error = std::find_if(linked.errors.begin(), linked.errors.end(),
      [](const pn::ModuleLinkError& error) { return !error.location.variable; });
  if (options.stage_only) {
    if (function_link_error != linked.errors.end()) {
      throw std::runtime_error("module link rejected: " + function_link_error->library + "::" +
          hex(function_link_error->nid) + ": " + function_link_error->detail);
    }
    if (variable_count != 0U) throw std::runtime_error("cannot stage unresolved variable imports");
    return export_capsule(options, modules, imports, linked);
  }
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  auto memory = std::make_shared<psprecomp::memory::MachineMemory>(profile);
  auto adapter = psprecomp::loadcore::MemoryAdapter::create(memory);
  for (auto& module : modules) adapter->attach(*module.image);
  adapter->seal();
  std::size_t active_module{};
  const auto start_module = [&privilege](const pb::LoadedPrx& loaded, const std::string& identity) {
    pc::CpuState state(pc::CoreId::Main, loaded.entry, pc::EntryContext::PspProcess);
    state.set_base_privilege(privilege(loaded) == pb::LibraryPrivilege::kernel
                                 ? pc::PrivilegeMode::Kernel : pc::PrivilegeMode::User);
    state.write_gpr(29U, kStackEnd - 0x1000U);
    state.write_gpr(31U, kReturn);
    if (loaded.module_info.has_value()) state.write_gpr(28U, loaded.module_info->global_pointer);
    state.provenance = {loaded.module_info.has_value() ? loaded.module_info->name : identity,
                       "PT_LOAD", "staged ELF entry", identity, "PRX loader", 1U};
    return state;
  };
  pc::CpuState main = start_module(*modules.front().image, modules.front().identity);
  // Explicit loader-provided module entry, not an emulated reset state.
  pn::NativeServices services(options.heap, options.heap_size);
  pc::Interpreter interpreter;
  std::uint32_t retired{};
  std::uint32_t service_count{};
  std::string stop = variable_count == 0U ? "instruction_budget" : "unresolved_variable_import";
  std::string detail = variable_count == 0U ? "" : "module requires exported guest data before entry";
  if (!linked.errors.empty() &&
      (variable_count == 0U || function_link_error != linked.errors.end())) {
    stop = "module_link_rejected";
    detail = function_link_error != linked.errors.end()
        ? function_link_error->detail : linked.errors.front().detail;
  }
  std::ostringstream calls;
  while (linked.errors.empty() && variable_count == 0U && retired < options.budget) {
    if (main.pc == kReturn && !main.in_delay_slot) {
      if (active_module + 1U < modules.size()) {
        if (main.read_gpr(2U) != 0U) { stop = "provider_initialization_result"; break; }
        ++active_module;
        main = start_module(*modules[active_module].image, modules[active_module].identity);
        continue;
      }
      stop = "returned";
      break;
    }
    const auto imported = imports.find(main.pc);
    if (imported != imports.end()) {
      const auto call_pc = main.pc;
      const auto result = services.dispatch({imported->second.library, imported->second.nid}, main, *memory);
      if (result.status != pn::NativeServiceStatus::Completed) {
        stop = result.status == pn::NativeServiceStatus::Unsupported ? "unsupported_import" : "invalid_service_caller";
        detail = imported->second.library + ":" + hex(imported->second.nid) + ": " + result.detail;
        break;
      }
      if (service_count < 256U) {
        if (service_count != 0U) calls << ',';
        calls << "{\"library\":" << json(imported->second.library) << ",\"nid\":" << json(hex(imported->second.nid))
              << ",\"pc\":" << json(hex(call_pc)) << ",\"result\":" << json(hex(result.return_value)) << '}';
      }
      ++service_count;
      if (service_count >= options.budget) { stop = "service_budget"; break; }
      continue;
    }
    const auto result = interpreter.step(main, *memory);
    if (result.status != pc::StepStatus::Retired) {
      stop = "cpu_fault";
      detail = main.fault.message;
      break;
    }
    ++retired;
    // Functional bring-up estimate: one cycle per retired instruction at
    // 222 MHz. This is deterministic, not an Allegrex timing/IRQ model.
    if (retired % 222U == 0U) services.advance_time_us(1U);
  }
  std::filesystem::create_directories(options.output);
  std::ofstream report(options.output / "last_run_report.json", std::ios::binary);
  report << "{\"schema\":\"psprecomp.native-run.v1\",\"execution\":\"native-services\","
         << "\"cpu_backend\":\"interpreter-bridge\",\"timing\":\"functional-222-instructions-per-us\","
         << "\"process_time_us\":" << retired / 222U << ','
         << "\"firmware_boot\":false,\"prx_sha256\":" << json(psprecomp::crypto::sha256(raw).lower_hex())
         << ",\"relocated_identity\":" << json(image_identity.digest)
         << ",\"entry\":" << json(hex(image.entry)) << ",\"pc\":" << json(hex(main.pc))
         << ",\"v0\":" << json(hex(main.read_gpr(2U))) << ",\"retired_instructions\":" << retired
         << ",\"heap_base\":" << json(hex(options.heap)) << ",\"heap_size\":" << options.heap_size
         << ",\"loaded_modules\":" << modules.size() << ",\"active_module\":" << active_module
         << ",\"resolved_imports\":" << linked.resolved.size()
         << ",\"module_link_committed\":" << (linked.committed ? "true" : "false")
         << ",\"module_link_errors\":" << link_errors_json(linked)
         << ",\"modules\":[";
  for (std::size_t index = 0U; index < modules.size(); ++index) {
    if (index != 0U) report << ',';
    const auto& module = modules[index];
    report << "{\"sha256\":" << json(module.identity)
           << ",\"entry\":" << json(hex(module.image->entry))
           << ",\"name\":" << json(module.image->module_info.has_value() ? module.image->module_info->name : "") << '}';
  }
  report << "],\"gpr\":[";
  for (std::uint8_t index = 0U; index < 32U; ++index) {
    if (index != 0U) report << ',';
    report << json(hex(main.read_gpr(index)));
  }
  report << "]"
         << ",\"unresolved_variable_imports\":[" << unresolved_variables.str() << ']'
         << ",\"service_call_count\":" << service_count
         << ",\"service_calls_omitted\":" << (service_count > 256U ? service_count - 256U : 0U)
         << ",\"service_calls\":[" << calls.str() << "],\"stop_reason\":" << json(stop)
         << ",\"detail\":" << json(detail) << "}\n";
  if (!report) throw std::runtime_error("cannot write native run report");
  return stop == "returned" ? 0 : 2;
}
}  // namespace

int main(int argc, char** argv) {
  try { return run(parse(argc, argv)); }
  catch (const std::exception& error) { std::cerr << "psp-native: " << error.what() << '\n'; return 1; }
}
