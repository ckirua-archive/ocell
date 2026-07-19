# Research: CppCon 2024 — When Nanoseconds Matter (David Gross)

Video: https://www.youtube.com/watch?v=sX2nF1fW7kI  
Slides: https://github.com/CppCon/CppCon2024/blob/main/Presentations/When_Nanoseconds_Matter.pdf  
Landed in `ocell::sync` beside P0260 `bounded_queue` (see DESIGN / third_party notes).

## Transcript summary (implementable bits)

Gross argues low latency is mostly **design**, not after-the-fact optimization.
Market making is a “loser’s game”: consistently good at everything (react fast +
keep models/prices accurate).

### Order book (domain example — not vendored as ocell core)

1. `std::map` — natural, good complexity, **poor cache** (node container).
2. `std::vector` + `lower_bound` — better locality, but fat latency tails if the
   best price sits at index 0 (constant shifting).
3. **Reverse the vector** so top-of-book updates move less memory.
4. Branchless binary search helps branch misses but touches more memory.
5. For ~1k levels with top-heavy updates: **linear search** wins (narrow
   distribution, mechanical sympathy). Keep it simple.

Principles called out: avoid node containers; understand the access pattern;
leverage domain skew; simple + fast is done; mechanical sympathy.

### Shared-memory fan-out queue (building block — implemented)

On-box fan-out to many strategies: kernel bypass NIC → order book → **queues in
shared memory** (not sockets). Desired queue properties:

| Property | Choice |
|----------|--------|
| Shape | 1 producer, N consumers (broadcast, not load-balance) |
| Blocking | Producer must **not** block on a slow strategy |
| Messages | Variable-length bytes (copy data, not pointers) |
| Header | Dual `u64` atomics on separate cache lines |
| Protocol | Claim (`reserved`) → memcpy → publish (`committed`) |
| Readers | Private cursors; detect lap/overrun |

Optimizations from the talk:

1. **Bulk reserve** — advance `reserved` by ~100 KiB so you don’t touch that
   atomic every message.
2. Align payloads to **8 bytes**, not necessarily 64 (locality).
3. Readers **cache** the committed cursor until drained.
4. API: serialize **directly into** the queue (claim/publish), not
   buffer→copy→queue (~2× possible depending on serialization).

### Profiling (not implemented)

Intrusive TSC scopes into a queue; prefer Clang XRay for low-overhead function
instrumentation without recompiling to hunt the next bottleneck. Staying fast
needs continuous audits/alerts, not only dashboards.

## What we implemented in ocell

| Piece | Status |
|-------|--------|
| `ocell::sync::spmc_byte_queue` | Done — header-only, in-process ring |
| Bulk reserve + 8-byte padded messages | Done |
| Claim / write / commit (zero-copy-ish API) | Done |
| Multi-reader fan-out + overrun detection | Done |
| POSIX shared-memory mapping wrapper | Layout-only — `spmc_shm_block` prologue + queue; no mmap/`shm_open` |
| Typed SPSC ring (`spsc_ring`) | Done |
| Order-book container | Not in core (domain); principles documented |
| Kernel bypass / Solarflare / ef_vi | Out of scope for ocell |

CMake target: `ocell::sync` (INTERFACE). Still **opt-in** (not in default
`ocell::ocell`).

## Is it worth it?

**Yes — the queue is worth keeping.** For a market-making stack it matches a
real need (on-box fan-out of market data / book snapshots / signals to many
strategies without blocking the producer). It sits correctly in the DESIGN DAG
under `sync`, pairs with `ocell::time` for benches, and stays small.

**No — do not absorb the whole talk.** Order-book linear-search vectors, NIC
bypass, and XRay workflows are app/architecture concerns. Re-implement books in
the trading binary (or a future optional `ocell::market` only if you truly want
that product surface).

### Suggested next steps

1. ~~Thin `shm_spmc_byte_queue` helper (mmap + header magic/version as in the talk).~~
   Layout-only: `spmc_shm_block` / `spmc_shm_prologue` (callers own mapping).
2. ~~Optional: SPSC typed ring~~ — `ocell::sync::spsc_ring`.
3. Kernel bypass / Solarflare remain out of scope.
