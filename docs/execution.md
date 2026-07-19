# `std::execution` and ocell

Should ocell adopt C++26 [`std::execution`](https://en.cppreference.com/w/cpp/execution) (senders / receivers)?

**Short answer:** useful later for **control-plane composition**, not for the hot path.
Do not put `std::execution` under `ocell::time`, SPMC, or SPSC today.

## What it buys

`std::execution` is a composable async continuum: “when this completes, run that,”
with schedulers, cancellation, and structured concurrency. WG21 concurrent queues
([P0260](https://wg21.link/P0260)) design `async_push` / `async_pop` to return
**senders** so a queue can participate in that world.

For ocell that would mainly help **`bounded_queue`**:

- Compose `async_pop | then(handle) | …` without a hand-rolled thread pool
- Uniform cancellation / stop tokens with other async control work
- One vocabulary if a future control-plane reactor grows beyond work contracts

That is why [`mpmc.hpp`](../include/ocell/sync/mpmc.hpp) (`bounded_queue`) omits
`async_*` today and reserves `queue_status::busy_async`.

## Where it does not help

| Piece | Why execution is a poor fit |
|-------|-----------------------------|
| `spsc_ring` / tick-to-trade | Tight poll loop, not sender machinery |
| `spmc_byte_queue` fan-out | Producer must never wait; readers may lap — not “await pop” |
| `mono_ns` / TSC scopes | Orthogonal |
| Gross-style shm broadcast | Byte log + cursors, not a completion graph |

On the hot path, senders usually add abstraction, allocation risk, and opaque call
chains that are hard to reason about under latency SLOs. Polling `try_*`, work
contracts, and pinned cores already match that shape.

## Recommendation

1. **Keep** blocking + `try_*` on `bounded_queue` as the real API.
2. **Defer** `async_push` / `async_pop` until there is a concrete need to compose
   control-plane pipelines (reconnect, risk alerts, config reload) with a standard
   scheduler.
3. **Do not** wrap SPMC / SPSC in senders.
4. If execution is adopted later, treat it as an **optional adapter** on top of
   `bounded_queue`, not a rewrite of `sync`.

## Summary

Real advantage for **portable async composition** on the slow / control side;
little or no advantage for the low-latency queues — and downside if forced onto them.

See also: [cppcon-concurrent-queues.md](third_party/cppcon-concurrent-queues.md),
[DESIGN.md](DESIGN.md).
