#include "module_linker.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace psprecomp::runtime {
namespace {

using baremetal::ExportLibrary;
using baremetal::FunctionLinkStatus;
using baremetal::ImportLibrary;
using baremetal::LibraryPrivilege;
using baremetal::LoadedPrx;
using baremetal::PreparedVariableRelocations;
using baremetal::ResidentLibrary;
using baremetal::VariableRelocationStatus;

struct Provider final {
  std::size_t module_index{};
  std::size_t export_index{};
  const NativeModuleInput* module{};
  const ExportLibrary* library{};
  ResidentLibrary resident{};
};

struct StagedImport final {
  ModuleLinkLocation location;
  LoadedPrx* importer{};
  std::size_t import_index{};
  Provider* provider{};
  bool bind_functions{true};
  std::optional<PreparedVariableRelocations> variable_plan;
  std::vector<ModuleLinkResolved> resolved;
};

struct TargetLookup final {
  const NativeModuleInput* owner{};
  bool ambiguous{};
};

bool contains_word(const baremetal::LoadedSegment& segment,
                  const std::uint32_t address) {
  if (address < segment.runtime_address) {
    return false;
  }
  const auto offset = static_cast<std::uint64_t>(
      address - segment.runtime_address);
  return offset <= segment.size() && 4U <= segment.size() - offset;
}

TargetLookup find_target_owner(
    const std::vector<NativeModuleInput>& modules,
    const std::uint32_t address, const bool executable) {
  TargetLookup lookup;
  for (const auto& module : modules) {
    bool module_contains{};
    for (const auto& segment : module.image->segments) {
      if (!contains_word(segment, address)) {
        continue;
      }
      const auto offset = static_cast<std::uint64_t>(
          address - segment.runtime_address);
      if ((address & 3U) != 0U ||
          (executable &&
           ((segment.flags & baremetal::kElfProgramFlagExecutable) == 0U ||
            segment.file_size < offset + 4U))) {
        continue;
      }
      module_contains = true;
      break;
    }
    if (!module_contains) {
      continue;
    }
    if (lookup.owner != nullptr && lookup.owner != &module) {
      lookup.ambiguous = true;
    } else {
      lookup.owner = &module;
    }
  }
  return lookup;
}

void add_error(NativeModuleLinkResult& result, const ModuleLinkLocation location,
               const std::string& library, const std::uint32_t nid,
               const ModuleLinkErrorKind kind, std::string detail) {
  result.errors.push_back(
      {location, library, nid, kind, std::move(detail)});
}

void add_unresolved(NativeModuleLinkResult& result,
                    const ModuleLinkLocation location,
                    const std::string& library, const std::uint32_t nid,
                    const ModuleLinkUnresolvedKind kind, std::string detail) {
  result.unresolved.push_back(
      {location, library, nid, kind, std::move(detail)});
}

bool is_host_function_import(
    const ImportLibrary& imports, const std::uint32_t nid,
    const std::vector<NativeHostImport>& explicit_hosts) {
  // NativeServices is the staged host boundary for SysMem functions;
  // unsupported NIDs remain visible to that dispatcher as unsupported calls.
  if (imports.name == "SysMemUserForUser") {
    return true;
  }
  return std::any_of(
      explicit_hosts.begin(), explicit_hosts.end(),
      [&imports, nid](const NativeHostImport& host) {
        return host.library == imports.name && host.nid == nid;
      });
}

bool privilege_allows(const Provider& provider,
                      const LibraryPrivilege importer_privilege) {
  const bool syscall =
      (provider.library->attributes & baremetal::kLibrarySyscallExport) != 0U;
  if (provider.module->privilege == LibraryPrivilege::kernel &&
      importer_privilege == LibraryPrivilege::user && !syscall) {
    return false;
  }
  if (provider.module->privilege == LibraryPrivilege::kernel &&
      importer_privilege == LibraryPrivilege::kernel && syscall) {
    return false;
  }
  if (provider.module->privilege == LibraryPrivilege::user &&
      importer_privilege == LibraryPrivilege::kernel) {
    return false;
  }
  return true;
}

bool contains_nid(const std::vector<std::uint32_t>& nids,
                  const std::uint32_t nid) {
  return std::find(nids.begin(), nids.end(), nid) != nids.end();
}

bool has_duplicate_nid(const std::vector<std::uint32_t>& nids) {
  std::unordered_set<std::uint32_t> seen;
  for (const auto nid : nids) {
    if (!seen.insert(nid).second) {
      return true;
    }
  }
  return false;
}

std::string variable_status_detail(const VariableRelocationStatus status) {
  switch (status) {
    case VariableRelocationStatus::insufficient_resident_variables:
      return "provider has too few exported variables";
    case VariableRelocationStatus::null_variable_table:
      return "import variable table is null";
    case VariableRelocationStatus::missing_variable_nid:
      return "provider does not export the requested variable NID";
    case VariableRelocationStatus::illegal_user_relocation_stream:
      return "user relocation stream is in kernel address space";
    case VariableRelocationStatus::skipped_syscall_export:
      return "variable relocation was skipped for a syscall export";
    case VariableRelocationStatus::no_variables:
      return "no variable relocations were requested";
    case VariableRelocationStatus::applied:
      return "variable relocation preflight completed";
  }
  return "variable relocation preflight failed";
}

void add_symbol_error(NativeModuleLinkResult& result,
                      const ModuleLinkLocation base,
                      const ImportLibrary& imports,
                      const ModuleLinkErrorKind kind,
                      const std::string& detail) {
  for (std::size_t index = 0U; index < imports.function_nids.size(); ++index) {
    auto location = base;
    location.symbol_index = index;
    location.variable = false;
    add_unresolved(result, location, imports.name, imports.function_nids[index],
                   ModuleLinkUnresolvedKind::missing_provider, detail);
    add_error(result, location, imports.name, imports.function_nids[index],
              kind, detail);
  }
  for (std::size_t index = 0U; index < imports.variable_nids.size(); ++index) {
    auto location = base;
    location.symbol_index = index;
    location.variable = true;
    add_unresolved(result, location, imports.name, imports.variable_nids[index],
                   ModuleLinkUnresolvedKind::missing_provider, detail);
    add_error(result, location, imports.name, imports.variable_nids[index], kind,
              detail);
  }
  if (imports.function_nids.empty() && imports.variable_nids.empty()) {
    add_error(result, base, imports.name, 0U, kind, detail);
  }
}

void add_variable_error(NativeModuleLinkResult& result,
                        const ModuleLinkLocation base,
                        const ImportLibrary& imports,
                        const ModuleLinkErrorKind kind,
                        const std::string& detail) {
  if (imports.variable_nids.empty()) {
    add_error(result, base, imports.name, 0U, kind, detail);
    return;
  }
  for (std::size_t index = 0U; index < imports.variable_nids.size(); ++index) {
    auto location = base;
    location.symbol_index = index;
    location.variable = true;
    add_unresolved(result, location, imports.name, imports.variable_nids[index],
                   ModuleLinkUnresolvedKind::missing_provider, detail);
    add_error(result, location, imports.name, imports.variable_nids[index], kind,
              detail);
  }
}

void add_function_unresolved(NativeModuleLinkResult& result,
                             const ModuleLinkLocation base,
                             const ImportLibrary& imports,
                             const std::vector<NativeHostImport>& host_imports,
                             const std::string& detail) {
  for (std::size_t index = 0U; index < imports.function_nids.size(); ++index) {
    if (is_host_function_import(imports, imports.function_nids[index],
                                host_imports)) {
      continue;
    }
    auto location = base;
    location.symbol_index = index;
    location.variable = false;
    add_unresolved(result, location, imports.name, imports.function_nids[index],
                   ModuleLinkUnresolvedKind::missing_provider, detail);
  }
}

}  // namespace

