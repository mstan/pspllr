#include "prx_registry.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace psprecomp::baremetal {
namespace {

[[noreturn]] void fail(const std::string& message) { throw FormatError(message); }

void require(bool condition, const std::string& message) {
  if (!condition) {
    fail(message);
  }
}

void validate_library(const ExportLibrary& library) {
  require(library.name.has_value(),
          "resident registry cannot hash a nameless export library");
  require(library.function_nids.size() == library.function_addresses.size(),
          "resident function NID and address counts differ");
  require(library.variable_nids.size() == library.variable_addresses.size(),
          "resident variable NID and address counts differ");
}

}  // namespace

std::size_t resident_library_hash(std::string_view name) noexcept {
  auto hash = static_cast<std::uint32_t>(name.size());
  for (const char character : name) {
    hash = (hash << 5U) | (hash >> 27U);
    const auto byte = static_cast<std::uint8_t>(character);
    hash ^= byte < 0x80U ? static_cast<std::uint32_t>(byte)
                         : 0xffffff00U | static_cast<std::uint32_t>(byte);
  }
  hash ^= (hash >> 8U) ^ (hash >> 16U) ^ (hash >> 24U);
  return hash & (kResidentLibraryHashBuckets - 1U);
}

ResidentRegistry::~ResidentRegistry() {
  for (auto& entry : entries_) {
    release_syscall(entry);
  }
}

