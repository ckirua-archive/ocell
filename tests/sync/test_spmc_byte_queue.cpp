// Correctness tests for ocell::sync::spmc_byte_queue

#include <ocell/sync/spmc_byte_queue.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <vector>

namespace {

using ocell::sync::queue_errc;
using ocell::sync::spmc_byte_queue;

void die(const char* msg) {
  std::fprintf(stderr, "%s\n", msg);
  std::abort();
}

#define EXPECT(cond) \
  do { \
    if (!(cond)) die("EXPECT failed: " #cond); \
  } while (0)

void test_basic_roundtrip() {
  spmc_byte_queue<4096> q;
  auto r = q.make_reader();

  const char* msg = "hello-ocell";
  auto payload = std::as_bytes(std::span(msg, std::strlen(msg)));
  EXPECT(q.try_write(payload) == queue_errc::ok);

  std::byte out[64];
  std::uint32_t n = 0;
  EXPECT(r.try_read(out, n) == queue_errc::ok);
  EXPECT(n == std::strlen(msg));
  EXPECT(std::memcmp(out, msg, n) == 0);
  EXPECT(r.try_read(out, n) == queue_errc::empty);
}

void test_bulk_reserve_many() {
  spmc_byte_queue<(1u << 16)> q;
  q.bulk_reserve(32 * 1024);
  auto r = q.make_reader();

  for (int i = 0; i < 1000; ++i) {
    unsigned char b = static_cast<unsigned char>(i & 0xff);
    auto payload = std::as_bytes(std::span(&b, 1));
    EXPECT(q.try_write(payload) == queue_errc::ok);
  }

  int got = 0;
  std::byte out[8];
  std::uint32_t n = 0;
  while (r.try_read(out, n) == queue_errc::ok) {
    EXPECT(n == 1);
    EXPECT(static_cast<unsigned>(out[0]) == static_cast<unsigned>(got & 0xff));
    ++got;
  }
  EXPECT(got == 1000);
}

void test_multi_reader_fanout() {
  spmc_byte_queue<8192> q;
  auto a = q.make_reader();
  auto b = q.make_reader();

  const char* m1 = "one";
  const char* m2 = "two";
  EXPECT(q.try_write(std::as_bytes(std::span(m1, 3))) == queue_errc::ok);
  EXPECT(q.try_write(std::as_bytes(std::span(m2, 3))) == queue_errc::ok);

  std::byte out[8];
  std::uint32_t n = 0;
  EXPECT(a.try_read(out, n) == queue_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "one", 3) == 0);
  EXPECT(b.try_read(out, n) == queue_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "one", 3) == 0);
  EXPECT(a.try_read(out, n) == queue_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "two", 3) == 0);
  EXPECT(b.try_read(out, n) == queue_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "two", 3) == 0);
}

void test_ring_wrap_many_messages() {
  spmc_byte_queue<512> q;
  auto r = q.make_reader();
  std::vector<std::byte> payload(24, std::byte{0x3c});
  int ok = 0;
  for (int i = 0; i < 50; ++i) {
    payload[0] = static_cast<std::byte>(i & 0xff);
    EXPECT(q.try_write(payload) == queue_errc::ok);
    std::byte out[32];
    std::uint32_t n = 0;
    const auto ec = r.try_read(out, n);
    if (ec == queue_errc::ok) {
      EXPECT(n == 24);
      ++ok;
    } else if (ec == queue_errc::overrun) {
      r.reset_to_tip();
    } else {
      die("unexpected read status");
    }
  }
  EXPECT(ok >= 1);
}

}  // namespace

int main() {
  std::fprintf(stderr, "test_basic_roundtrip...\n");
  test_basic_roundtrip();
  std::fprintf(stderr, "test_bulk_reserve_many...\n");
  test_bulk_reserve_many();
  std::fprintf(stderr, "test_multi_reader_fanout...\n");
  test_multi_reader_fanout();
  std::fprintf(stderr, "test_ring_wrap_many_messages...\n");
  test_ring_wrap_many_messages();
  std::printf("spmc_byte_queue: all passed\n");
  return 0;
}
