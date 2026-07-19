#pragma once

/// @file spsc.hpp
/// Single-producer / single-consumer typed ring (hot-path thread pairs).
///
/// Prefer `#include <ocell/sync/sync.hpp>` for the whole sync domain, or this
/// leaf for SPSC only.
///
/// Contents: `spsc_ring<T, N>`.
/// Verb style: `try_push` / `try_pop` (typed, non-blocking).

#include <ocell/sync/detail/bits.hpp>
#include <ocell/sync/detail/cache_line.hpp>
#include <ocell/sync/detail/storage_slot.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>

namespace ocell::sync {

/// Lock-free typed SPSC ring. Wait-free on the uncontended push/pop path.
/// Not a broadcast queue (`spmc_byte_queue`) and not a blocking MPMC
/// (`bounded_queue`).
template <class T, std::size_t Capacity>
  requires(detail::is_pow2(Capacity) && Capacity >= 2 && std::is_nothrow_move_constructible_v<T>)
class alignas(detail::k_cache_line) spsc_ring {
public:
  using value_type = T;
  static constexpr std::size_t capacity = Capacity;
  static constexpr std::size_t mask = Capacity - 1;

  spsc_ring() noexcept = default;

  spsc_ring(const spsc_ring&) = delete;
  spsc_ring& operator=(const spsc_ring&) = delete;
  spsc_ring(spsc_ring&&) = delete;
  spsc_ring& operator=(spsc_ring&&) = delete;

  [[nodiscard]] bool empty() const noexcept {
    return head_.load(std::memory_order_acquire) == tail_.load(std::memory_order_acquire);
  }

  [[nodiscard]] bool full() const noexcept {
    return tail_.load(std::memory_order_acquire) - head_.load(std::memory_order_acquire) >=
           Capacity;
  }

  [[nodiscard]] std::size_t size() const noexcept {
    return static_cast<std::size_t>(tail_.load(std::memory_order_acquire) -
                                    head_.load(std::memory_order_acquire));
  }

  /// Producer only. Returns false if the ring is full.
  [[nodiscard]] bool try_push(const T& value) { return try_emplace(value); }

  [[nodiscard]] bool try_push(T&& value) { return try_emplace(std::move(value)); }

  template <class... Args>
  [[nodiscard]] bool try_emplace(Args&&... args) {
    const std::uint64_t t = tail_.load(std::memory_order_relaxed);
    if (t - head_.load(std::memory_order_acquire) >= Capacity) {
      return false;
    }
    detail::construct(slots_[static_cast<std::size_t>(t & mask)], std::forward<Args>(args)...);
    tail_.store(t + 1, std::memory_order_release);
    return true;
  }

  /// Consumer only. Returns nullopt if empty.
  [[nodiscard]] std::optional<T> try_pop() {
    const std::uint64_t h = head_.load(std::memory_order_relaxed);
    if (h == tail_.load(std::memory_order_acquire)) {
      return std::nullopt;
    }
    auto& slot = slots_[static_cast<std::size_t>(h & mask)];
    T value = std::move(*detail::ptr(slot));
    detail::destroy(slot);
    head_.store(h + 1, std::memory_order_release);
    return value;
  }

private:
  using slot = detail::storage_slot<T>;

  alignas(detail::k_cache_line) std::atomic<std::uint64_t> head_{0};  // consumer cursor
  alignas(detail::k_cache_line) std::atomic<std::uint64_t> tail_{0};  // producer cursor

  alignas(detail::k_cache_line) slot slots_[Capacity]{};
};

}  // namespace ocell::sync
