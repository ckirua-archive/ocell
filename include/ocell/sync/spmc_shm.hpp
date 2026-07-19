#pragma once

/// @file spmc_shm.hpp
/// Thin shared-memory prologue + `spmc_byte_queue` layout.
///
/// Place `spmc_shm_block<Capacity>` in a same-endian shm mapping (one producer
/// process/thread, N consumer peers). Validates magic/version before use.
/// Does not perform mmap / shm_open — callers own mapping lifetime.

#include <ocell/sync/detail/cache_line.hpp>
#include <ocell/sync/spmc_byte_queue.hpp>

#include <cstdint>

namespace ocell::sync {

/// Fixed header before an `spmc_byte_queue` in shared memory.
struct spmc_shm_prologue {
  static constexpr std::uint32_t k_magic = 0x4f43534du;  // 'OCSM'
  static constexpr std::uint32_t k_version = 1;

  std::uint32_t magic = k_magic;
  std::uint32_t version = k_version;

  [[nodiscard]] constexpr bool valid() const noexcept {
    return magic == k_magic && version == k_version;
  }
};

/// Contiguous shm-friendly block: prologue then broadcast byte queue.
template <std::size_t Capacity>
struct alignas(detail::k_cache_line) spmc_shm_block {
  spmc_shm_prologue prologue{};
  spmc_byte_queue<Capacity> queue{};
};

}  // namespace ocell::sync