ResidentRegistrationResult ResidentRegistry::register_library(
    const ExportLibrary& library, LibraryPrivilege privilege,
    std::optional<SyscallCountSamples> count_samples) {
  reject_callback_reentry();
  validate_library(library);
  const bool syscall = (library.attributes & kLibrarySyscallExport) != 0U;
  if (privilege == LibraryPrivilege::user && syscall) {
    return {ResidentRegistrationStatus::illegal_permission, std::nullopt};
  }
  require(syscall || !count_samples.has_value(),
          "direct resident registration unexpectedly has Count samples");

  const auto bucket = resident_library_hash(*library.name);
  std::vector<Client*> clients_to_bind;
  clients_to_bind.reserve(clients_.size());
  for (auto* current = buckets_[bucket]; current != nullptr;
       current = current->next) {
    if (current->library.name != library.name) {
      continue;
    }
    if (current->privilege != privilege ||
        (current->library.attributes & kLibraryWeakExport) == 0U) {
      return {ResidentRegistrationStatus::already_exists, std::nullopt};
    }
    if (library.version <= current->library.version) {
      return {ResidentRegistrationStatus::not_needed, std::nullopt};
    }
    auto** client_slot = &current->clients_head;
    while (*client_slot != nullptr) {
      auto* client = *client_slot;
      if (!client->exclusive) {
        *client_slot = client->next;
        client->resident = nullptr;
        client->queued = false;
        client->next = nullptr;
        clients_to_bind.insert(clients_to_bind.begin(), client);
      } else {
        client_slot = &client->next;
      }
    }
  }

  require(!syscall || count_samples.has_value() || count_source_ != nullptr,
          "syscall resident registration lacks a Count source or two samples");
  require(!syscall || syscall_table_ != nullptr,
          "syscall resident registration lacks a guest syscall table");
  require(next_resident_token_ != 0U,
          "resident registration token space exhausted");

  auto normalized_library = library;
  normalized_library.attributes = static_cast<std::uint16_t>(
      normalized_library.attributes &
      static_cast<std::uint16_t>(~kLibraryAutoExport));

  std::optional<GuestSyscallAllocation> syscall_allocation;
  if (syscall) {
    if (count_samples.has_value()) {
      syscall_allocation = syscall_table_->allocate(
          library.function_addresses, count_samples->padding,
          count_samples->rotation);
    } else {
      count_read_active_ = true;
      struct ResetCountRead final {
        bool& active;
        ~ResetCountRead() { active = false; }
      } reset{count_read_active_};
      syscall_allocation = syscall_table_->allocate(
          library.function_addresses, *count_source_);
    }
    if (!syscall_allocation.has_value()) {
      return {ResidentRegistrationStatus::syscall_table_full, std::nullopt};
    }
  }

  for (auto* client = unlinked_head_; client != nullptr;
       client = client->next) {
    if (client->name == *library.name &&
        (privilege == LibraryPrivilege::kernel ||
         client->privilege == LibraryPrivilege::user)) {
      clients_to_bind.insert(clients_to_bind.begin(), client);
    }
  }

  const ResidentLibrary pending_resident{
      &normalized_library, privilege,
      syscall_allocation.has_value() ? syscall_table_ : nullptr,
      syscall_allocation.has_value() ? &*syscall_allocation : nullptr};
  std::vector<PreparedVariableRelocations> variable_plans;
  variable_plans.reserve(clients_to_bind.size());
  try {
    for (auto* client : clients_to_bind) {
      validate_client(*client);
      preflight_function_imports(*client->importer, client->import_index,
                                 pending_resident);
      variable_plans.push_back(prepare_variable_relocations(
          *client->importer, client->import_index, pending_resident,
          client->privilege, VariableRelocationMode::link));
    }
  } catch (...) {
    if (syscall_allocation.has_value()) {
      static_cast<void>(syscall_table_->release(*syscall_allocation));
    }
    throw;
  }

  const auto token = next_resident_token_;
  try {
    entries_.push_front(Entry{std::move(normalized_library), privilege,
                              syscall_allocation, bucket, buckets_[bucket],
                              nullptr, token});
  } catch (...) {
    if (syscall_allocation.has_value()) {
      static_cast<void>(syscall_table_->release(*syscall_allocation));
    }
    throw;
  }
  auto& new_entry = entries_.front();
  const ResidentLibrary new_resident{
      &new_entry.library, new_entry.privilege,
      new_entry.syscall_allocation.has_value() ? syscall_table_ : nullptr,
      new_entry.syscall_allocation.has_value()
          ? &*new_entry.syscall_allocation
          : nullptr};
  for (std::size_t i = 0; i < clients_to_bind.size(); ++i) {
    auto* client = clients_to_bind[i];
    detach_client(*client);
    client->last_report = bind_preflighted_function_imports_to_resident(
        *client->importer, client->import_index, new_resident);
    client->last_variable_report = apply_prepared_variable_relocations(
        *client->importer, variable_plans[i]);
    const bool raw_variables =
        client->import_snapshot.has_raw_variable_stubs();
    if (raw_variables &&
        (new_entry.library.attributes & kLibrarySyscallExport) == 0U) {
      emit_cache_update(client->import_snapshot,
                        LoadCoreCacheUpdateKind::all);
    }
    emit_cache_update(
        client->import_snapshot,
        raw_variables ? LoadCoreCacheUpdateKind::all
                      : LoadCoreCacheUpdateKind::range);
    attach_client(*client, new_entry);
  }
  buckets_[bucket] = &new_entry;
  ++next_resident_token_;

  ResidentRegistration registration;
  registration.owner_ = this;
  registration.token_ = token;
  return {ResidentRegistrationStatus::registered, registration};
}

const ResidentRegistry::Entry* ResidentRegistry::find_live(
    const ResidentRegistration& registration) const noexcept {
  if (registration.owner_ != this || registration.token_ == 0U) {
    return nullptr;
  }
  const auto found = std::find_if(
      entries_.begin(), entries_.end(),
      [&registration](const Entry& entry) {
        return entry.token == registration.token_;
      });
  return found == entries_.end() ? nullptr : &*found;
}

ResidentRegistry::Entry* ResidentRegistry::find_live(
    const ResidentRegistration& registration) noexcept {
  return const_cast<Entry*>(
      static_cast<const ResidentRegistry&>(*this).find_live(registration));
}

