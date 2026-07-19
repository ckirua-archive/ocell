#pragma once

/// @file timer.h
/// Compatibility shim. Do not include from application code — use
/// `<ocell/time/mono.hpp>` instead. This header exists only so the detail
/// timer remains reachable under the historical path.

#include <ocell/time/detail/tsc_timer.hpp>
