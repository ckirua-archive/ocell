#pragma once

/// @file cache_line.hpp
/// Cache-line size constant for sync primitives (internal).

#include <cstddef>

namespace ocell::sync::detail {

/// Assumed destructive interference size when
/// `std::hardware_destructive_interference_size` is unavailable.
inline constexpr std::size_t k_cache_line = 64;

}  // namespace ocell::sync::detail