bool ResidentRegistry::owns(
    const ResidentRegistration& registration) const noexcept {
  return find_live(registration) != nullptr;
}

const ResidentRegistry::Client* ResidentRegistry::find_live(
    const FunctionClientRegistration& registration) const noexcept {
  if (registration.owner_ != this || registration.token_ == 0U) {
    return nullptr;
  }
  const auto found = std::find_if(
      clients_.begin(), clients_.end(),
      [&registration](const Client& client) {
        return client.token == registration.token_;
      });
  return found == clients_.end() ? nullptr : &*found;
}

ResidentRegistry::Client* ResidentRegistry::find_live(
    const FunctionClientRegistration& registration) noexcept {
  return const_cast<Client*>(
      static_cast<const ResidentRegistry&>(*this).find_live(registration));
}

bool ResidentRegistry::owns(
    const FunctionClientRegistration& registration) const noexcept {
  return find_live(registration) != nullptr;
}

std::size_t ResidentRegistry::queued_client_count() const noexcept {
  std::size_t count = 0U;
  for (auto* client = unlinked_head_; client != nullptr;
       client = client->next) {
    ++count;
  }
  return count;
}

std::size_t ResidentRegistry::orphaned_client_count() const noexcept {
  return static_cast<std::size_t>(std::count_if(
      clients_.begin(), clients_.end(), [](const Client& client) {
        return client.resident == nullptr && !client.queued;
      }));
}

void ResidentRegistry::release_syscall(Entry& entry) noexcept {
  if (entry.syscall_allocation.has_value()) {
    static_cast<void>(syscall_table_->release(*entry.syscall_allocation));
    entry.syscall_allocation.reset();
  }
}

void ResidentRegistry::validate_client(const Client& client) const {
  validate_memory_binding(*client.importer);
  require(client.import_index < client.importer->imports.size(),
          "durable client import index changed");
  const auto& current = client.importer->imports[client.import_index];
  const auto& expected = client.import_snapshot;
  require(current.runtime_address == client.entry_identity &&
              current.runtime_address == expected.runtime_address &&
              current.name == expected.name &&
              current.version == expected.version &&
              current.attributes == expected.attributes &&
              current.entry_length_words == expected.entry_length_words &&
              current.variable_stub_count == expected.variable_stub_count &&
              current.alternate_variable_count_word ==
                  expected.alternate_variable_count_word &&
              current.function_nids == expected.function_nids &&
              current.variable_nids == expected.variable_nids &&
              current.variable_relocation_addresses ==
                  expected.variable_relocation_addresses &&
              current.function_stubs == expected.function_stubs &&
              current.variable_stubs == expected.variable_stubs &&
              current.name_address == expected.name_address &&
              current.nid_table_address == expected.nid_table_address,
          "durable client import metadata changed");
}

void ResidentRegistry::validate_memory_binding(
    const LoadedPrx& importer) const {
  const auto* sink_memory =
      cache_updates_ != nullptr ? cache_updates_->memory_owner() : nullptr;
  require(importer.memory.get() == sink_memory,
          "importer memory and cache-update sink have different authorities");
}

void ResidentRegistry::detach_client(Client& client) noexcept {
  if (client.resident == nullptr && !client.queued) {
    return;
  }
  auto** slot = client.resident != nullptr ? &client.resident->clients_head
                                           : &unlinked_head_;
  while (*slot != &client) {
    slot = &(*slot)->next;
  }
  *slot = client.next;
  client.resident = nullptr;
  client.queued = false;
  client.next = nullptr;
}

void ResidentRegistry::attach_client(Client& client, Entry& resident) noexcept {
  client.resident = &resident;
  client.queued = false;
  client.next = resident.clients_head;
  resident.clients_head = &client;
}

void ResidentRegistry::queue_client(Client& client) noexcept {
  client.resident = nullptr;
  client.queued = true;
  client.next = unlinked_head_;
  unlinked_head_ = &client;
}

