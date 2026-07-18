# ocell

C/C++ development kit for **high-resolution nanosecond timestamps**.

Call `ocell::nano_time()` to get a monotonic nanosecond clock. On x86/x64 it uses a TSC-calibrated timer (background calibration thread). Elsewhere — or when built with `OCELL_FORCE_PORTABLE_TIMER=ON` — it falls back to `std::chrono::high_resolution_clock` with no background thread.

Requires a **C++26** toolchain (GCC 14+, Clang 17+, or recent MSVC with `/std:c++26` / `/std:c++latest`).

## Quick start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

```cpp
#include <ocell/ocell.hpp>
#include <cstdio>

int main() {
    const uint64_t t0 = ocell::nano_time();
    // ... work ...
    const uint64_t t1 = ocell::nano_time();
    std::printf("elapsed_ns=%llu\n",
                static_cast<unsigned long long>(t1 - t0));
}
```

Link against the shared library (`ocell` / `ocell::ocell`). Prefer `#include <ocell/ocell.hpp>` in application code — do **not** include `ocell/timer.h` yourself, or each translation unit can get its own timer singleton.

## Docs

| Doc | Contents |
|-----|----------|
| [INSTALLATION.md](INSTALLATION.md) | Build, install, consumer CMake, `LD_LIBRARY_PATH`, `OCELL_FORCE_PORTABLE_TIMER` |
| [docs/architecture.md](docs/architecture.md) | Call flow, TSC vs portable paths, calibration thread |

## Platforms

| Condition | Behavior |
|-----------|----------|
| x86 / x64, default build | TSC + continuous calibration |
| Non-x86, or `OCELL_FORCE_PORTABLE_TIMER=ON` | Chrono-based `NanoTime()`, no calibration thread |

## Credits

TSC timer adapted from [ctimer](https://github.com/ckirua/ctimer) (MIT), based on [this implementation](https://x.com/frothybeverage/status/1831687630318133699).

## License

BSD 3-Clause — see [LICENSE](LICENSE).
