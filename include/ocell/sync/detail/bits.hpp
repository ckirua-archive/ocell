#pragma once

/// @file bits.hpp
/// Small bit / alignment helpers for sync rings (internal).

#include <cstddef>
#include <cstdint>

namespace ocell::sync::detail {

[[nodiscard]] inline constexpr bool is_pow2(std::size_t n) noexcept {
  return n != 0 && (n & (n - 1)) == 0;
}

[[nodiscard]] inline constexpr std::uint64_t align_up_8(std::uint64_t n) noexcept {
  return (n + 7u) & ~std::uint64_t{7};
}

}  // namespace ocell::sync::detail
