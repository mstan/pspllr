#include "firmware_asset_path.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <string>

namespace psprecomp::runtime {
namespace {

std::string to_slash_path(const std::string_view path) {
  std::string normalized(path);
  std::replace(normalized.begin(), normalized.end(), '\\', '/');
  return normalized;
}

bool starts_with_ascii_ci(const std::string_view text,
                          const std::string_view prefix) {
  if (text.size() < prefix.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < prefix.size(); ++index) {
    const auto lhs = static_cast<unsigned char>(text[index]);
    const auto rhs = static_cast<unsigned char>(prefix[index]);
    if (std::tolower(lhs) != std::tolower(rhs)) {
      return false;
    }
  }
  return true;
}

bool has_supported_flash0_prefix(const std::string_view relative_path) {
  return relative_path.rfind("vsh/resource/", 0U) == 0U ||
         relative_path.rfind("font/", 0U) == 0U;
}

bool has_unsafe_component(const std::string_view relative_path) {
  std::size_t component_start = 0U;
  while (component_start <= relative_path.size()) {
    const auto separator = relative_path.find('/', component_start);
    const auto component_end =
        separator == std::string_view::npos ? relative_path.size() : separator;
    const auto component =
        relative_path.substr(component_start, component_end - component_start);
    if (component.empty() || component == "." || component == ".." ||
        component.find(':') != std::string_view::npos) {
      return true;
    }
    if (separator == std::string_view::npos) {
      break;
    }
    component_start = separator + 1U;
  }
  return false;
}

std::filesystem::path append_relative_path(
    std::filesystem::path root, const std::string_view relative_path) {
  std::size_t component_start = 0U;
  while (component_start < relative_path.size()) {
    const auto separator = relative_path.find('/', component_start);
    const auto component_end =
        separator == std::string_view::npos ? relative_path.size() : separator;
    root /= std::string(relative_path.substr(
        component_start, component_end - component_start));
    if (separator == std::string_view::npos) {
      break;
    }
    component_start = separator + 1U;
  }
  return root;
}

}  // namespace

Flash0HostPathRouter::Flash0HostPathRouter(std::filesystem::path flash0_root)
    : flash0_root_(std::move(flash0_root)) {}

Flash0HostPathResult Flash0HostPathRouter::resolve_read_path(
    const std::string_view guest_path) const {
  if (flash0_root_.empty()) {
    return {Flash0HostPathStatus::EmptyHostRoot, {}};
  }

  auto normalized = to_slash_path(guest_path);
  if (!starts_with_ascii_ci(normalized, "flash0:/")) {
    return {Flash0HostPathStatus::UnsupportedDevice, {}};
  }

  const std::string_view relative_path(normalized.data() + 8U,
                                       normalized.size() - 8U);
  if (!has_supported_flash0_prefix(relative_path)) {
    return {Flash0HostPathStatus::UnsupportedFlash0Path, {}};
  }
  if (has_unsafe_component(relative_path)) {
    return {Flash0HostPathStatus::PathTraversal, {}};
  }

  return {Flash0HostPathStatus::Ok,
          append_relative_path(flash0_root_, relative_path)};
}

Flash0HostReadResult Flash0HostPathRouter::read_file(
    const std::string_view guest_path) const {
  const auto resolved = resolve_read_path(guest_path);
  if (resolved.status != Flash0HostPathStatus::Ok) {
    return {resolved.status, resolved.host_path, {}};
  }

  std::ifstream input(resolved.host_path, std::ios::binary);
  if (!input) {
    return {Flash0HostPathStatus::MissingHostFile, resolved.host_path, {}};
  }
  return {Flash0HostPathStatus::Ok,
          resolved.host_path,
          {std::istreambuf_iterator<char>(input),
           std::istreambuf_iterator<char>()}};
}

}  // namespace psprecomp::runtime
