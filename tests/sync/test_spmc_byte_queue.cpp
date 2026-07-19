// Correctness tests for ocell::sync::spmc_byte_queue

#include <ocell/sync/spmc_byte_queue.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <vector>

namespace {

using ocell::sync::message_stride;
using ocell::sync::spmc_byte_queue;
using ocell::sync::spmc_errc;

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
  EXPECT(q.try_write(payload) == spmc_errc::ok);

  std::byte out[64];
  std::uint32_t n = 0;
  EXPECT(r.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == std::strlen(msg));
  EXPECT(std::memcmp(out, msg, n) == 0);
  EXPECT(r.try_read(out, n) == spmc_errc::empty);
}

void test_bulk_reserve_many() {
  spmc_byte_queue<(1u << 16)> q;
  q.bulk_reserve(32 * 1024);
  auto r = q.make_reader();

  for (int i = 0; i < 1000; ++i) {
    unsigned char b = static_cast<unsigned char>(i & 0xff);
    auto payload = std::as_bytes(std::span(&b, 1));
    EXPECT(q.try_write(payload) == spmc_errc::ok);
  }

  int got = 0;
  std::byte out[8];
  std::uint32_t n = 0;
  while (r.try_read(out, n) == spmc_errc::ok) {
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
  EXPECT(q.try_write(std::as_bytes(std::span(m1, 3))) == spmc_errc::ok);
  EXPECT(q.try_write(std::as_bytes(std::span(m2, 3))) == spmc_errc::ok);

  std::byte out[8];
  std::uint32_t n = 0;
  EXPECT(a.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "one", 3) == 0);
  EXPECT(b.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "one", 3) == 0);
  EXPECT(a.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "two", 3) == 0);
  EXPECT(b.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == 3 && std::memcmp(out, "two", 3) == 0);
}

void test_ring_wrap_many_messages() {
  spmc_byte_queue<512> q;
  auto r = q.make_reader();
  std::vector<std::byte> payload(24, std::byte{0x3c});
  int ok = 0;
  for (int i = 0; i < 50; ++i) {
    payload[0] = static_cast<std::byte>(i & 0xff);
    EXPECT(q.try_write(payload) == spmc_errc::ok);
    std::byte out[32];
    std::uint32_t n = 0;
    const auto ec = r.try_read(out, n);
    if (ec == spmc_errc::ok) {
      EXPECT(n == 24);
      ++ok;
    } else if (ec == spmc_errc::overrun) {
      r.reset_to_tip();
    } else {
      die("unexpected read status");
    }
  }
  EXPECT(ok >= 1);
}

void test_message_spans_ring_wrap() {
  // Empty msgs have stride 8. After 7 drained empties, ring offset is 56.
  // A 16-byte payload (stride 24) then straddles the Capacity-64 wrap.
  spmc_byte_queue<64> q;
  auto r = q.make_reader();
  std::span<const std::byte> empty{};

  for (int i = 0; i < 7; ++i) {
    EXPECT(q.try_write(empty) == spmc_errc::ok);
    std::byte discard[8];
    std::uint32_t n = 0;
    EXPECT(r.try_read(discard, n) == spmc_errc::ok);
    EXPECT(n == 0);
  }
  EXPECT((q.committed() & 63u) == 56u);

  std::vector<std::byte> wrap_payload(16, std::byte{0x5a});
  wrap_payload[0] = std::byte{0x11};
  wrap_payload[15] = std::byte{0x22};
  EXPECT(q.try_write(wrap_payload) == spmc_errc::ok);

  std::byte out[32];
  std::uint32_t n = 0;
  EXPECT(r.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == 16);
  EXPECT(std::memcmp(out, wrap_payload.data(), 16) == 0);
}

void test_truncated_buffer() {
  spmc_byte_queue<1024> q;
  auto r = q.make_reader();
  std::vector<std::byte> payload(32, std::byte{0x7e});
  EXPECT(q.try_write(payload) == spmc_errc::ok);

  std::byte small[8];
  std::uint32_t n = 0;
  EXPECT(r.try_read(small, n) == spmc_errc::truncated);
  EXPECT(n == 32);
  // Cursor must not advance on truncated; retry with room succeeds.
  std::byte full[32];
  EXPECT(r.try_read(full, n) == spmc_errc::ok);
  EXPECT(n == 32);
  EXPECT(std::memcmp(full, payload.data(), 32) == 0);
}

void test_overrun_and_reset_to_tip() {
  // Small ring: producer laps a stalled reader.
  spmc_byte_queue<256> q;
  auto r = q.make_reader();

  std::vector<std::byte> payload(48, std::byte{0x42});
  // stride = align_up_8(4+48) = 56. Capacity 256 → a few messages lap.
  const int writes = 12;
  for (int i = 0; i < writes; ++i) {
    payload[0] = static_cast<std::byte>(i & 0xff);
    EXPECT(q.try_write(payload) == spmc_errc::ok);
  }

  std::byte out[64];
  std::uint32_t n = 0;
  const auto ec = r.try_read(out, n);
  EXPECT(ec == spmc_errc::overrun);

  r.reset_to_tip();
  EXPECT(r.try_read(out, n) == spmc_errc::empty);

  EXPECT(q.try_write(std::as_bytes(std::span("after", 5))) == spmc_errc::ok);
  EXPECT(r.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == 5);
  EXPECT(std::memcmp(out, "after", 5) == 0);
}

void test_claim_write_commit() {
  spmc_byte_queue<512> q;
  auto r = q.make_reader();
  const char* msg = "claim-api";
  const auto plen = static_cast<std::uint32_t>(std::strlen(msg));
  const auto stride = message_stride(plen);
  const auto pos = q.claim(stride);
  q.write_message(pos, plen, std::as_bytes(std::span(msg, plen)));
  q.commit(pos + stride);

  std::byte out[32];
  std::uint32_t n = 0;
  EXPECT(r.try_read(out, n) == spmc_errc::ok);
  EXPECT(n == plen);
  EXPECT(std::memcmp(out, msg, n) == 0);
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
  std::fprintf(stderr, "test_message_spans_ring_wrap...\n");
  test_message_spans_ring_wrap();
  std::fprintf(stderr, "test_truncated_buffer...\n");
  test_truncated_buffer();
  std::fprintf(stderr, "test_overrun_and_reset_to_tip...\n");
  test_overrun_and_reset_to_tip();
  std::fprintf(stderr, "test_claim_write_commit...\n");
  test_claim_write_commit();
  std::printf("spmc_byte_queue: all passed\n");
  return 0;
}
