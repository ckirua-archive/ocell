/// Minimal mono_ns interval example (ocell::time).

#include <ocell/time/mono.hpp>

#include <chrono>
#include <cstdio>
#include <thread>

int main() {
  using namespace ocell::time;

  const std::uint64_t t0 = mono_ns();
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
  const std::uint64_t t1 = mono_ns();

  const std::uint64_t elapsed = t1 - t0;
  std::printf("t0=%llu t1=%llu elapsed_ns=%llu\n",
              static_cast<unsigned long long>(t0),
              static_cast<unsigned long long>(t1),
              static_cast<unsigned long long>(elapsed));

  // Values are for intervals; expect at least ~1ms of wall sleep.
  return (t1 > t0 && elapsed >= 1'000'000ull) ? 0 : 1;
}
