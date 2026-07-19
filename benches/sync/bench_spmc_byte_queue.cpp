#include <ocell/sync/spmc_byte_queue.hpp>
#include <ocell/time/mono.hpp>

#include <cstdio>
#include <cstring>
#include <span>

int main() {
  // Keep total payload under Capacity so write-then-drain stays valid.
  constexpr int k_iters = 40'000;
  ocell::sync::spmc_byte_queue<(1u << 20)> q;
  q.bulk_reserve(256 * 1024);
  auto r = q.make_reader();

  const char payload[] = "0123456789abcdef";
  const auto bytes = std::as_bytes(std::span(payload, sizeof(payload) - 1));

  const auto t0 = ocell::time::mono_ns();
  for (int i = 0; i < k_iters; ++i) {
    if (q.try_write(bytes) != ocell::sync::queue_errc::ok) {
      std::fprintf(stderr, "try_write failed at %d\n", i);
      return 1;
    }
  }
  const auto t1 = ocell::time::mono_ns();

  int got = 0;
  std::byte out[32];
  std::uint32_t n = 0;
  for (;;) {
    const auto ec = r.try_read(out, n);
    if (ec == ocell::sync::queue_errc::ok) {
      ++got;
      continue;
    }
    if (ec == ocell::sync::queue_errc::empty) {
      break;
    }
    std::fprintf(stderr, "try_read status=%d after %d msgs\n", static_cast<int>(ec),
                 got);
    return 1;
  }
  const auto t2 = ocell::time::mono_ns();

  const double write_ns = static_cast<double>(t1 - t0) / k_iters;
  const double read_ns = static_cast<double>(t2 - t1) / got;
  std::printf("bench_sync_spmc_byte_queue\n");
  std::printf("  write_bulk_reserve  %8.1f ns/msg  (%d msgs)\n", write_ns, k_iters);
  std::printf("  read_drain          %8.1f ns/msg  (%d msgs)\n", read_ns, got);
  return got == k_iters ? 0 : 1;
}
