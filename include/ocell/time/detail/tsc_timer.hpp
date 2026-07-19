/// @file tsc_timer.hpp
/// Internal high-resolution timer (`time` detail — not an application include).
///
/// Vendored from ctimer (MIT). Upstream: https://github.com/ckirua/ctimer/blob/main/include/timer.h
/// Original implementation credit: https://x.com/frothybeverage/status/1831687630318133699
///
/// TSC path on x86/x64 (MSVC, GCC, Clang). Other targets (and
/// `OCELL_TIME_FORCE_PORTABLE` / `OCELL_FORCE_PORTABLE_TIMER`) use a monotonic
/// chrono-based `NanoTime()` without a calibration thread.
///
/// Application code should call `ocell::time::mono_ns()` via
/// `<ocell/time/mono.hpp>` so this header’s `inline Timer` lives in a single
/// translation unit (`src/time/mono.cpp`).

#ifndef OCELL_TIME_DETAIL_TSC_TIMER_HPP
#define OCELL_TIME_DETAIL_TSC_TIMER_HPP

#include <cstdint>

#if (defined(OCELL_TIME_FORCE_PORTABLE) && OCELL_TIME_FORCE_PORTABLE) \
    || (defined(OCELL_FORCE_PORTABLE_TIMER) && OCELL_FORCE_PORTABLE_TIMER)
#define OCELL_TIMER_DETAIL_TSC 0
#elif defined(__x86_64__) || defined(__amd64__) || defined(_M_X64) || defined(_M_AMD64) \
    || defined(__i386__) || defined(_M_IX86)
#define OCELL_TIMER_DETAIL_TSC 1
#else
#define OCELL_TIMER_DETAIL_TSC 0
#endif

#if OCELL_TIMER_DETAIL_TSC

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif

using namespace std;

constexpr size_t cache_alignment = 64;

/// TSC-calibrated nanosecond clock with a background calibration thread.
class Timer {
    /// Active calibration snapshot: wall offset, TSC offset, and ns-per-cycle scale.
    struct alignas(cache_alignment) time_param_set {
        uint64_t offset_time, offset_cycles;
        double ns_per_clock;
        uint64_t version;
    };

    /// Paired TSC sample and wall-clock nanoseconds from one calibration probe.
    struct alignas(cache_alignment) measurement {
        uint64_t cycles;
        uint64_t time;
    };

    // Note: shm_shm appears to be a shared memory class - simplified here
    // shm_shm("custom_clock", 4 * cache_alignment, false);

    /// Double-buffered params plus last measurement; shared with the calibration thread.
    struct _data {
        time_param_set params[2];
        alignas(cache_alignment) uint64_t param_index;
        measurement prev_measurement;
        bool params_being_updated;
    };

    _data* data;
    thread tj;
    atomic<bool> alive = true;

    /// Wall-clock nanoseconds via `high_resolution_clock` (calibration reference).
    static uint64_t _NanoTime() {
        auto now = chrono::high_resolution_clock::now();
        return chrono::duration_cast<chrono::nanoseconds>(now.time_since_epoch()).count();
    }

    /// Best-of-`n` paired `__rdtsc` / wall sample with the smallest TSC gap.
    measurement get_measurement(int n = 100) {
        uint64_t min_offset = 10000000000ULL, cprev = __rdtsc();
        uint64_t c1 = 0, c2 = 0, T = 0;

        for (int i = 0; i < n; ++i) {
            uint64_t _T = _NanoTime();
            uint64_t c = __rdtsc();
            if (c - cprev < min_offset) {
                min_offset = c - cprev;
                c1 = cprev;
                c2 = c;
                T = _T;
            }
            cprev = c;
        }
        return {c1 + (c2 - c1) / 2UL, T};
    }

