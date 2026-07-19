#pragma once

#include <cstdint>

/// @file mono.hpp
/// Public monotonic clock API for the `time` domain.

namespace ocell::time {

/// @brief Nanosecond timestamp from the process-wide timer in `libocell`.
///
/// TSC-calibrated on x86/x64 when available; otherwise (or with
/// `OCELL_TIME_FORCE_PORTABLE` / `OCELL_FORCE_PORTABLE_TIMER`) a monotonic
/// `std::chrono::high_resolution_clock` path with no background thread.
///
/// Values are suitable for measuring intervals. They are not guaranteed to
/// match wall-clock Unix epoch time after calibration adjustments.
///
/// @return Monotonic nanoseconds (strictly increasing per calling thread).
///
/// Prefer this over including `ocell/time/detail/tsc_timer.hpp` so the timer
/// singleton is not duplicated across translation units.
[[nodiscard]] std::uint64_t mono_ns() noexcept;

}  // namespace ocell::time
