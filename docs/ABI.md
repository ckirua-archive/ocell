# ABI and translation-unit policy

Rules for what may live in headers, what must live in a single `.cpp`, and how
ocell stays safe to link as a shared or static library.

Companion docs: [DESIGN.md](DESIGN.md) (product layout), [architecture.md](architecture.md)
(current timer call flow).

## Public vs detail

| Kind | Location | Stability |
|------|----------|-----------|
| Public API | `include/ocell/<domain>/*.hpp` | Documented; break only with intent |
| Internal | `include/ocell/<domain>/detail/*` | Unstable; apps must not include |
| Implementation | `src/<domain>/*.cpp` | Not part of the include surface |

Applications include only public headers (today: `<ocell/time/mono.hpp>`).
They must **not** include `ocell/time/detail/tsc_timer.hpp`.
`<ocell/timer.h>` and `<ocell/ocell.hpp>` are compatibility shims that forward
to `mono.hpp` / `mono_ns()` — safe to include, but prefer the domain header.

## Header vs `.cpp`

Default to **headers** for pure logic (types, traits, small inline helpers).

Force a **dedicated translation unit** when the code has:

- Process-wide singletons (`inline` globals that must exist once)
- Background threads or other hidden runtime state
- OS handles or global process state
- Symbols whose ABI you want to freeze behind a library boundary

Example — the TSC / portable timer:

- Implementation header may define `inline Timer _timer`
- Exactly **one** library TU includes that header (`src/time/mono.cpp`)
- Public API is a non-inline function exported from that library
  (`ocell::time::mono_ns()`; compatibility: `ocell::nano_time()`)

If multiple TUs include an `inline` timer singleton, each can get its own
instance and calibration thread. That is considered a bug.

## Linkage and exports

- Prefer a clear library boundary for stateful domains (`ocell::time`, later
  `ocell::os`, etc.).
- When shipping shared libraries, introduce an `OCELL_API` (or domain-scoped)
  export macro and apply it to public non-inline functions.
- Layout-sensitive types in public headers are ABI; document them in this file
  as domains stabilize.
- `detail/` types are not ABI for applications even if visible in the install
  tree — they exist so the library TU can share implementation.

## Timer-specific constraints

- Values from `mono_ns` / `nano_time` are for intervals, not Unix wall time.
- Monotonicity is guaranteed **per calling thread** (thread-local bump).
- Portable vs TSC is a **build/config** choice (`OCELL_TIME_FORCE_PORTABLE`,
  with deprecated alias `OCELL_FORCE_PORTABLE_TIMER`), not a public type explosion.
- Destruction of the process-wide timer joins the calibration thread (TSC path).
  Do not create additional timer singletons in application TUs.

## Versioning

- Surface a public `ocell::version` (or macros in `version.hpp`) when the
  multi-domain layout lands.
- Component targets may evolve independently; the meta target `ocell::ocell`
  should remain a curated default set, not “everything.”

## Checklist for new code

1. Does this need process-wide state or a worker thread? → `.cpp` in `src/<domain>/`.
2. Would an app ever need this type? → public header; otherwise `detail/`.
3. Does it depend only downward on the [DESIGN.md](DESIGN.md) DAG?
4. Can a consumer link just this component without pulling unrelated domains?
