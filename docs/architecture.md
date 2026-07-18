# Architecture

How a timestamp request moves through ocell, and why the public header matters.

## Call flow

```text
application
    │
    │  #include <ocell/ocell.hpp>
    │  ocell::nano_time()
    ▼
libocell  (src/ocell.cpp)
    │
    │  return ::NanoTime();
    ▼
include/ocell/timer.h
    │
    ├── TSC path (x86/x64, default)
    │     inline Timer _timer;          // one process-wide singleton in libocell
    │     _timer.NanoTime(__rdtsc())    // convert cycles → ns via calibrated params
    │
    └── Portable path (other arch, or OCELL_FORCE_PORTABLE_TIMER)
          high_resolution_clock → ns, thread-local monotonic bump
```

`ocell::nano_time()` is a thin wrapper so application code never includes `timer.h`. That header defines an `inline Timer _timer` — if multiple TUs include it, each can get a separate singleton and a separate calibration thread. Linking only through `libocell` keeps one timer for the process.

## TSC path

On x86/x64 (unless `OCELL_FORCE_PORTABLE_TIMER` is set):

1. **Construction** — `Timer` allocates dual parameter sets (`offset_time`, `offset_cycles`, `ns_per_clock`), seeds them from paired `__rdtsc` / wall measurements, then starts a background thread.
2. **Fast path** — `NanoTime(cycles)` reads the active parameter set (atomic index), converts TSC delta to nanoseconds, and enforces a thread-local strictly increasing sequence.
3. **Calibration** — the background thread periodically re-measures wall vs TSC, updates the inactive parameter set, then flips the active index. Extreme deltas are clamped so a bad sample cannot blow up the scale factor.
4. **Destruction** — clears `alive`, joins the thread, frees calibration state.

## Portable path

When TSC is unavailable or forced off:

- No background thread.
- `NanoTime()` uses `std::chrono::high_resolution_clock`.
- A thread-local previous value ensures consecutive calls never go backwards on that thread (bump by 1 ns if the clock stalls).

## CMake switch

`OCELL_FORCE_PORTABLE_TIMER=ON` defines `OCELL_FORCE_PORTABLE_TIMER=1` on the `ocell` target and selects the chrono path on all platforms. Useful for CI, some VMs, or packaging when you want identical timer behavior everywhere.

See [INSTALLATION.md](../INSTALLATION.md) for build and consumer wiring.
