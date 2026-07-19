# ocell design

North-star layout and rules for growing ocell from a nanosecond clock into a
C++26 **foundation / stdlib** — libraries you call, not a framework that owns
`main` or a frame loop.

Today’s shipping surface is the timer under `time/`
(`ocell::time::mono_ns()`). This document describes the target shape for
further domains; do not scaffold empty folders ahead of real code.

For the current timer call flow, see [architecture.md](architecture.md).
For header / TU / singleton ABI constraints, see [ABI.md](ABI.md).

## Product

**ocell** is an installable C++26 foundation:

- Public contract: `#include <ocell/…>` and link `ocell::<component>`
- First public truth: fast monotonic clocks
- Everything else grows as optional components under the same brand

Out of scope for the foundation itself: GPU stacks, UI toolkits, ECS, editors,
or vendoring a dependency universe into the core build.

## Target layout

```text
ocell/
├── CMakeLists.txt
├── cmake/
│   ├── ocellConfig.cmake.in      # real find_package later
│   └── components.cmake
├── include/ocell/
│   ├── version.hpp
│   ├── config.hpp                # feature macros from CMake
│   ├── base/                     # headers only: types, assert, attrs, span/bytes, result
│   ├── time/
│   │   ├── mono.hpp              # public: ocell::time::mono_ns()
│   │   ├── clock.hpp             # later: traits / concepts
│   │   └── detail/
│   │       └── tsc_timer.hpp
│   ├── exec/                     # work contracts + schedulers (header-only)
│   │   ├── exec.hpp              # umbrella
│   │   ├── work_contract.hpp
│   │   └── scheduler.hpp
│   ├── mem/                      # later
│   ├── sync/                     # concurrent queues (header-only)
│   │   ├── sync.hpp              # umbrella
│   │   ├── queue_status.hpp      # P0260 statuses (bounded_queue)
│   │   ├── bounded_queue.hpp     # P0260-style MPMC + close
│   │   ├── spmc_byte_queue.hpp   # Gross-style SPMC broadcast bytes + spmc_errc
│   │   ├── spsc_ring.hpp         # typed SPSC ring (thread pairs)
│   │   ├── spmc_shm.hpp          # shm prologue + spmc_byte_queue block
│   │   └── detail/               # cache_line, bits (internal)
│   ├── container/                # later
│   ├── os/                       # later
│   ├── thread/                   # later
│   └── io/                       # later (buffer → file → net)
├── src/
│   └── time/
│       └── mono.cpp              # ONLY TU that includes detail/tsc_timer.hpp
├── tests/
│   └── time/
├── benches/
│   └── time/
└── docs/
    ├── DESIGN.md                 # this file
    ├── ABI.md
    └── architecture.md           # current timer internals
```

Do **not** create empty domain directories until there is real code for them.

## Non-negotiable rules

1. **`#include <ocell/…>`** — installable public tree; never “include from repo root.”
2. **`detail/` is not API** — breakable anytime; applications must not include it.
3. **`.cpp` only for state / ABI** — singletons, threads, OS glue. Pure logic stays headers.
4. **One process-wide timer** — lives only in the dedicated time translation unit
   (today: `src/ocell.cpp`; target: `src/time/mono.cpp`).
5. **Namespace = path** — `ocell::time::…`, `ocell::sync::…`. Short aliases at
   `ocell::` are optional compatibility shims, not the long-term brand.

## Dependency DAG

Only depend **downward**. Enforce this in CMake component dependencies and review.

```text
base
  ├── time
  ├── exec            # optional; work contracts / signal-tree scheduling
  ├── mem
  ├── sync            # optional; bounded_queue + spmc_byte_queue + spsc_ring
  ├── container
  └── hash          (optional)
        ↓
     os / thread
        ↓
        io
        ↓
   crypto / net     (optional, heavy)
```

`exec` and `sync` do not depend on `time` today (header-only). Keep them off the
default `ocell::ocell` meta-target so timer-only consumers stay light.
## CMake components

```text
ocell::base       # INTERFACE (headers)
ocell::time       # SHARED/STATIC — owns the timer singleton
ocell::exec       # INTERFACE — work contracts + schedulers (opt-in)
ocell::sync       # INTERFACE — concurrent queues (opt-in)
ocell::mem        # later
…
ocell::ocell      # INTERFACE meta-target: curated default set (currently time only)
```
Build options stay domain-scoped when renamed, e.g. `OCELL_TIME_FORCE_PORTABLE`
(with the current `OCELL_FORCE_PORTABLE_TIMER` kept as an alias during migration).

Prefer small link units over one fat library that always pulls every domain.

## Time API posture

Target public surface:

```cpp
namespace ocell::time {
  [[nodiscard]] std::uint64_t mono_ns() noexcept;
  // later: wall_ns(), Stopwatch, Deadline — not required on day one
}
```

Semantics (unchanged from today):

- Values are for **interval measurement**
- Strictly increasing **per calling thread**
- **Not** guaranteed to match Unix wall-clock time after calibration adjustments

### Current `time` layout (landed)

| Path | Role |
|------|------|
| `include/ocell/time/mono.hpp` | Public: `ocell::time::mono_ns()` |
| `include/ocell/time/detail/tsc_timer.hpp` | Detail timer (not an app include) |
| `src/time/mono.cpp` | Sole TU that owns the timer singleton |
| `include/ocell/ocell.hpp` | Compat: `ocell::nano_time()` |
| `include/ocell/timer.h` | Compat shim → detail header |

CMake targets: `ocell::time` (library) and `ocell::ocell` (INTERFACE default
set, currently just time). Shared object name remains `libocell`.

Optional: `ocell::exec` — header-only work contracts / schedulers. See
[third_party/cppcon-work-contracts.md](third_party/cppcon-work-contracts.md).

Optional: `ocell::sync` — `bounded_queue` (P0260) + `spmc_byte_queue` (Gross) +
`spsc_ring` + `spmc_shm_block`.
See [third_party/cppcon-concurrent-queues.md](third_party/cppcon-concurrent-queues.md)
and [research/cppcon2024-nanoseconds-matter.md](research/cppcon2024-nanoseconds-matter.md).

Build option: `OCELL_TIME_FORCE_PORTABLE` (deprecated alias:
`OCELL_FORCE_PORTABLE_TIMER`).

## Growth order

1. ~~Reshape the timer into `time/`~~ (done).
2. Add **`base`** only when the next feature needs shared types / assert / result.
3. ~~Add **`sync`** when hot paths need concurrent queues~~ (`bounded_queue` +
   `spmc_byte_queue` landed).
4. Add **`mem` / `container`** when hot paths need them.
5. Add **`os` / `thread`** when leaving pure userspace primitives.
6. Add **`io`** last among the core stack; keep crypto / net optional forever.

## Explicitly not in scope

- Flat `include/ocell/*.hpp` dump with no domains
- One library target that always links every domain
- Scaffolding vacant directories “for later”
- Treating the foundation as an application framework

## One-line summary

Installable layered C++26 foundation: `include/ocell/<domain>/…` + component
targets + strict `detail/` + `.cpp` only for state — start with `ocell::time`,
grow downward-only.