void ResidentRegistry::emit_cache_update(
    const ImportLibrary& imports, LoadCoreCacheUpdateKind kind) const noexcept {
  if (cache_updates_ == nullptr) {
    return;
  }
  const bool range = kind == LoadCoreCacheUpdateKind::range ||
                     kind == LoadCoreCacheUpdateKind::data_range;
  const auto size = range
                        ? static_cast<std::uint32_t>(
                              imports.function_nids.size() * 8U)
                        : 0U;
  cache_update_active_ = true;
  cache_updates_->update(
      LoadCoreCacheUpdate{kind, range ? imports.function_stubs : 0U, size});
  cache_update_active_ = false;
}

void ResidentRegistry::reject_callback_reentry() const {
  require(!cache_update_active_,
          "cache update sink reentered the resident registry");
  require(!count_read_active_,
          "Count source reentered the resident registry");
}

bool ResidentRegistry::can_release(
    const ResidentRegistration& registration) const noexcept {
  const auto* entry = find_live(registration);
  if (entry == nullptr) {
    return false;
  }
  for (auto* client = entry->clients_head; client != nullptr;
       client = client->next) {
    if (!client->weak) {
      return false;
    }
  }
  return true;
}

ResidentReleaseStatus ResidentRegistry::release(
    const ResidentRegistration& registration) {
  reject_callback_reentry();
  auto* entry = find_live(registration);
  if (entry == nullptr) {
    return ResidentReleaseStatus::not_found;
  }

  auto** client_slot = &entry->clients_head;
  while (*client_slot != nullptr) {
    auto* client = *client_slot;
    if (client->weak) {
      validate_client(*client);
      const ResidentLibrary resident{
          &entry->library, entry->privilege,
          entry->syscall_allocation.has_value() ? syscall_table_ : nullptr,
          entry->syscall_allocation.has_value()
              ? &*entry->syscall_allocation
              : nullptr};
      const auto variable_plan = prepare_variable_relocations(
          *client->importer, client->import_index, resident,
          client->privilege, VariableRelocationMode::unlink);
      mark_function_imports_unresolved(*client->importer,
                                       client->import_index);
      emit_cache_update(client->import_snapshot,
                        LoadCoreCacheUpdateKind::range);
      client->last_variable_report = apply_prepared_variable_relocations(
          *client->importer, variable_plan);
      if (client->import_snapshot.has_raw_variable_stubs()) {
        emit_cache_update(client->import_snapshot,
                          LoadCoreCacheUpdateKind::all);
      }
      *client_slot = client->next;
      client->last_report = FunctionLinkReport{};
      client->last_report.status = FunctionLinkStatus::weak_unresolved;
      client->last_report.unresolved_stubs =
          client->importer->imports[client->import_index]
              .function_nids.size();
      client->last_report.pending_variable_stubs =
          client->importer->imports[client->import_index]
              .variable_nids.size();
      client->next = nullptr;
      queue_client(*client);
    } else {
      client_slot = &client->next;
    }
  }
  if (entry->clients_head != nullptr) {
    return ResidentReleaseStatus::in_use;
  }

  auto** slot = &buckets_[entry->bucket];
  while (*slot != entry) {
    slot = &(*slot)->next;
  }
  *slot = entry->next;
  release_syscall(*entry);
  const auto found = std::find_if(entries_.begin(), entries_.end(),
                                  [entry](const Entry& candidate) {
                                    return &candidate == entry;
                                  });
  entries_.erase(found);
  return ResidentReleaseStatus::released;
}

bool ResidentRegistry::unregister(
    const ResidentRegistration& registration) {
  reject_callback_reentry();
  return release(registration) == ResidentReleaseStatus::released;
}

