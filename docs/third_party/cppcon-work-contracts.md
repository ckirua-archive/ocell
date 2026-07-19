# cppcon-work-contracts (vendored into `ocell::exec`)

The `exec` domain (`include/ocell/exec/`) is adapted from
[ckirua-archive/cppcon-work-contracts](https://github.com/ckirua-archive/cppcon-work-contracts)
(BSD-3-Clause), structures from CppCon — “The C++ Execution Model”
(Mike Maniscalco).

## Changes in ocell

- Namespace `lc` → `ocell::exec`
- Headers live under `#include <ocell/exec/…>`
- Scheduler header renamed to `scheduler.hpp`
- Optional CMake target `ocell::exec` (header-only INTERFACE)

Copyright notice from upstream LICENSE is retained in spirit under the same
BSD-3-Clause terms as this repository; see the upstream LICENSE for the
original copyright holder line (Kirua, 2026).
