#pragma once

/// @file ocell.hpp
/// Compatibility shim. Prefer `#include <ocell/time/mono.hpp>` and
/// `ocell::time::mono_ns()`.

#include <ocell/time/mono.hpp>

namespace ocell {

/// @brief Compatibility alias for `ocell::time::mono_ns()`.
[[nodiscard]] std::uint64_t nano_time() noexcept;

}  // namespace ocell
