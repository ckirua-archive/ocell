// Correctness tests for ocell::sync::spsc_ring

#include <ocell/sync/spsc_ring.hpp>

#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

using ocell::sync::spsc_ring;

int g_failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++g_failures;
  }
}

void test_basic_fifo() {
  spsc_ring<int, 8> q;
  expect(q.empty(), "empty");
  expect(q.try_push(1), "push 1");
  expect(q.try_push(2), "push 2");
  expect(q.size() == 2, "size 2");
  auto a = q.try_pop();
  auto b = q.try_pop();
  expect(a.has_value() && *a == 1, "pop 1");
  expect(b.has_value() && *b == 2, "pop 2");
  expect(!q.try_pop().has_value(), "empty pop");
}

void test_full() {
  spsc_ring<int, 4> q;
  expect(q.try_push(1), "p1");
  expect(q.try_push(2), "p2");
  expect(q.try_push(3), "p3");
  expect(q.try_push(4), "p4");
  expect(q.full(), "full");
  expect(!q.try_push(5), "reject when full");
  expect(q.try_pop().has_value(), "make room");
  expect(q.try_push(5), "push after pop");
}

void test_wrap() {
  spsc_ring<int, 4> q;
  for (int round = 0; round < 10; ++round) {
    for (int i = 0; i < 4; ++i) {
      expect(q.try_push(round * 4 + i), "wrap push");
    }
    for (int i = 0; i < 4; ++i) {
      auto v = q.try_pop();
      expect(v.has_value() && *v == round * 4 + i, "wrap pop");
    }
  }
}

void test_threaded_spsc() {
  constexpr int k_n = 100'000;
  spsc_ring<int, 1024> q;
  std::atomic<bool> start{false};
  std::atomic<long long> sum{0};

  std::thread producer{[&] {
    while (!start.load(std::memory_order_acquire)) {
    }
    for (int i = 1; i <= k_n; ++i) {
      while (!q.try_push(i)) {
      }
    }
  }};

  std::thread consumer{[&] {
    while (!start.load(std::memory_order_acquire)) {
    }
    int got = 0;
    while (got < k_n) {
      if (auto v = q.try_pop()) {
        sum.fetch_add(*v, std::memory_order_relaxed);
        ++got;
      }
    }
  }};

  start.store(true, std::memory_order_release);
  producer.join();
  consumer.join();

  const long long expected = static_cast<long long>(k_n) * (k_n + 1) / 2;
  expect(sum.load() == expected, "threaded checksum");
}

}  // namespace

int main() {
  test_basic_fifo();
  test_full();
  test_wrap();
  test_threaded_spsc();

  if (g_failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("ocell_sync_test_spsc_ring: ok");
  return 0;
}
