// Correctness tests for ocell::sync::spmc_byte_queue

#include "expect.hpp"

#include <ocell/sync/spmc.hpp>

#include <cstdio>
#include <cstring>
#include <span>
#include <vector>

namespace {

using ocell::sync::spmc_byte_queue;
using ocell::sync::spmc_errc;
using ocell::sync::test::expect;

void test_basic_roundtrip() {
  spmc_byte_queue<4096> q;
  auto r = q.make_reader();

  const char* msg = "hello-ocell";
  auto payload = std::as_bytes(std::span(msg, std::strlen(msg)));
  expect(q.try_write(payload) == spmc_errc::ok, "write hello");

  std::byte out[64];
  std::uint32_t n = 0;
  expect(r.try_read(out, n) == spmc_errc::ok, "read hello");
  expect(n == std::strlen(msg), "hello len");
  expect(std::memcmp(out, msg, n) == 0, "hello payload");
  expect(r.try_read(out, n) == spmc_errc::empty, "empty after hello");
}

void test_bulk_reserve_many() {
  spmc_byte_queue<(1u << 16)> q;
  q.bulk_reserve(32 * 1024);
  auto r = q.make_reader();

  for (int i = 0; i < 1000; ++i) {
    unsigned char b = static_cast<unsigned char>(i & 0xff);
    auto payload = std::as_bytes(std::span(&b, 1));
    expect(q.try_write(payload) == spmc_errc::ok, "bulk write");
  }

  int got = 0;
  std::byte out[8];
  std::uint32_t n = 0;
  while (r.try_read(out, n) == spmc_errc::ok) {
    expect(n == 1, "bulk len");
    expect(static_cast<unsigned>(out[0]) == static_cast<unsigned>(got & 0xff), "bulk byte");
    ++got;
  }
  expect(got == 1000, "bulk count");
}

void test_multi_reader_fanout() {
  spmc_byte_queue<8192> q;
  auto a = q.make_reader();
  auto b = q.make_reader();

  const char* m1 = "one";
  const char* m2 = "two";
  expect(q.try_write(std::as_bytes(std::span(m1, 3))) == spmc_errc::ok, "write one");
  expect(q.try_write(std::as_bytes(std::span(m2, 3))) == spmc_errc::ok, "write two");

  std::byte out[8];
  std::uint32_t n = 0;
  expect(a.try_read(out, n) == spmc_errc::ok, "a read one");
  expect(n == 3 && std::memcmp(out, "one", 3) == 0, "a one payload");
  expect(b.try_read(out, n) == spmc_errc::ok, "b read one");
  expect(n == 3 && std::memcmp(out, "one", 3) == 0, "b one payload");
  expect(a.try_read(out, n) == spmc_errc::ok, "a read two");
  expect(n == 3 && std::memcmp(out, "two", 3) == 0, "a two payload");
  expect(b.try_read(out, n) == spmc_errc::ok, "b read two");
  expect(n == 3 && std::memcmp(out, "two", 3) == 0, "b two payload");
}

void test_ring_wrap_many_messages() {
  spmc_byte_queue<512> q;
  auto r = q.make_reader();
  std::vector<std::byte> payload(24, std::byte{0x3c});
  int ok = 0;
  for (int i = 0; i < 50; ++i) {
    payload[0] = static_cast<std::byte>(i & 0xff);
    expect(q.try_write(payload) == spmc_errc::ok, "wrap write");
    std::byte out[32];
    std::uint32_t n = 0;
    const auto ec = r.try_read(out, n);
    if (ec == spmc_errc::ok) {
      expect(n == 24, "wrap len");
      ++ok;
    } else if (ec == spmc_errc::overrun) {
      r.reset_to_tip();
    } else {
      expect(false, "unexpected read status");
    }
  }
  expect(ok >= 1, "wrap got at least one");
}

void test_message_spans_ring_wrap() {
  // Empty msgs have stride 8. After 7 drained empties, ring offset is 56.
  // A 16-byte payload (stride 24) then straddles the Capacity-64 wrap.
  spmc_byte_queue<64> q;
  auto r = q.make_reader();
  std::span<const std::byte> empty{};

  for (int i = 0; i < 7; ++i) {
    expect(q.try_write(empty) == spmc_errc::ok, "empty write");
    std::byte discard[8];
    std::uint32_t n = 0;
    expect(r.try_read(discard, n) == spmc_errc::ok, "empty read");
    expect(n == 0, "empty len");
  }
  expect((q.committed() & 63u) == 56u, "offset before straddle");

  std::vector<std::byte> wrap_payload(16, std::byte{0x5a});
  wrap_payload[0] = std::byte{0x11};
  wrap_payload[15] = std::byte{0x22};
  expect(q.try_write(wrap_payload) == spmc_errc::ok, "straddle write");

  std::byte out[32];
  std::uint32_t n = 0;
  expect(r.try_read(out, n) == spmc_errc::ok, "straddle read");
  expect(n == 16, "straddle len");
  expect(std::memcmp(out, wrap_payload.data(), 16) == 0, "straddle payload");
}

void test_truncated_buffer() {
  spmc_byte_queue<1024> q;
  auto r = q.make_reader();
  std::vector<std::byte> payload(32, std::byte{0x7e});
  expect(q.try_write(payload) == spmc_errc::ok, "trunc write");

  std::byte small[8];
  std::uint32_t n = 0;
  expect(r.try_read(small, n) == spmc_errc::truncated, "truncated");
  expect(n == 32, "trunc reported len");
  // Cursor must not advance on truncated; retry with room succeeds.
  std::byte full[32];
  expect(r.try_read(full, n) == spmc_errc::ok, "retry after trunc");
  expect(n == 32, "retry len");
  expect(std::memcmp(full, payload.data(), 32) == 0, "retry payload");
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
    expect(q.try_write(payload) == spmc_errc::ok, "overrun write");
  }

