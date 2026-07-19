#include <ocell/sync/sync.hpp>
#include <ocell/time/mono.hpp>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

using ocell::sync::bounded_queue;
using ocell::sync::queue_status;

struct bench_result {
  const char* name;
  double ops_per_sec;
  double ns_per_op;
};

bench_result run_spsc_blocking(std::size_t capacity, int iterations) {
  bounded_queue<int> q{capacity};
  std::atomic<bool> start{false};

  std::thread producer{[&] {
    while (!start.load(std::memory_order_acquire)) {
    }
    for (int i = 0; i < iterations; ++i) {
      (void)q.push(i);
    }
    q.close();
  }};

  std::thread consumer{[&] {
    while (!start.load(std::memory_order_acquire)) {
    }
    int got = 0;
    for (;;) {
      auto v = q.pop();
      if (!v) {
        break;
      }
      ++got;
    }
    if (got != iterations) {
      std::fprintf(stderr, "spsc_blocking got %d expected %d\n", got, iterations);
      std::abort();
    }
  }};

  const auto t0 = ocell::time::mono_ns();
  start.store(true, std::memory_order_release);
  producer.join();
  consumer.join();
  const auto t1 = ocell::time::mono_ns();

  const double secs = static_cast<double>(t1 - t0) * 1e-9;
  const double ops = static_cast<double>(iterations);
  return bench_result{"spsc_blocking_1p1c", ops / secs, (secs * 1e9) / ops};
}

bench_result run_spsc_try(std::size_t capacity, int iterations) {
  bounded_queue<int> q{capacity};
  std::atomic<bool> start{false};

  std::thread producer{[&] {
    while (!start.load(std::memory_order_acquire)) {
    }
    int i = 0;
    while (i < iterations) {
      if (q.try_push(i) == queue_status::success) {
        ++i;
      }
    }
  }};

  std::thread consumer{[&] {
    while (!start.load(std::memory_order_acquire)) {
    }
    int got = 0;
    while (got < iterations) {
      if (q.try_pop()) {
        ++got;
      }
    }
  }};

  const auto t0 = ocell::time::mono_ns();
  start.store(true, std::memory_order_release);
  producer.join();
  consumer.join();
  const auto t1 = ocell::time::mono_ns();

  const double secs = static_cast<double>(t1 - t0) * 1e-9;
  const double ops = static_cast<double>(iterations);
  return bench_result{"spsc_try_push_pop", ops / secs, (secs * 1e9) / ops};
}

bench_result run_mpmc_blocking(int producers, int consumers, int per_producer) {
  const int total = producers * per_producer;
  bounded_queue<int> q{4096};
  std::atomic<bool> start{false};

  std::vector<std::thread> prod_threads;
  std::vector<std::thread> cons_threads;
  prod_threads.reserve(static_cast<std::size_t>(producers));
  cons_threads.reserve(static_cast<std::size_t>(consumers));

  for (int c = 0; c < consumers; ++c) {
    cons_threads.emplace_back([&] {
      while (!start.load(std::memory_order_acquire)) {
      }
      for (;;) {
        auto v = q.pop();
        if (!v) {
          return;
        }
      }
    });
  }

  for (int p = 0; p < producers; ++p) {
    prod_threads.emplace_back([&, p] {
      while (!start.load(std::memory_order_acquire)) {
      }
      for (int i = 0; i < per_producer; ++i) {
        (void)q.push(p * per_producer + i);
      }
    });
  }

  const auto t0 = ocell::time::mono_ns();
  start.store(true, std::memory_order_release);
  for (auto& t : prod_threads) {
    t.join();
  }
  q.close();
  for (auto& t : cons_threads) {
    t.join();
  }
  const auto t1 = ocell::time::mono_ns();

  const double secs = static_cast<double>(t1 - t0) * 1e-9;
  const double ops = static_cast<double>(total);
  return bench_result{"mpmc_blocking_4x4", ops / secs, (secs * 1e9) / ops};
}

}  // namespace

int main() {
  const auto spsc_block = run_spsc_blocking(1024, 200'000);
  const auto spsc = run_spsc_try(1024, 500'000);
  const auto mpmc = run_mpmc_blocking(4, 4, 50'000);

  std::printf("bench_sync_bounded_queue\n");
  std::printf("  %-24s  %10.0f ops/s  %8.1f ns/op\n", spsc_block.name, spsc_block.ops_per_sec,
              spsc_block.ns_per_op);
  std::printf("  %-24s  %10.0f ops/s  %8.1f ns/op\n", spsc.name, spsc.ops_per_sec,
              spsc.ns_per_op);
  std::printf("  %-24s  %10.0f ops/s  %8.1f ns/op\n", mpmc.name, mpmc.ops_per_sec,
              mpmc.ns_per_op);
  return 0;
}
