#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::crypto {

struct Sha1Digest final {
  std::array<std::uint8_t, 20> bytes{};

  [[nodiscard]] std::string lower_hex() const;
};

[[nodiscard]] bool operator==(const Sha1Digest& left,
                              const Sha1Digest& right) noexcept;
[[nodiscard]] bool operator!=(const Sha1Digest& left,
                              const Sha1Digest& right) noexcept;

class Sha1 final {
 public:
  Sha1() noexcept;

  void update(const std::uint8_t* bytes, std::size_t size);
  void update(const std::vector<std::uint8_t>& bytes);
  [[nodiscard]] Sha1Digest finish() const;

 private:
  void transform(const std::uint8_t* block) noexcept;

  std::array<std::uint32_t, 5> state_{};
  std::array<std::uint8_t, 64> pending_{};
  std::uint64_t byte_count_{};
  std::size_t pending_size_{};
};

[[nodiscard]] Sha1Digest sha1(const std::uint8_t* bytes, std::size_t size);
[[nodiscard]] Sha1Digest sha1(const std::vector<std::uint8_t>& bytes);

}  // namespace psprecomp::crypto
