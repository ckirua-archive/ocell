#pragma once

#include <cstdint>

namespace ocell {

/// Nanosecond timestamp: TSC-calibrated on x86/x64 when available, otherwise a
/// monotonic `std::chrono::high_resolution_clock` path (no background thread).
/// Prefer this over including `ocell/timer.h` in application code so the timer
/// singleton is not duplicated across translation units.
uint64_t nano_time();

}  // namespace ocell
