#pragma once

/// @file spmc.hpp
/// Single-producer / multi-consumer byte broadcast (fan-out) + shm layout.
///
/// Prefer `#include <ocell/sync/sync.hpp>` for the whole sync domain, or this
/// leaf for SPMC only.
///
/// Contents: `spmc_errc`, `spmc_byte_queue<N>`, `spmc_shm_prologue`,
/// `spmc_shm_block<N>`.
/// Verb style: `try_write` / `try_read` (bytes). Distinct from typed MPMC/SPSC.
///
/// Inspired by David Gross, CppCon 2024 — “When Nanoseconds Matter”
/// (https://www.youtube.com/watch?v=sX2nF1fW7kI).

#include <ocell/sync/detail/bits.hpp>
#include <ocell/sync/detail/cache_line.hpp>

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace ocell::sync {

/// Outcomes for `spmc_byte_queue` byte operations.
/// Distinct from P0260 `queue_status` — do not treat these as synonyms.
/// `too_large` means the message stride exceeds ring capacity (never waits
/// on consumers); it is not P0260-style backpressure `full`.
enum class spmc_errc : int {
  ok = 0,
  empty = 1,
  overrun = 2,
  truncated = 3,
  too_large = 4,
  invalid = 5,
};

/// Single-producer, multi-consumer **broadcast** byte queue.
///
/// Layout / protocol:
/// - `reserved`  — producer claim frontier (bytes reserved for in-flight writes)
/// - `committed` — producer publish frontier (bytes safe to read)
/// - Both atomics live on separate cache lines; **only the producer stores them**
/// - Each consumer keeps a private cursor; slow consumers may be lapped (`overrun`)
/// - Messages: host-endian `uint32_t` size + payload, padded to 8 bytes
///
/// Endian / process assumptions: the size prefix is native `memcpy` of
/// `uint32_t` (host endian). Safe for same-endian single-process use, or
/// same-endian shared-memory peers on one box. Not a portable wire format.
///
/// Hot API tip: prefer writing **into** the ring (claim/publish) over
/// serialize-to-temp-buffer-then-copy when building large messages.
template <std::size_t Capacity>
  requires(detail::is_pow2(Capacity) && Capacity >= 64)
class alignas(detail::k_cache_line) spmc_byte_queue {
public:
  static constexpr std::size_t capacity = Capacity;
  static constexpr std::size_t mask = Capacity - 1;

  /// Host-endian size prefix + payload, rounded up to 8 bytes.
  [[nodiscard]] static constexpr std::uint64_t message_stride(
      std::uint32_t payload_size) noexcept {
    return detail::align_up_8(sizeof(std::uint32_t) + static_cast<std::uint64_t>(payload_size));
  }

  spmc_byte_queue() noexcept = default;

  spmc_byte_queue(const spmc_byte_queue&) = delete;
  spmc_byte_queue& operator=(const spmc_byte_queue&) = delete;
  spmc_byte_queue(spmc_byte_queue&&) = delete;
  spmc_byte_queue& operator=(spmc_byte_queue&&) = delete;

  [[nodiscard]] std::uint64_t committed() const noexcept {
    return committed_.load(std::memory_order_acquire);
  }
  [[nodiscard]] std::uint64_t reserved() const noexcept {
    return reserved_.load(std::memory_order_acquire);
  }

  /// Pre-advance `reserved` by at least @p bytes (8-aligned). Reduces atomic
  /// stores on the claim counter when sending many small messages (Gross bulk reserve).
  void bulk_reserve(std::uint64_t bytes) noexcept {
    bytes = detail::align_up_8(bytes);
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
  [[nodiscard]] spmc_errc try_write(std::span<const std::byte> payload) noexcept {
    if (payload.size() > 0xffff'fff0u) {
      return spmc_errc::invalid;
    }
    const auto plen = static_cast<std::uint32_t>(payload.size());
    const std::uint64_t stride = message_stride(plen);
    if (stride > Capacity) {
      return spmc_errc::too_large;
    }

    const std::uint64_t pos = claim(stride);
    write_message(pos, plen, payload);
    commit(pos + stride);
    return spmc_errc::ok;
  }

  /// Advanced producer API (ordering contract):
  /// 1. `pos = claim(stride)` — @p stride must be 8-aligned, >= 4, <= Capacity
  /// 2. Fill `[pos, pos+stride)` via `write_message` (or equivalent ring writes)
  /// 3. `commit(pos + stride)` — publish; must not commit past `prod_pos_`
  /// Do not interleave another claim between write and commit for the same slot
  /// unless you intentionally publish in order (commits must be monotonic).
  [[nodiscard]] std::uint64_t claim(std::uint64_t stride) noexcept {
    assert(stride == detail::align_up_8(stride));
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

    [[nodiscard]] spmc_errc try_read(std::span<std::byte> out, std::uint32_t& out_size) noexcept {
      if (cursor_ >= cached_committed_) {
        cached_committed_ = q_->committed_.load(std::memory_order_acquire);
        if (cursor_ >= cached_committed_) {
          return spmc_errc::empty;
        }
      }

      if (cached_committed_ - cursor_ > Capacity) {
        return spmc_errc::overrun;
      }

      std::uint32_t plen = 0;
      {
        std::byte hdr[sizeof(std::uint32_t)];
        q_->copy_from_ring(cursor_, std::span<std::byte>(hdr, sizeof(hdr)));
        std::memcpy(&plen, hdr, sizeof(plen));
      }
      const std::uint64_t stride = spmc_byte_queue::message_stride(plen);
      if (stride > Capacity || cursor_ + stride > cached_committed_) {
        cached_committed_ = q_->committed_.load(std::memory_order_acquire);
        if (cached_committed_ - cursor_ > Capacity) {
          return spmc_errc::overrun;
        }
        return spmc_errc::empty;
      }

      if (out.size() < plen) {
        out_size = plen;
        return spmc_errc::truncated;
      }
      if (plen != 0) {
        q_->copy_from_ring(cursor_ + sizeof(std::uint32_t),
                           std::span<std::byte>(out.data(), plen));
      }

      const std::uint64_t committed2 = q_->committed_.load(std::memory_order_acquire);
      if (committed2 - cursor_ > Capacity) {
        return spmc_errc::overrun;
      }

      out_size = plen;
      cursor_ += stride;
      return spmc_errc::ok;
    }

  private:
    spmc_byte_queue* q_ = nullptr;
    std::uint64_t cursor_ = 0;
    std::uint64_t cached_committed_ = 0;
  };

  [[nodiscard]] reader make_reader() noexcept { return reader{*this}; }

private:
  void copy_to_ring(std::uint64_t pos, std::span<const std::byte> src) noexcept {
    auto off = static_cast<std::size_t>(pos & mask);
    const std::size_t n = src.size();
    if (off + n <= Capacity) {
      std::memcpy(storage_ + off, src.data(), n);
      return;
    }
    const std::size_t first = Capacity - off;
    std::memcpy(storage_ + off, src.data(), first);
    std::memcpy(storage_, src.data() + first, n - first);
  }

  void copy_from_ring(std::uint64_t pos, std::span<std::byte> dst) const noexcept {
    auto off = static_cast<std::size_t>(pos & mask);
    const std::size_t n = dst.size();
    if (off + n <= Capacity) {
      std::memcpy(dst.data(), storage_ + off, n);
      return;
    }
    const std::size_t first = Capacity - off;
    std::memcpy(dst.data(), storage_ + off, first);
    std::memcpy(dst.data() + first, storage_, n - first);
  }

  alignas(detail::k_cache_line) std::atomic<std::uint64_t> reserved_{0};
  alignas(detail::k_cache_line) std::atomic<std::uint64_t> committed_{0};

  /// Producer-only bookkeeping (no consumer loads); own cache line.
  alignas(detail::k_cache_line) std::uint64_t prod_pos_{0};
  std::uint64_t reserved_end_{0};

  alignas(detail::k_cache_line) std::byte storage_[Capacity]{};
};

/// Fixed header before an `spmc_byte_queue` in shared memory.
/// Layout-only — does not perform `mmap` / `shm_open`; callers own mapping.
struct spmc_shm_prologue {
  static constexpr std::uint32_t k_magic = 0x4f43534du;  // 'OCSM'
  static constexpr std::uint32_t k_version = 1;

  std::uint32_t magic = k_magic;
  std::uint32_t version = k_version;

  [[nodiscard]] constexpr bool valid() const noexcept {
    return magic == k_magic && version == k_version;
  }
};

/// Contiguous shm-friendly layout: prologue then broadcast byte queue.
template <std::size_t Capacity>
struct alignas(detail::k_cache_line) spmc_shm_block {
  spmc_shm_prologue prologue{};
  spmc_byte_queue<Capacity> queue{};
};

}  // namespace ocell::sync
