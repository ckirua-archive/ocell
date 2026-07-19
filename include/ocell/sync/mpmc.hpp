#pragma once

/// @file mpmc.hpp
/// Multi-producer / multi-consumer work handoff (P0260-shaped).
///
/// Prefer `#include <ocell/sync/sync.hpp>` for the whole sync domain, or this
/// leaf for MPMC only.
///
/// Contents: `queue_status`, `bounded_queue<T>`.
/// Verb style: `try_push` / `try_pop` (typed). Distinct from SPMC byte fan-out.

#include <ocell/sync/detail/cache_line.hpp>
#include <ocell/sync/detail/storage_slot.hpp>

#include <condition_variable>
#include <cstddef>
#include <expected>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <utility>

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

/// Fixed-capacity concurrent queue with blocking, non-blocking, and close.
///
/// API shape follows WG21 [P0260](https://wg21.link/P0260) as presented at
/// CppCon 2025 — “Interesting Upcoming Low-Latency, Concurrency, and
/// Parallelism Features” (https://www.youtube.com/watch?v=M1pqI1B9Zjs).
///
/// Differences from the proposal (intentional for ocell today):
/// - Lives in `ocell::sync`, not `std`.
/// - No `async_push` / `async_pop` senders (no `std::execution` dependency yet).
/// - `busy_async` is never returned.
/// - Mutex + condition_variable implementation (matches the paper’s expected
///   first concrete type; sequentially consistent for free).
template <class T>
class bounded_queue {
public:
  using value_type = T;

  explicit bounded_queue(std::size_t max_elems) : capacity_{max_elems} {
    if (max_elems == 0) {
      throw std::bad_alloc{};
    }
    storage_ = static_cast<slot*>(
        ::operator new[](max_elems * sizeof(slot), std::align_val_t{alignof(slot)}));
  }

  bounded_queue(const bounded_queue&) = delete;
  bounded_queue& operator=(const bounded_queue&) = delete;
  bounded_queue(bounded_queue&&) = delete;
  bounded_queue& operator=(bounded_queue&&) = delete;

  ~bounded_queue() {
    while (size_ != 0) {
      destroy_at(head_);
      head_ = next(head_);
      --size_;
    }
    ::operator delete[](storage_, capacity_ * sizeof(slot), std::align_val_t{alignof(slot)});
  }

  [[nodiscard]] bool is_closed() const noexcept {
    std::lock_guard lock{mtx_};
    return closed_;
  }

  [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }

  void close() noexcept {
    {
      std::lock_guard lock{mtx_};
      closed_ = true;
    }
    not_empty_.notify_all();
    not_full_.notify_all();
  }

  // ── blocking ─────────────────────────────────────────────────────────────

  [[nodiscard]] bool push(const T& x) { return emplace(x); }

  [[nodiscard]] bool push(T&& x) { return emplace(std::move(x)); }

  template <class... Args>
  [[nodiscard]] bool emplace(Args&&... args) {
    std::unique_lock lock{mtx_};
    not_full_.wait(lock, [&] { return closed_ || size_ < capacity_; });
    if (closed_) {
      return false;
    }
    construct_at(tail_, std::forward<Args>(args)...);
    tail_ = next(tail_);
    ++size_;
    lock.unlock();
    not_empty_.notify_one();
    return true;
  }

  [[nodiscard]] std::optional<T> pop() {
    std::unique_lock lock{mtx_};
    not_empty_.wait(lock, [&] { return closed_ || size_ != 0; });
    if (size_ == 0) {
      return std::nullopt;  // closed + empty
    }
    T value = std::move(*detail::ptr(storage_[head_]));
    destroy_at(head_);
    head_ = next(head_);
    --size_;
    lock.unlock();
    not_full_.notify_one();
    return value;
  }

  // ── non-blocking ─────────────────────────────────────────────────────────

  [[nodiscard]] queue_status try_push(const T& x) { return try_emplace(x); }

  [[nodiscard]] queue_status try_push(T&& x) { return try_emplace(std::move(x)); }

  template <class... Args>
  [[nodiscard]] queue_status try_emplace(Args&&... args) {
    std::unique_lock lock{mtx_, std::try_to_lock};
    if (!lock.owns_lock()) {
      return queue_status::busy;
    }
    if (closed_) {
      return queue_status::closed;
    }
    if (size_ == capacity_) {
      return queue_status::full;
    }
    construct_at(tail_, std::forward<Args>(args)...);
    tail_ = next(tail_);
    ++size_;
    lock.unlock();
    not_empty_.notify_one();
    return queue_status::success;
  }

  [[nodiscard]] std::expected<T, queue_status> try_pop() {
    std::unique_lock lock{mtx_, std::try_to_lock};
    if (!lock.owns_lock()) {
      return std::unexpected(queue_status::busy);
    }
    if (size_ == 0) {
      return std::unexpected(closed_ ? queue_status::closed : queue_status::empty);
    }
    T value = std::move(*detail::ptr(storage_[head_]));
    destroy_at(head_);
    head_ = next(head_);
    --size_;
    lock.unlock();
    not_full_.notify_one();
    return value;
  }

private:
  using slot = detail::storage_slot<T>;

  [[nodiscard]] std::size_t next(std::size_t i) const noexcept {
    ++i;
    return i == capacity_ ? std::size_t{0} : i;
  }

  template <class... Args>
  void construct_at(std::size_t i, Args&&... args) {
    detail::construct(storage_[i], std::forward<Args>(args)...);
  }

  void destroy_at(std::size_t i) noexcept { detail::destroy(storage_[i]); }

  const std::size_t capacity_;
  slot* storage_ = nullptr;

  // Cache-line isolate mutex, CV pair, and index/state under contention.
  // Fixed pad (not hardware_destructive_interference_size) for stable layout.
  alignas(detail::k_cache_line) mutable std::mutex mtx_;
  alignas(detail::k_cache_line) std::condition_variable not_empty_;
  alignas(detail::k_cache_line) std::condition_variable not_full_;

  alignas(detail::k_cache_line) std::size_t head_ = 0;
  std::size_t tail_ = 0;
  std::size_t size_ = 0;
  bool closed_ = false;
};

}  // namespace ocell::sync
