# ocell

C/C++ foundation kit:

- **`time`** — high-resolution monotonic clock (`ocell::time::mono_ns()`)
- **`exec`** (opt-in) — lock-free work contracts + signal-tree / linear schedulers
- **`sync`** (opt-in) — concurrent queues: P0260 `bounded_queue` + SPMC byte fan-out

On x86/x64 the clock uses a TSC-calibrated timer (background calibration thread).
Elsewhere — or when built with `OCELL_TIME_FORCE_PORTABLE=ON` — it falls back
to `std::chrono::high_resolution_clock` with no background thread.

Requires a **C++26** toolchain (GCC 14+, Clang 17+, or recent MSVC with
`/std:c++26` / `/std:c++latest`).

## Quick start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

```cpp
#include <ocell/time/mono.hpp>
#include <cstdio>

int main() {
    const std::uint64_t t0 = ocell::time::mono_ns();
    // ... work ...
    const std::uint64_t t1 = ocell::time::mono_ns();
    std::printf("elapsed_ns=%llu\n",
                static_cast<unsigned long long>(t1 - t0));
}
```

Link against `ocell::time` or the curated default `ocell::ocell` (same library
today). Prefer `#include <ocell/time/mono.hpp>` — do **not** include
`ocell/time/detail/tsc_timer.hpp`, or each translation unit can get its own
timer singleton.

Compatibility: `#include <ocell/ocell.hpp>` (`ocell::nano_time()`) and
`#include <ocell/timer.h>` both forward to `mono_ns()` / `mono.hpp`.

```bash
cmake -S . -B build -DOCELL_BUILD_EXAMPLES=ON
cmake --build build -j
./build/ocell_time_example_basic
```

### Work contracts (`exec`)

Header-only; link `ocell::exec` (not part of the default `ocell::ocell` set):

```cpp
#include <ocell/exec/exec.hpp>
// ocell::exec::work_contract, signal_tree, schedule_slot, execute_next_contract, …
```

```bash
cmake -S . -B build -DOCELL_BUILD_TESTS=ON -DOCELL_BUILD_EXAMPLES=ON
cmake --build build -j
./build/ocell_exec_test_scheduler
./build/ocell_exec_example_basic
```

### Concurrent queues (`sync`)

Header-only; link `ocell::sync` (opt-in, not in the default `ocell::ocell` set):

```cpp
#include <ocell/sync/sync.hpp>   // or mpmc.hpp / spmc.hpp / spsc.hpp
// ocell::sync::bounded_queue<T>, ocell::sync::queue_status
// ocell::sync::spmc_byte_queue<Capacity>, ocell::sync::spmc_errc
// ocell::sync::spsc_ring<T, Capacity>, ocell::sync::spmc_shm_block<Capacity>
```

```bash
cmake -S . -B build -DOCELL_BUILD_TESTS=ON -DOCELL_BUILD_EXAMPLES=ON -DOCELL_BUILD_BENCHES=ON
cmake --build build -j
./build/ocell_sync_test_bounded_queue
./build/ocell_sync_test_spmc_byte_queue
./build/ocell_sync_test_spsc_ring
./build/ocell_sync_test_spmc_shm
./build/ocell_sync_example_basic
./build/ocell_sync_example_fanout
./build/ocell_sync_bench_bounded_queue
./build/ocell_sync_bench_spmc_byte_queue
```

## Docs

| Doc | Contents |
|-----|----------|
| [INSTALLATION.md](INSTALLATION.md) | Build, install, consumer CMake, `LD_LIBRARY_PATH`, portable-timer options |
| [docs/DESIGN.md](docs/DESIGN.md) | Foundation north star: layout, DAG, components, growth order |
| [docs/ABI.md](docs/ABI.md) | Public vs `detail/`, header vs `.cpp`, singleton / export policy |
| [docs/execution.md](docs/execution.md) | When (not) to use C++26 `std::execution` with ocell |
| [docs/architecture.md](docs/architecture.md) | Timer call flow, TSC vs portable paths, calibration thread |
| [docs/third_party/cppcon-work-contracts.md](docs/third_party/cppcon-work-contracts.md) | Provenance of `ocell::exec` |
| [docs/third_party/cppcon-concurrent-queues.md](docs/third_party/cppcon-concurrent-queues.md) | Provenance of `bounded_queue` (P0260 / CppCon 2025) |
| [docs/research/cppcon2024-nanoseconds-matter.md](docs/research/cppcon2024-nanoseconds-matter.md) | Gross CppCon 2024 notes + `spmc_byte_queue` |

## Platforms

| Condition | Behavior |
|-----------|----------|
| x86 / x64, default build | TSC + continuous calibration |
| Non-x86, or `OCELL_TIME_FORCE_PORTABLE=ON` | Chrono-based path, no calibration thread |

`OCELL_FORCE_PORTABLE_TIMER` remains accepted as a deprecated alias of
`OCELL_TIME_FORCE_PORTABLE`.

## Credits

TSC timer adapted from [ctimer](https://github.com/ckirua/ctimer) (MIT), based on [this implementation](https://x.com/frothybeverage/status/1831687630318133699).

`exec` adapted from [cppcon-work-contracts](https://github.com/ckirua-archive/cppcon-work-contracts) (BSD-3-Clause), structures from CppCon — “The C++ Execution Model” (Mike Maniscalco).

`sync::bounded_queue` API shaped after [P0260](https://wg21.link/P0260), as covered in CppCon 2025 — [Interesting Upcoming Low-Latency, Concurrency, and Parallelism Features](https://www.youtube.com/watch?v=M1pqI1B9Zjs).

`sync::spmc_byte_queue` dual-counter fan-out inspired by CppCon 2024 — [When Nanoseconds Matter](https://www.youtube.com/watch?v=sX2nF1fW7kI) (David Gross).

## License

BSD 3-Clause — see [LICENSE](LICENSE).
