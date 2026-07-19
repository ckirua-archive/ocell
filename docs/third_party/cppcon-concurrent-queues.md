# Provenance: concurrent queues in `ocell::sync`

Source talk: CppCon 2025 — Paul E. McKenney, Maged Michael, Michael Wong,
“Interesting Upcoming Low-Latency, Concurrency, and Parallelism Features”
https://www.youtube.com/watch?v=M1pqI1B9Zjs

Paper: [P0260](https://wg21.link/P0260) — C++ Concurrent Queues
(latest reviewed while implementing: P0260R19).

## What the talk covers (three topics)

1. **`std::simd` (C++26)** — portable CPU data parallelism. Already in the
   language/library; ocell does not wrap it.
2. **Concurrent queues (P0260)** — concepts + one concrete `bounded_queue`
   with blocking, `try_*`, async senders, and `close()`. Progressed through
   SG1/LEWG; wording next. Likely post-C++26.
3. **Lifetime-end pointer zap** — provenance / invalid pointers breaking
   algorithms like LIFO push. Language/compiler papers (P2414 & friends);
   not a library feature ocell can ship meaningfully yet.

## What ocell implements

Public include: `#include <ocell/sync/sync.hpp>` (or family leaves
`mpmc.hpp` / `spmc.hpp` / `spsc.hpp`). Four complementary types (keep
separate — different jobs):

| Type | Family | Role | Blocking | Consumers | Status |
|------|--------|------|----------|-----------|--------|
| `bounded_queue<T>` | `mpmc` | general work handoff + shutdown | yes (`push`/`pop`) | competing (load-balance) | `queue_status` |
| `spmc_byte_queue<N>` | `spmc` | on-box fan-out / MD dissemination | never (may overrun) | independent cursors | `spmc_errc` |
| `spsc_ring<T,N>` | `spsc` | hot-path thread pair | never | one | bool / optional |
| `spmc_shm_block<N>` | `spmc` | layout-only prologue + SPMC queue | n/a | n/a | `prologue.valid()` |

Verbs stay split on purpose: typed P0260 uses `try_push` / `try_pop`; byte
fan-out uses `try_write` / `try_read`. `spsc_ring` uses typed `try_push` /
`try_pop` (non-blocking). `spmc_shm_block` is a contiguous layout helper
(magic/version prologue); it does **not** call `mmap` / `shm_open` — mapping
is caller-owned.

`spmc_errc::too_large` means the message stride exceeds ring capacity. It is
**not** P0260-style backpressure (`queue_status::full`). Do not merge the
enums.

1. **`bounded_queue<T>`** + **`queue_status`** — P0260-shaped MPMC with `close`
   (this talk / paper).
2. **`spmc_byte_queue`** + **`spmc_errc`** — Gross-style SPMC byte broadcast
   fan-out (separate talk; see `docs/research/cppcon2024-nanoseconds-matter.md`).
   Stride helper: `spmc_byte_queue<N>::message_stride`.

### `bounded_queue` surface

| Operation | Role |
|-----------|------|
| `push` / `emplace` / `pop` | Blocking; `push` returns `false` if closed |
| `try_push` / `try_emplace` / `try_pop` | Non-blocking; may return `busy` |
| `close` / `is_closed` | Once-closed, never reopened |

Intentionally omitted: `async_push` / `async_pop` (needs `std::execution`).
See [execution.md](../execution.md) for why that stays deferred for hot-path queues.

Implementation: mutex + condition variables, allocate-only-in-ctor ring,
non-movable — matching the paper’s expected first concrete type and SC
memory model choice for the initial standard queue.