  std::byte out[64];
  std::uint32_t n = 0;
  const auto ec = r.try_read(out, n);
  expect(ec == spmc_errc::overrun, "overrun");

  r.reset_to_tip();
  expect(r.try_read(out, n) == spmc_errc::empty, "empty after reset");

  expect(q.try_write(std::as_bytes(std::span("after", 5))) == spmc_errc::ok, "after write");
  expect(r.try_read(out, n) == spmc_errc::ok, "after read");
  expect(n == 5, "after len");
  expect(std::memcmp(out, "after", 5) == 0, "after payload");
}

void test_claim_write_commit() {
  spmc_byte_queue<512> q;
  auto r = q.make_reader();
  const char* msg = "claim-api";
  const auto plen = static_cast<std::uint32_t>(std::strlen(msg));
  const auto stride = spmc_byte_queue<512>::message_stride(plen);
  const auto pos = q.claim(stride);
  q.write_message(pos, plen, std::as_bytes(std::span(msg, plen)));
  q.commit(pos + stride);

  std::byte out[32];
  std::uint32_t n = 0;
  expect(r.try_read(out, n) == spmc_errc::ok, "claim read");
  expect(n == plen, "claim len");
  expect(std::memcmp(out, msg, n) == 0, "claim payload");
}

void test_too_large() {
  spmc_byte_queue<64> q;
  std::vector<std::byte> huge(128, std::byte{0xab});
  expect(q.try_write(huge) == spmc_errc::too_large, "too_large");
}

}  // namespace

int main() {
  test_basic_roundtrip();
  test_bulk_reserve_many();
  test_multi_reader_fanout();
  test_ring_wrap_many_messages();
  test_message_spans_ring_wrap();
  test_truncated_buffer();
  test_overrun_and_reset_to_tip();
  test_claim_write_commit();
  test_too_large();

  if (ocell::sync::test::failures() != 0) {
    std::fprintf(stderr, "%d failure(s)\n", ocell::sync::test::failures());
    return 1;
  }
  std::puts("ocell_sync_test_spmc_byte_queue: ok");
  return 0;
}
