#pragma once

/// @file spmc_byte_queue.hpp
/// Single-producer, multi-consumer **broadcast** byte queue (fan-out).
///
/// Inspired by the dual-counter shared-memory queue in
/// David Gross, CppCon 2024 — “When Nanoseconds Matter”
/// (https://www.youtube.com/watch?v=sX2nF1fW7kI).
///
/// Layout / protocol:
/// - `reserved`  — producer claim frontier (bytes reserved for in-flight writes)
/// - `committed` — producer publish frontier (bytes safe to read)
/// - Both atomics live on separate cache lines; **only the producer stores them**
/// - Each consumer keeps a private cursor; slow consumers may be lapped (`overrun`)
/// - Messages: `uint32_t` little-endian size + payload, padded to 8 bytes
///
/// Hot API tip from the talk: prefer writing **into** the ring (claim/publish)
/// over serialize-to-temp-buffer-then-copy when building large messages.

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace ocell::sync {

inline constexpr std::size_t k_cache_line = 64;

[[nodiscard]] inline constexpr bool is_pow2(std::size_t n) noexcept {
  return n != 0 && (n & (n - 1)) == 0;
}

[[nodiscard]] inline constexpr std::uint64_t align_up_8(std::uint64_t n) noexcept {
  return (n + 7u) & ~std::uint64_t{7};
}

[[nodiscard]] inline constexpr std::uint64_t message_stride(std::uint32_t payload_size) noexcept {
  return align_up_8(sizeof(std::uint32_t) + static_cast<std::uint64_t>(payload_size));
}

enum class queue_errc : int {
  ok = 0,
  empty = 1,
  overrun = 2,
  truncated = 3,
  full = 4,
  invalid = 5,
};

template <std::size_t Capacity>
  requires(is_pow2(Capacity) && Capacity >= 64)
class alignas(k_cache_line) spmc_byte_queue {
public:
  static constexpr std::size_t capacity = Capacity;
  static constexpr std::size_t mask = Capacity - 1;

  spmc_byte_queue() noexcept = default;

  spmc_byte_queue(const spmc_byte_queue&) = delete;
  spmc_byte_queue& operator=(const spmc_byte_queue&) = delete;

  [[nodiscard]] std::uint64_t committed() const noexcept {
    return committed_.load(std::memory_order_acquire);
  }
  [[nodiscard]] std::uint64_t reserved() const noexcept {
    return reserved_.load(std::memory_order_acquire);
  }

  /// Pre-advance `reserved` by at least @p bytes (8-aligned). Reduces atomic
  /// stores on the claim counter when sending many small messages (Gross bulk reserve).
  void bulk_reserve(std::uint64_t bytes) noexcept {
    bytes = align_up_8(bytes);
    if (bytes == 0) {
      return;
    }
    if (prod_pos_ + bytes <= reserved_end_) {
      return;
    }
    reserved_end_ = prod_pos_ + bytes;
    reserved_.store(reserved_end_, std::memory_order_release);
  }

  /// Copy a message into the queue. Never waits on consumers.
  [[nodiscard]] queue_errc try_write(std::span<const std::byte> payload) noexcept {
    if (payload.size() > 0xffff'fff0u) {
      return queue_errc::invalid;
    }
    const auto plen = static_cast<std::uint32_t>(payload.size());
    const std::uint64_t stride = message_stride(plen);
    if (stride > Capacity) {
      return queue_errc::full;
    }

    const std::uint64_t pos = claim(stride);
    write_message(pos, plen, payload);
    commit(pos + stride);
    return queue_errc::ok;
  }

  /// Claim @p stride bytes (must be 8-aligned, <= Capacity). Fill with `write_message`,
  /// then `commit(pos + stride)`.
  [[nodiscard]] std::uint64_t claim(std::uint64_t stride) noexcept {
    assert(stride == align_up_8(stride));
    assert(stride >= sizeof(std::uint32_t));
    assert(stride <= Capacity);

    if (prod_pos_ + stride > reserved_end_) {
      reserved_end_ = prod_pos_ + stride;
      reserved_.store(reserved_end_, std::memory_order_release);
    }
    const std::uint64_t pos = prod_pos_;
    prod_pos_ += stride;
    return pos;
  }

  void write_message(std::uint64_t pos, std::uint32_t plen,
                     std::span<const std::byte> payload) noexcept {
    assert(payload.size() == plen);
    std::byte hdr[sizeof(std::uint32_t)];
    std::memcpy(hdr, &plen, sizeof(plen));
    copy_to_ring(pos, std::span<const std::byte>(hdr, sizeof(hdr)));
    if (plen != 0) {
      copy_to_ring(pos + sizeof(std::uint32_t), payload);
    }
  }

  /// Publish all bytes up to @p abs_pos (typically claim_pos + stride).
  void commit(std::uint64_t abs_pos) noexcept {
    assert(abs_pos <= prod_pos_);
    committed_.store(abs_pos, std::memory_order_release);
  }

  class reader {
  public:
    explicit reader(spmc_byte_queue& q) noexcept
        : q_{&q}, cursor_{q.committed()}, cached_committed_{cursor_} {}

    void reset_to_tip() noexcept {
      cursor_ = q_->committed();
      cached_committed_ = cursor_;
    }

    [[nodiscard]] std::uint64_t cursor() const noexcept { return cursor_; }

    [[nodiscard]] queue_errc try_read(std::span<std::byte> out, std::uint32_t& out_size) noexcept {
      if (cursor_ >= cached_committed_) {
        cached_committed_ = q_->committed_.load(std::memory_order_acquire);
        if (cursor_ >= cached_committed_) {
          return queue_errc::empty;
        }
      }

      if (cached_committed_ - cursor_ > Capacity) {
        return queue_errc::overrun;
      }

      std::uint32_t plen = 0;
      {
        std::byte hdr[sizeof(std::uint32_t)];
        q_->copy_from_ring(cursor_, std::span<std::byte>(hdr, sizeof(hdr)));
        std::memcpy(&plen, hdr, sizeof(plen));
      }
      const std::uint64_t stride = message_stride(plen);
      if (stride > Capacity || cursor_ + stride > cached_committed_) {
        cached_committed_ = q_->committed_.load(std::memory_order_acquire);
        if (cached_committed_ - cursor_ > Capacity) {
          return queue_errc::overrun;
        }
        return queue_errc::empty;
      }

      (void)q_->reserved_.load(std::memory_order_acquire);

      if (out.size() < plen) {
        out_size = plen;
        return queue_errc::truncated;
      }
      if (plen != 0) {
        q_->copy_from_ring(cursor_ + sizeof(std::uint32_t),
                           std::span<std::byte>(out.data(), plen));
      }

      const std::uint64_t committed2 = q_->committed_.load(std::memory_order_acquire);
      if (committed2 - cursor_ > Capacity) {
        return queue_errc::overrun;
      }

      out_size = plen;
      cursor_ += stride;
      return queue_errc::ok;
    }

  private:
    spmc_byte_queue* q_ = nullptr;
    std::uint64_t cursor_ = 0;
    std::uint64_t cached_committed_ = 0;
  };

  [[nodiscard]] reader make_reader() noexcept { return reader{*this}; }

  void copy_to_ring(std::uint64_t pos, std::span<const std::byte> src) noexcept {
    auto off = static_cast<std::size_t>(pos & mask);
    const std::size_t n = src.size();
    const std::size_t first = n < (Capacity - off) ? n : (Capacity - off);
    std::memcpy(storage_ + off, src.data(), first);
    if (first < n) {
      std::memcpy(storage_, src.data() + first, n - first);
    }
  }

  void copy_from_ring(std::uint64_t pos, std::span<std::byte> dst) const noexcept {
    auto off = static_cast<std::size_t>(pos & mask);
    const std::size_t n = dst.size();
    const std::size_t first = n < (Capacity - off) ? n : (Capacity - off);
    std::memcpy(dst.data(), storage_ + off, first);
    if (first < n) {
      std::memcpy(dst.data() + first, storage_, n - first);
    }
  }

private:
  alignas(k_cache_line) std::atomic<std::uint64_t> reserved_{0};
  alignas(k_cache_line) std::atomic<std::uint64_t> committed_{0};

  std::uint64_t prod_pos_{0};
  std::uint64_t reserved_end_{0};

  alignas(k_cache_line) std::byte storage_[Capacity]{};
};

}  // namespace ocell::sync
