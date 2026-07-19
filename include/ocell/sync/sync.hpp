#pragma once

/// @file sync.hpp
/// Umbrella for the `sync` domain (concurrent primitives).
/// Prefer including this or the specific headers below.

#include <ocell/sync/bounded_queue.hpp>
#include <ocell/sync/queue_status.hpp>
#include <ocell/sync/spmc_byte_queue.hpp>
#include <ocell/sync/spmc_shm.hpp>
#include <ocell/sync/spsc_ring.hpp>
