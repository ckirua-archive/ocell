// Correctness tests for ocell::sync::spmc_shm_block / prologue

#include <ocell/sync/spmc_shm.hpp>

#include <cstdio>
#include <cstring>
#include <span>

namespace {

using ocell::sync::spmc_errc;
using ocell::sync::spmc_shm_block;
using ocell::sync::spmc_shm_prologue;

int g_failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++g_failures;
  }
}

void test_prologue_valid_by_default() {
  spmc_shm_prologue p;
  expect(p.valid(), "default prologue valid");
  p.magic = 0;
  expect(!p.valid(), "bad magic");
  p.magic = spmc_shm_prologue::k_magic;
  p.version = 99;
  expect(!p.valid(), "bad version");
}

void test_block_roundtrip() {
  spmc_shm_block<1024> block;
  expect(block.prologue.valid(), "block prologue");

  auto r = block.queue.make_reader();

  const char* msg = "shm-fanout";
  expect(block.queue.try_write(std::as_bytes(std::span(msg, std::strlen(msg)))) == spmc_errc::ok,
         "write");

  std::byte out[32];
  std::uint32_t n = 0;
  expect(r.try_read(out, n) == spmc_errc::ok, "read");
  expect(n == std::strlen(msg), "len");
  expect(std::memcmp(out, msg, n) == 0, "payload");
}

}  // namespace

int main() {
  test_prologue_valid_by_default();
  test_block_roundtrip();

  if (g_failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("ocell_sync_test_spmc_shm: ok");
  return 0;
}
