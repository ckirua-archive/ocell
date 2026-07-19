/// Thin bridge: `ocell::time::mono_ns()` → process-wide `::NanoTime()` in this TU.
/// Keeps the `inline Timer` singleton from `tsc_timer.hpp` inside `libocell` only.

#include <ocell/time/mono.hpp>
#include <ocell/time/detail/tsc_timer.hpp>

namespace ocell::time {

std::uint64_t mono_ns() noexcept { return ::NanoTime(); }

}  // namespace ocell::time

namespace ocell {

std::uint64_t nano_time() noexcept { return time::mono_ns(); }

}  // namespace ocell
