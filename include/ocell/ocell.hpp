#pragma once

#include <cstdint>

/// @file ocell.hpp
/// Public ocell API. Prefer this header over `ocell/timer.h` in application code.

namespace ocell {

/// @brief Nanosecond timestamp from the process-wide timer in `libocell`.
///
/// TSC-calibrated on x86/x64 when available; otherwise (or with
/// `OCELL_FORCE_PORTABLE_TIMER`) a monotonic `std::chrono::high_resolution_clock`
/// path with no background thread.
///
/// Values are suitable for measuring intervals. They are not guaranteed to match
/// wall-clock Unix epoch time after calibration adjustments.
///
/// @return Monotonic nanoseconds (strictly increasing per calling thread).
///
/// Prefer this over including `ocell/timer.h` so the timer singleton is not
/// duplicated across translation units.
uint64_t nano_time();

}  // namespace ocell