FunctionClientRegistrationResult ResidentRegistry::link_client(
    std::shared_ptr<LoadedPrx> importer, std::size_t import_index,
    LibraryPrivilege importer_privilege) {
  reject_callback_reentry();
  require(importer != nullptr, "durable function client importer is null");
  validate_memory_binding(*importer);
  require(import_index < importer->imports.size(),
          "import library index is out of range");
  const auto& imports = importer->imports[import_index];
  validate_import_record_privilege(imports, importer_privilege);
  require(imports.runtime_address != 0U,
          "durable function client lacks a guest entry-table identity");
  const auto entry_identity = imports.runtime_address;
  const auto import_snapshot = imports;
  const auto name = imports.name;
  const bool weak = (imports.attributes & kLibraryWeakImport) != 0U;

  const auto queued_duplicate = std::find_if(
      clients_.begin(), clients_.end(), [&imports](const Client& client) {
        return client.queued &&
               client.entry_identity == imports.runtime_address;
      });
  if (queued_duplicate != clients_.end()) {
    FunctionClientRegistration registration;
    registration.owner_ = this;
    registration.token_ = queued_duplicate->token;
    return {FunctionClientRegistrationStatus::already_tracked,
            queued_duplicate->last_report, registration,
            queued_duplicate->last_variable_report};
  }

  std::vector<Entry*> candidates;
  std::vector<ResidentLibrary> residents;
  for (auto* entry = buckets_[resident_library_hash(name)]; entry != nullptr;
       entry = entry->next) {
    candidates.push_back(entry);
    residents.push_back(ResidentLibrary{
        &entry->library, entry->privilege,
        entry->syscall_allocation.has_value() ? syscall_table_ : nullptr,
        entry->syscall_allocation.has_value()
            ? &*entry->syscall_allocation
            : nullptr});
  }
  const auto selection =
      select_function_resident(imports, importer_privilege, residents);
  if (selection.status == FunctionLinkStatus::linked) {
    require(selection.resident_index.has_value() &&
                *selection.resident_index < candidates.size(),
            "linked client selection lacks a registry resident");
    auto* selected = candidates[*selection.resident_index];
    for (auto* duplicate = selected->clients_head; duplicate != nullptr;
         duplicate = duplicate->next) {
      if (duplicate->entry_identity == entry_identity) {
        FunctionClientRegistration registration;
        registration.owner_ = this;
        registration.token_ = duplicate->token;
        return {FunctionClientRegistrationStatus::already_tracked,
                duplicate->last_report, registration,
                duplicate->last_variable_report};
      }
    }
  }
  require(next_client_token_ != 0U,
          "function client registration token space exhausted");

  PreparedVariableRelocations variable_plan;
  if (selection.status == FunctionLinkStatus::linked) {
    variable_plan = prepare_variable_relocations(
        *importer, import_index,
        residents[*selection.resident_index], importer_privilege,
        VariableRelocationMode::link);
  }

  const auto token = next_client_token_;
  clients_.push_front(Client{
      std::move(importer), import_index, entry_identity, import_snapshot,
      importer_privilege, name, weak, false, nullptr, false, nullptr, token,
      FunctionLinkReport{}, VariableRelocationReport{}});
  auto& client = clients_.front();
  try {
    client.last_report = link_function_imports(
        *client.importer, client.import_index, client.privilege, residents);
    if (client.last_report.status == FunctionLinkStatus::linked) {
      require(client.last_report.resident_index.has_value() &&
                  *client.last_report.resident_index < candidates.size(),
              "linked client lacks a registry resident");
      auto* selected = candidates[*client.last_report.resident_index];
      client.last_variable_report = apply_prepared_variable_relocations(
          *client.importer, variable_plan);
      const bool raw_variables =
          client.import_snapshot.has_raw_variable_stubs();
      if (raw_variables &&
          (selected->library.attributes & kLibrarySyscallExport) == 0U) {
        emit_cache_update(client.import_snapshot,
                          LoadCoreCacheUpdateKind::all);
      }
      emit_cache_update(
          client.import_snapshot,
          raw_variables ? LoadCoreCacheUpdateKind::data_all
                        : LoadCoreCacheUpdateKind::data_range);
      attach_client(client, *selected);
    } else if (client.last_report.status !=
               FunctionLinkStatus::weak_unresolved) {
      const auto report = client.last_report;
      clients_.pop_front();
      return {FunctionClientRegistrationStatus::rejected, report,
              std::nullopt, VariableRelocationReport{}};
    } else {
      queue_client(client);
      emit_cache_update(client.import_snapshot,
                        LoadCoreCacheUpdateKind::range);
    }
  } catch (...) {
    clients_.pop_front();
    throw;
  }
  ++next_client_token_;

  FunctionClientRegistration registration;
  registration.owner_ = this;
  registration.token_ = token;
  const auto status = client.resident != nullptr
                          ? FunctionClientRegistrationStatus::linked
                          : FunctionClientRegistrationStatus::weak_queued;
  return {status, client.last_report, registration,
          client.last_variable_report};
}

