#pragma once

/// @file queue_status.hpp
/// Status codes for concurrent queue operations (P0260-aligned naming).

namespace ocell::sync {

/// Outcome of a non-blocking concurrent-queue operation.
/// Mirrors `std::conqueue_status` from [P0260](https://wg21.link/P0260).
enum class queue_status {
  success = 0,
  empty = 1,
  full = 2,
  closed = 3,
  busy = 4,        ///< would wait on internal synchronization
  busy_async = 5,  ///< reserved; async senders not provided yet
};

}  // namespace ocell::sync
