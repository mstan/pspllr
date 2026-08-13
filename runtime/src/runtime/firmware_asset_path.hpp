#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

namespace psprecomp::runtime {

enum class Flash0HostPathStatus {
  Ok,
  EmptyHostRoot,
  UnsupportedDevice,
  UnsupportedFlash0Path,
  PathTraversal,
  MissingHostFile,
};

struct Flash0HostPathResult final {
  Flash0HostPathStatus status{Flash0HostPathStatus::UnsupportedDevice};
  std::filesystem::path host_path;
};

struct Flash0HostReadResult final {
  Flash0HostPathStatus status{Flash0HostPathStatus::UnsupportedDevice};
  std::filesystem::path host_path;
  std::vector<std::uint8_t> bytes;
};

class Flash0HostPathRouter final {
 public:
  explicit Flash0HostPathRouter(std::filesystem::path flash0_root);

  [[nodiscard]] Flash0HostPathResult resolve_read_path(
      std::string_view guest_path) const;
  [[nodiscard]] Flash0HostReadResult read_file(
      std::string_view guest_path) const;

 private:
  std::filesystem::path flash0_root_;
};

}  // namespace psprecomp::runtime
