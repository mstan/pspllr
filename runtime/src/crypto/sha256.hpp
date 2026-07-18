#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::crypto {

struct Sha256Digest final {
  std::array<std::uint8_t, 32> bytes{};

  [[nodiscard]] std::string lower_hex() const;
};

[[nodiscard]] bool operator==(const Sha256Digest& left,
                              const Sha256Digest& right) noexcept;
[[nodiscard]] bool operator!=(const Sha256Digest& left,
                              const Sha256Digest& right) noexcept;

class Sha256 final {
 public:
  Sha256() noexcept;

  void update(const std::uint8_t* bytes, std::size_t size);
  void update(const std::vector<std::uint8_t>& bytes);
  [[nodiscard]] Sha256Digest finish() const;

 private:
  void transform(const std::uint8_t* block) noexcept;

  std::array<std::uint32_t, 8> state_{};
  std::array<std::uint8_t, 64> pending_{};
  std::uint64_t byte_count_{};
  std::size_t pending_size_{};
};

[[nodiscard]] Sha256Digest sha256(const std::uint8_t* bytes,
                                  std::size_t size);
[[nodiscard]] Sha256Digest sha256(const std::vector<std::uint8_t>& bytes);

}  // namespace psprecomp::crypto
