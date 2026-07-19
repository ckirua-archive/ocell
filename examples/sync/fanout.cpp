/// Fan-out demo: one producer, two readers (Gross broadcast queue shape).

#include <ocell/sync/spmc_byte_queue.hpp>
#include <ocell/time/mono.hpp>

#include <cstdio>
#include <cstring>
#include <span>

int main() {
  ocell::sync::spmc_byte_queue<8192> q;
  q.bulk_reserve(4096);

  auto r0 = q.make_reader();
  auto r1 = q.make_reader();

  const auto t0 = ocell::time::mono_ns();
  for (int i = 0; i < 100; ++i) {
    char buf[32];
    const int n = std::snprintf(buf, sizeof(buf), "msg-%d", i);
    (void)q.try_write(std::as_bytes(std::span(buf, static_cast<std::size_t>(n))));
  }
  const auto t1 = ocell::time::mono_ns();

  int c0 = 0;
  int c1 = 0;
  std::byte out[64];
  std::uint32_t n = 0;
  while (r0.try_read(out, n) == ocell::sync::queue_errc::ok) {
    ++c0;
  }
  while (r1.try_read(out, n) == ocell::sync::queue_errc::ok) {
    ++c1;
  }

  std::printf("wrote 100 msgs in %llu ns; readers got %d / %d\n",
              static_cast<unsigned long long>(t1 - t0), c0, c1);
  return (c0 == 100 && c1 == 100) ? 0 : 1;
}
