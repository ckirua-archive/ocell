#include <ocell/sync/sync.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace {

using ocell::sync::bounded_queue;
using ocell::sync::queue_status;

int g_failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++g_failures;
  }
}

void test_basic_fifo() {
  bounded_queue<int> q{4};
  expect(q.try_push(1) == queue_status::success, "push 1");
  expect(q.try_push(2) == queue_status::success, "push 2");
  auto a = q.try_pop();
  auto b = q.try_pop();
  expect(a.has_value() && *a == 1, "pop 1");
  expect(b.has_value() && *b == 2, "pop 2");
  expect(q.try_pop().error() == queue_status::empty, "empty");
}

void test_full_and_closed() {
  bounded_queue<int> q{2};
  expect(q.try_push(10) == queue_status::success, "push");
  expect(q.try_push(20) == queue_status::success, "push");
  expect(q.try_push(30) == queue_status::full, "full");

  q.close();
  expect(q.is_closed(), "closed flag");
  expect(q.try_push(40) == queue_status::closed, "push after close");

  auto a = q.try_pop();
  auto b = q.try_pop();
  expect(a.has_value() && *a == 10, "drain 10");
  expect(b.has_value() && *b == 20, "drain 20");
  expect(q.try_pop().error() == queue_status::closed, "empty+closed try_pop");

  // Blocking pop on closed+empty returns nullopt (same edge as close-unblocks).
  expect(!q.pop().has_value(), "empty+closed pop");
}

void test_blocking_close_unblocks_pop() {
  bounded_queue<int> q{1};
  std::optional<int> got;
  std::thread consumer{[&] { got = q.pop(); }};
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  q.close();
  consumer.join();
  expect(!got.has_value(), "pop returns nullopt on close");
}

void test_blocking_close_unblocks_push() {
  bounded_queue<int> q{1};
  expect(q.push(1), "fill");
  std::atomic<bool> done{false};
  bool ok = true;
  std::thread producer{[&] {
    ok = q.push(2);
    done.store(true, std::memory_order_release);
  }};
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  expect(!done.load(std::memory_order_acquire), "push blocked while full");
  q.close();
  producer.join();
  expect(!ok, "push returns false when closed while waiting");
  expect(done.load(std::memory_order_acquire), "producer finished");
}

void test_mpmc_sum() {
  constexpr int k_producers = 4;
  constexpr int k_consumers = 4;
  constexpr int k_per_prod = 10'000;
  bounded_queue<int> q{1024};
  std::atomic<long long> sum{0};
  std::atomic<int> consumed{0};

  std::vector<std::thread> producers;
  std::vector<std::thread> consumers;
  producers.reserve(static_cast<std::size_t>(k_producers));
  consumers.reserve(static_cast<std::size_t>(k_consumers));

  for (int c = 0; c < k_consumers; ++c) {
    consumers.emplace_back([&] {
      for (;;) {
        auto v = q.pop();
        if (!v) {
          return;
        }
        sum.fetch_add(*v, std::memory_order_relaxed);
        consumed.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  for (int p = 0; p < k_producers; ++p) {
    producers.emplace_back([&, p] {
      for (int i = 0; i < k_per_prod; ++i) {
        const int v = p * k_per_prod + i + 1;
        expect(q.push(v), "mpmc push");
      }
    });
  }

  for (auto& t : producers) {
    t.join();
  }
  q.close();
  for (auto& t : consumers) {
    t.join();
  }

  const long long n = static_cast<long long>(k_producers) * k_per_prod;
  const long long expected = n * (n + 1) / 2;
  expect(sum.load() == expected, "mpmc checksum");
  expect(consumed.load() == static_cast<int>(n), "mpmc count");
}

void test_move_only() {
  bounded_queue<std::unique_ptr<int>> q{2};
  expect(q.try_push(std::make_unique<int>(7)) == queue_status::success, "move push");
  auto v = q.try_pop();
  expect(v.has_value() && v->get() != nullptr && **v == 7, "move pop");
}

}  // namespace

int main() {
  test_basic_fifo();
  test_full_and_closed();
  test_blocking_close_unblocks_pop();
  test_blocking_close_unblocks_push();
  test_mpmc_sum();
  test_move_only();

  if (g_failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("ocell_sync_test_bounded_queue: ok");
  return 0;
}