NativeModuleLinkResult NativeModuleLinker::link(
    const std::vector<NativeModuleInput>& modules,
    const std::vector<NativeHostImport>& host_imports) const {
  NativeModuleLinkResult result;
  std::unordered_set<std::string> identities;
  std::unordered_set<const LoadedPrx*> images;
  std::size_t export_count{};

  for (std::size_t module_index = 0U; module_index < modules.size();
       ++module_index) {
    const auto& module = modules[module_index];
    const ModuleLinkLocation location{module_index, 0U, 0U, false};
    if (module.identity.empty() || module.image == nullptr ||
        !identities.insert(module.identity).second ||
        !images.insert(module.image).second) {
      add_error(result, location, {}, 0U, ModuleLinkErrorKind::invalid_input,
                "staged module identity or image is null or duplicated");
      continue;
    }
    export_count += module.image->exports.size();
  }
  if (!result.errors.empty()) {
    return result;
  }

  std::vector<Provider> providers;
  providers.reserve(export_count);
  for (std::size_t module_index = 0U; module_index < modules.size();
       ++module_index) {
    const auto& module = modules[module_index];
    for (std::size_t export_index = 0U;
         export_index < module.image->exports.size(); ++export_index) {
      const auto& library = module.image->exports[export_index];
      if (!library.name.has_value()) {
        continue;
      }
      if (has_duplicate_nid(library.function_nids) ||
          library.function_nids.size() != library.function_addresses.size() ||
          has_duplicate_nid(library.variable_nids) ||
          library.variable_nids.size() != library.variable_addresses.size()) {
        add_error(result,
                  {module_index, 0U, export_index, false}, *library.name, 0U,
                  ModuleLinkErrorKind::invalid_input,
                  "export NID and target tables are malformed or ambiguous");
        continue;
      }
      providers.push_back(Provider{
          module_index, export_index, &module, &library,
          ResidentLibrary{&library, module.privilege, nullptr, nullptr}});
    }
  }
  if (!result.errors.empty()) {
    return result;
  }

  std::vector<StagedImport> staged;
  for (std::size_t module_index = 0U; module_index < modules.size();
       ++module_index) {
    const auto& module = modules[module_index];
    for (std::size_t import_index = 0U;
         import_index < module.image->imports.size(); ++import_index) {
      auto& imports = module.image->imports[import_index];
      const ModuleLinkLocation base{module_index, import_index, 0U, false};

      for (std::size_t symbol_index = 0U;
           symbol_index < imports.function_nids.size(); ++symbol_index) {
        if (is_host_function_import(imports, imports.function_nids[symbol_index],
                                     host_imports)) {
          auto location = base;
          location.symbol_index = symbol_index;
          add_unresolved(result, location, imports.name,
                         imports.function_nids[symbol_index],
                         ModuleLinkUnresolvedKind::host_service,
                         "left unresolved for NativeServices");
        }
      }

      const bool has_host_function = std::any_of(
          imports.function_nids.begin(), imports.function_nids.end(),
          [&imports, &host_imports](const std::uint32_t nid) {
            return is_host_function_import(imports, nid, host_imports);
          });
      const bool all_host_function =
          !imports.function_nids.empty() &&
          std::all_of(imports.function_nids.begin(), imports.function_nids.end(),
                      [&imports, &host_imports](const std::uint32_t nid) {
                        return is_host_function_import(imports, nid,
                                                       host_imports);
                      });
      if ((all_host_function && imports.variable_nids.empty()) ||
          (imports.function_nids.empty() && imports.variable_nids.empty())) {
        continue;
      }

      std::vector<Provider*> candidates;
      std::vector<Provider*> lower_version;
      for (auto& provider : providers) {
        if (*provider.library->name != imports.name) {
          continue;
        }
        if (provider.library->version >= imports.version) {
          candidates.push_back(&provider);
        } else {
          lower_version.push_back(&provider);
        }
      }
      if (candidates.empty()) {
        const auto detail = lower_version.empty()
                                ? "no provider exports this library"
                                : "provider library version is too old";
        add_function_unresolved(result, base, imports, host_imports, detail);
        if (!imports.variable_nids.empty()) {
          add_variable_error(
              result, base, imports,
              lower_version.empty() ? ModuleLinkErrorKind::missing_provider
                                     : ModuleLinkErrorKind::version_mismatch,
              detail);
        }
        continue;
      }

      std::vector<Provider*> allowed;
      for (auto* candidate : candidates) {
        if (privilege_allows(*candidate, module.privilege)) {
          allowed.push_back(candidate);
        }
      }
      if (allowed.empty()) {
        add_symbol_error(result, base, imports,
                         ModuleLinkErrorKind::privilege_conflict,
                         "all compatible providers violate module privilege");
        continue;
      }

      const auto best_version = std::max_element(
          allowed.begin(), allowed.end(),
          [](const Provider* left, const Provider* right) {
            return left->library->version < right->library->version;
          });
      const auto selected_version = (*best_version)->library->version;
      std::vector<Provider*> best;
      for (auto* candidate : allowed) {
        if (candidate->library->version == selected_version) {
          best.push_back(candidate);
        }
      }
      if (best.size() != 1U) {
        add_symbol_error(result, base, imports,
                         ModuleLinkErrorKind::ambiguous_provider,
                         "multiple providers match library and version");
        continue;
      }
      auto* provider = best.front();
      if ((provider->library->attributes & baremetal::kLibrarySyscallExport) !=
          0U) {
        add_symbol_error(result, base, imports,
                         ModuleLinkErrorKind::unsupported_syscall_export,
                         "syscall exports require a measured guest syscall table");
        continue;
      }

      bool variable_missing{};
      for (std::size_t symbol_index = 0U;
           symbol_index < imports.function_nids.size(); ++symbol_index) {
        const auto nid = imports.function_nids[symbol_index];
        if (!is_host_function_import(imports, nid, host_imports) &&
            !contains_nid(provider->library->function_nids, nid)) {
          auto location = base;
          location.symbol_index = symbol_index;
          add_unresolved(result, location, imports.name, nid,
                         ModuleLinkUnresolvedKind::missing_provider,
                         "selected provider does not export this function NID");
        }
      }
      if (has_host_function) {
        for (std::size_t symbol_index = 0U;
             symbol_index < imports.function_nids.size(); ++symbol_index) {
          const auto nid = imports.function_nids[symbol_index];
          if (!is_host_function_import(imports, nid, host_imports) &&
              contains_nid(provider->library->function_nids, nid)) {
            auto location = base;
            location.symbol_index = symbol_index;
            add_unresolved(
                result, location, imports.name, nid,
                ModuleLinkUnresolvedKind::missing_provider,
                "function table deferred because it contains a host service");
          }
        }
      }
      for (std::size_t symbol_index = 0U;
           symbol_index < imports.variable_nids.size(); ++symbol_index) {
        const auto nid = imports.variable_nids[symbol_index];
        if (!contains_nid(provider->library->variable_nids, nid)) {
          auto location = base;
          location.symbol_index = symbol_index;
          location.variable = true;
          add_unresolved(result, location, imports.name, nid,
                         ModuleLinkUnresolvedKind::missing_provider,
                         "selected provider does not export this variable NID");
          add_error(result, location, imports.name, nid,
                    ModuleLinkErrorKind::missing_nid,
                    "selected provider does not export this variable NID");
          variable_missing = true;
        }
      }
      if (variable_missing) {
        continue;
      }

      std::vector<const NativeModuleInput*> function_target_owners(
          imports.function_nids.size());
      std::vector<const NativeModuleInput*> variable_target_owners(
          imports.variable_nids.size());
      std::vector<std::size_t> function_positions(
          imports.function_nids.size());
      std::vector<std::size_t> variable_positions(
          imports.variable_nids.size());
      bool target_error{};
      if (!has_host_function) {
        for (std::size_t symbol_index = 0U;
             symbol_index < imports.function_nids.size(); ++symbol_index) {
          const auto nid = imports.function_nids[symbol_index];
          if (is_host_function_import(imports, nid, host_imports) ||
              !contains_nid(provider->library->function_nids, nid)) {
            continue;
          }
          const auto position = static_cast<std::size_t>(std::distance(
              provider->library->function_nids.begin(),
              std::find(provider->library->function_nids.begin(),
                        provider->library->function_nids.end(), nid)));
          const auto lookup = find_target_owner(
              modules, provider->library->function_addresses[position], true);
          auto location = base;
          location.symbol_index = symbol_index;
          if (lookup.ambiguous) {
            add_error(result, location, imports.name, nid,
                      ModuleLinkErrorKind::invalid_input,
                      "function export target belongs to multiple staged modules");
            target_error = true;
          } else if (lookup.owner == nullptr) {
            add_unresolved(result, location, imports.name, nid,
                           ModuleLinkUnresolvedKind::missing_provider,
                           "function export target is not executable file-backed module memory");
            add_error(result, location, imports.name, nid,
                      ModuleLinkErrorKind::unmapped_target,
                      "function export target is not executable file-backed module memory");
            target_error = true;
          } else {
            function_positions[symbol_index] = position;
            function_target_owners[symbol_index] = lookup.owner;
          }
        }
      }
      for (std::size_t symbol_index = 0U;
           symbol_index < imports.variable_nids.size(); ++symbol_index) {
        const auto nid = imports.variable_nids[symbol_index];
        const auto position = static_cast<std::size_t>(std::distance(
            provider->library->variable_nids.begin(),
            std::find(provider->library->variable_nids.begin(),
                      provider->library->variable_nids.end(), nid)));
        const auto lookup = find_target_owner(
            modules, provider->library->variable_addresses[position], false);
        auto location = base;
        location.symbol_index = symbol_index;
        location.variable = true;
        if (lookup.ambiguous) {
          add_error(result, location, imports.name, nid,
                    ModuleLinkErrorKind::invalid_input,
                    "data export target belongs to multiple staged modules");
          target_error = true;
        } else if (lookup.owner == nullptr) {
          add_unresolved(result, location, imports.name, nid,
                         ModuleLinkUnresolvedKind::missing_provider,
                         "data export target is outside staged module memory");
          add_error(result, location, imports.name, nid,
                    ModuleLinkErrorKind::unmapped_target,
                    "data export target is outside staged module memory");
          target_error = true;
        } else {
          variable_positions[symbol_index] = position;
          variable_target_owners[symbol_index] = lookup.owner;
        }
      }
      if (target_error) {
        continue;
      }

      try {
        baremetal::validate_import_record_privilege(imports,
                                                     module.privilege);
        baremetal::preflight_function_imports(*module.image, import_index,
                                               provider->resident);
        StagedImport stage{base, module.image, import_index, provider,
                           !has_host_function, std::nullopt, {}};
        if (!has_host_function) {
          for (std::size_t symbol_index = 0U;
               symbol_index < imports.function_nids.size(); ++symbol_index) {
            const auto nid = imports.function_nids[symbol_index];
            if (is_host_function_import(imports, nid, host_imports) ||
                !contains_nid(provider->library->function_nids, nid) ||
                function_target_owners[symbol_index] == nullptr) {
              continue;
            }
            const auto position = function_positions[symbol_index];
            stage.resolved.push_back(
                {{module_index, import_index, symbol_index, false},
                 imports.name, nid, provider->module->identity,
                 provider->library->version,
                 function_target_owners[symbol_index]->identity,
                 provider->library->function_addresses[position]});
          }
        }
        if (!imports.variable_nids.empty()) {
          auto variable_plan = baremetal::prepare_variable_relocations(
              *module.image, import_index, provider->resident,
              module.privilege, baremetal::VariableRelocationMode::link);
          if (variable_plan.status() != VariableRelocationStatus::applied) {
            add_variable_error(
                result, base, imports, ModuleLinkErrorKind::invalid_relocation,
                variable_status_detail(variable_plan.status()));
            continue;
          }
          stage.variable_plan = std::move(variable_plan);
          for (std::size_t symbol_index = 0U;
               symbol_index < imports.variable_nids.size(); ++symbol_index) {
            const auto nid = imports.variable_nids[symbol_index];
            const auto position = variable_positions[symbol_index];
            stage.resolved.push_back(
                {{module_index, import_index, symbol_index, true},
                 imports.name, nid, provider->module->identity,
                 provider->library->version,
                 variable_target_owners[symbol_index]->identity,
                 provider->library->variable_addresses[position]});
          }
        }
        staged.push_back(std::move(stage));
      } catch (const std::exception& error) {
        if (!imports.variable_nids.empty()) {
          add_variable_error(result, base, imports,
                             ModuleLinkErrorKind::invalid_relocation,
                             error.what());
        } else {
          add_symbol_error(result, base, imports,
                           ModuleLinkErrorKind::invalid_relocation,
                           error.what());
        }
      }
    }
  }

  if (!result.errors.empty()) {
    return result;
  }

  for (auto& stage : staged) {
    if (stage.bind_functions) {
      const auto report =
          baremetal::bind_preflighted_function_imports_to_resident(
              *stage.importer, stage.import_index, stage.provider->resident);
      if (report.status != FunctionLinkStatus::linked) {
        // This is unreachable after the provider and privilege preflight. Keep
        // the result explicit if a future linker changes that contract.
        add_error(result, stage.location,
                  stage.importer->imports[stage.import_index].name, 0U,
                  ModuleLinkErrorKind::invalid_input,
                  "bare-metal function linker rejected a preflighted import");
        return result;
      }
    }
    if (stage.variable_plan.has_value()) {
      const auto variable_report =
          baremetal::apply_prepared_variable_relocations(
              *stage.importer, *stage.variable_plan);
      if (variable_report.status != VariableRelocationStatus::applied) {
        add_error(result, stage.location,
                  stage.importer->imports[stage.import_index].name, 0U,
                  ModuleLinkErrorKind::invalid_relocation,
                  variable_status_detail(variable_report.status));
        return result;
      }
    }
    result.resolved.insert(result.resolved.end(), stage.resolved.begin(),
                           stage.resolved.end());
  }
  result.committed = true;
  return result;
}

}  // namespace psprecomp::runtime
