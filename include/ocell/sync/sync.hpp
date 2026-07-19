#pragma once

/// @file sync.hpp
/// Public export for the `sync` domain — one include for all concurrent queues.
///
/// | Family header | Role | Types |
/// |---------------|------|-------|
/// | `mpmc.hpp` | competing work handoff + `close` | `bounded_queue`, `queue_status` |
/// | `spmc.hpp` | byte broadcast / fan-out (+ shm layout) | `spmc_byte_queue`, `spmc_errc`, `spmc_shm_*` |
/// | `spsc.hpp` | hot-path typed thread pair | `spsc_ring` |
///
/// Prefer this umbrella. Use a family leaf when you want a narrower include.
/// Status enums stay distinct (`queue_status` vs `spmc_errc`). See
/// `docs/third_party/cppcon-concurrent-queues.md`.

#include <ocell/sync/mpmc.hpp>
#include <ocell/sync/spmc.hpp>
#include <ocell/sync/spsc.hpp>
