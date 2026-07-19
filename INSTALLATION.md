# Installing ocell

ocell is built with **CMake** and installs a **shared library** (`libocell`), **headers** under `include/ocell/`, and a **CMake export** (`ocellTargets.cmake`). You need a **C++26-capable** toolchain (for example **GCC 14+**, **Clang 17+**, or a recent **MSVC** with `/std:c++26` or `/std:c++latest`).

For what the library does and how the timer works, see the [README](README.md) and [architecture overview](docs/architecture.md). For the planned multi-domain foundation layout, see [DESIGN.md](docs/DESIGN.md) and [ABI.md](docs/ABI.md).

## 1. Configure and build

From the repository root:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

## 2. Install

### Default prefix (`/usr/local` on most Linux systems)

```bash
sudo cmake --install build
```

### Custom prefix (e.g. user directory, no `sudo`)

```bash
cmake --install build --prefix "$HOME/.local"
```

### What gets installed

Typical layout when the install prefix is `/usr/local`:

| Component        | Location                                      |
|------------------|-----------------------------------------------|
| Shared library   | `lib/libocell.so`                             |
| Headers          | `include/ocell/` (`time/mono.hpp`, …)         |
| CMake export     | `lib/cmake/ocell/ocellTargets.cmake`          |

Exact paths follow **GNUInstallDirs** (e.g. `lib64` on some distributions).

## 3. Using ocell from another CMake project

The install provides **`ocellTargets.cmake`** (imported targets **`ocell::time`**,
optional **`ocell::exec`**, and curated default **`ocell::ocell`**). There is not
yet a full **`find_package(ocell)`** config package, so use one of the following
patterns.

### A) Installed tree: `CMAKE_PREFIX_PATH` + include the export

```cmake
list(APPEND CMAKE_PREFIX_PATH "/usr/local")  # or $ENV{HOME}/.local, etc.

include("${CMAKE_PREFIX_PATH}/lib/cmake/ocell/ocellTargets.cmake")
target_link_libraries(your_target PRIVATE ocell::time)   # clock
target_link_libraries(your_target PRIVATE ocell::exec)   # work contracts (headers)
```

Adjust `CMAKE_PREFIX_PATH` and the `include(...)` path if you used a different prefix or `lib64`.

### B) In-tree / development: `add_subdirectory`

```cmake
add_subdirectory(/path/to/ocell ocell_build)
target_link_libraries(your_target PRIVATE ocell::time)  # or ocell / ocell::ocell
target_link_libraries(your_target PRIVATE ocell::exec)  # optional
```
## 4. Runtime (Linux)

If `libocell.so` is not on the dynamic linker’s default search path, set **`LD_LIBRARY_PATH`** (or install under a standard location such as `/usr/local/lib` and run `ldconfig` where appropriate):

```bash
export LD_LIBRARY_PATH="/usr/local/lib:$LD_LIBRARY_PATH"
```

Alternatively, set **RPATH** when linking your application so the loader finds the library without environment variables.

## 5. Optional CMake options

Configure-time options are passed on the **first** `cmake -S . -B build` invocation (or re-run CMake after changing them).

| Option                         | Effect |
|--------------------------------|--------|
| `OCELL_TIME_FORCE_PORTABLE`    | When **`ON`**, uses a **`std::chrono::high_resolution_clock`**-based `mono_ns()` on all platforms (no TSC calibration background thread). Useful for CI, some VMs, or when you want to avoid TSC-specific behavior on x86. |
| `OCELL_FORCE_PORTABLE_TIMER`   | Deprecated alias for `OCELL_TIME_FORCE_PORTABLE`. |
| `OCELL_BUILD_TESTS`            | Build `ocell_exec_test_scheduler` (and future tests). |
| `OCELL_BUILD_EXAMPLES`         | Build example binaries (e.g. `ocell_exec_example_basic`). |

Example:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DOCELL_TIME_FORCE_PORTABLE=ON
cmake --build build -j
cmake --install build --prefix "$HOME/.local"
```
## Toolchain notes

If configuration fails with a message that **no C++26 mode** was found, upgrade the compiler or point CMake at a newer toolchain, for example:

```bash
cmake -S . -B build -DCMAKE_CXX_COMPILER=g++-14
```