bool ResidentRegistry::unlink_client(
    const FunctionClientRegistration& registration) {
  reject_callback_reentry();
  auto* client = find_live(registration);
  if (client == nullptr) {
    return false;
  }
  validate_client(*client);
  unlink_function_imports(*client->importer, client->import_index);
  detach_client(*client);
  const auto found = std::find_if(clients_.begin(), clients_.end(),
                                  [client](const Client& candidate) {
                                    return &candidate == client;
                                  });
  clients_.erase(found);
  return true;
}

std::vector<ResidentLibrary> ResidentRegistry::lookup_bucket(
    std::string_view name) const {
  std::vector<ResidentLibrary> result;
  for (auto* entry = buckets_[resident_library_hash(name)]; entry != nullptr;
       entry = entry->next) {
    result.push_back(ResidentLibrary{
        &entry->library, entry->privilege,
        entry->syscall_allocation.has_value() ? syscall_table_ : nullptr,
        entry->syscall_allocation.has_value() ? &*entry->syscall_allocation
                                             : nullptr});
  }
  return result;
}

FunctionLinkReport ResidentRegistry::link_imports(
    LoadedPrx& importer, std::size_t import_index,
    LibraryPrivilege importer_privilege) const {
  reject_callback_reentry();
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  validate_memory_binding(importer);
  validate_import_record_privilege(importer.imports[import_index],
                                   importer_privilege);
  const auto residents = lookup_bucket(importer.imports[import_index].name);
  const auto selection = select_function_resident(
      importer.imports[import_index], importer_privilege, residents);
  PreparedVariableRelocations variable_plan;
  if (selection.status == FunctionLinkStatus::linked) {
    variable_plan = prepare_variable_relocations(
        importer, import_index, residents[*selection.resident_index],
        importer_privilege, VariableRelocationMode::link);
  }
  auto report = link_function_imports(importer, import_index,
                                      importer_privilege, residents);
  const auto& imports = importer.imports[import_index];
  if (report.status == FunctionLinkStatus::linked) {
    require(report.resident_index.has_value() &&
                *report.resident_index < residents.size(),
            "linked import cache update lacks a resident");
    static_cast<void>(
        apply_prepared_variable_relocations(importer, variable_plan));
    const bool raw_variables = imports.has_raw_variable_stubs();
    if (raw_variables &&
        (residents[*report.resident_index].library->attributes &
         kLibrarySyscallExport) == 0U) {
      emit_cache_update(imports, LoadCoreCacheUpdateKind::all);
    }
    emit_cache_update(imports,
                      raw_variables ? LoadCoreCacheUpdateKind::data_all
                                    : LoadCoreCacheUpdateKind::data_range);
  } else if (report.status == FunctionLinkStatus::weak_unresolved) {
    emit_cache_update(imports, LoadCoreCacheUpdateKind::range);
  }
  return report;
}

}  // namespace psprecomp::baremetal