    /// Sleep, then rewrite the inactive parameter set and flip `param_index`.
    /// @return false if another updater holds `params_being_updated`.
    bool update_params(uint64_t sleep_interval_ms = 200, double delta_factor = 0.5) {
        this_thread::sleep_for(chrono::milliseconds(sleep_interval_ms));
        atomic_ref<bool> pbu(data->params_being_updated);
        if (bool f = false; !pbu.compare_exchange_strong(f, true, memory_order_relaxed))
            return false;

        uint64_t index = (atomic_ref<uint64_t>(data->param_index).load(memory_order_relaxed) + 1ULL) % 2UL;

        // shm.acquire();
        auto m2 = get_measurement();
        auto NT = NanoTime(m2.cycles);
        auto delta = (int64_t)(m2.time - (int64_t)NT);
        // Clamp delta to prevent extreme calibration adjustments
        delta = min(max(delta, -20000L), 20000L);
        double new_ns_per_clock =
            (m2.time - data->prev_measurement.time + delta_factor * delta)
            / (double)(m2.cycles - data->prev_measurement.cycles);

        uint64_t cyc2 = __rdtsc();

        uint64_t new_offset_time = _NanoTime();
        auto& param = data->params[index];
        param.offset_time = new_offset_time;
        param.offset_cycles = cyc2;
        param.ns_per_clock = new_ns_per_clock;
        data->prev_measurement = m2;
        data->params_being_updated = false;
        atomic_ref<uint64_t>(data->param_index).store(index, memory_order_release);
        // shm.publish();
        return true;
    }

public:
    /// Convert TSC @p cycles to nanoseconds using the active calibration params.
    /// @param cycles TSC reading (defaults to `__rdtsc()`).
    /// @return Strictly increasing nanoseconds for this thread.
    inline uint64_t NanoTime(uint64_t cycles = __rdtsc()) {
        thread_local uint64_t prev_time = 0;
        uint64_t index = atomic_ref<uint64_t>(data->param_index).load(memory_order_acquire);
        auto& p = data->params[index];
        prev_time = max(prev_time + 1UL,
            (uint64_t)((max(cycles, p.offset_cycles) - p.offset_cycles) * p.ns_per_clock) + p.offset_time);
        return prev_time;
    }

    /// Seed dual param sets and start the background calibration thread.
    Timer() {
        // Allocate data (simplified - originally from shared memory)
        data = new _data();

        auto& p = data->params[0];
        // Removed unused variable 't'

        atomic_ref<double> meh(p.ns_per_clock);

        // Initialize first parameter set
        data->prev_measurement = get_measurement();
        p.offset_time = data->prev_measurement.time;
        p.offset_cycles = data->prev_measurement.cycles;
        data->param_index = 0;
        update_params(5, 0.);
        data->params[1].offset_time = data->prev_measurement.time;

        // Start calibration thread
        tj = thread([this] {
            while (alive.load(memory_order_relaxed)) {
                if (data->prev_measurement.time > _NanoTime() - 10000000000ULL) {
                    this_thread::sleep_for(chrono::milliseconds(100));
                } else {
                    while (alive.load(memory_order_relaxed) && update_params()) {}
                }
            }
        });
    }

    /// Stop calibration, join the worker, and free `_data`.
    ~Timer() {
        alive.store(false, memory_order_relaxed);
        if (tj.joinable())
            tj.join();
        delete data;
    }
};

/// Process-wide timer instance (one per TU that includes this header — keep it in `src/time/mono.cpp`).
inline Timer _timer;

/// @brief Nanoseconds from the process-wide TSC `Timer`.
/// @return Same as `_timer.NanoTime()`.
inline uint64_t NanoTime() {
    return _timer.NanoTime();
}

#else

#include <chrono>

/// Portable nanosecond clock based on `std::chrono::high_resolution_clock` (no worker thread).
class Timer {
public:
    /// Current wall-ish nanoseconds from `high_resolution_clock`.
    static uint64_t wall_ns() {
        const auto now = std::chrono::high_resolution_clock::now();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                           now.time_since_epoch())
                                           .count());
    }

    /// Monotonic nanoseconds for this thread (bumps by 1 if the clock stalls).
    /// @param ignored Unused; kept for API parity with the TSC overload.
    uint64_t NanoTime(uint64_t = 0) {
        thread_local uint64_t prev_time = 0;
        uint64_t t = wall_ns();
        if (t <= prev_time) {
            t = prev_time + 1;
        }
        prev_time = t;
        return prev_time;
    }

    Timer() = default;
    ~Timer() = default;
};

/// Process-wide portable timer instance.
inline Timer _timer;

/// @brief Nanoseconds from the process-wide portable `Timer`.
/// @return Same as `_timer.NanoTime()`.
inline uint64_t NanoTime() {
    return _timer.NanoTime();
}

#endif  // OCELL_TIMER_DETAIL_TSC

#endif  // OCELL_TIME_DETAIL_TSC_TIMER_HPP
