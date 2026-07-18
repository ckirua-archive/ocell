/// Thin bridge: `ocell::nano_time()` → process-wide `::NanoTime()` in this TU.
/// Keeps the `inline Timer` singleton from `timer.h` inside `libocell` only.

#include <ocell/ocell.hpp>
#include <ocell/timer.h>

namespace ocell {

uint64_t nano_time() { return ::NanoTime(); }

}  // namespace ocell
