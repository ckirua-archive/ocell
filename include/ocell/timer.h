#pragma once

/// @file timer.h
/// Compatibility shim for the historical `#include <ocell/timer.h>` path.
/// Prefer `<ocell/time/mono.hpp>` and `ocell::time::mono_ns()`.
///
/// Forwards to the public clock API only — does **not** include
/// `time/detail/tsc_timer.hpp` (that would duplicate the process-wide timer).

#include <ocell/time/mono.hpp>
