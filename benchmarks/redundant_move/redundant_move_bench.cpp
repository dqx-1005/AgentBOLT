// Assembly microbenchmark for the redundant self-move peephole.
//
// positive(): movzbl zero-extends ESI; the following "mov %esi,%esi" is a
// no-op on that path and must be removed by --eliminate-redundant-moves.
//
// negative(): the upper 32 bits of RSI are non-zero after movabs; the
// following "mov %esi,%esi" is required to zero-extend and must be kept.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

extern "C" __attribute__((noinline, used))
uint64_t positive_path(uint64_t value, uint64_t mask) {
  uint64_t out = 0;
  asm volatile(
      "movzbl %%al, %%esi\n\t"
      "cmp    $0x3f, %%esi\n\t"
      "ja     1f\n\t"
      "mov    %%esi, %%esi\n\t"
      "bt     %%rsi, %%rdx\n\t"
      "jnc    1f\n\t"
      "mov    $1, %0\n\t"
      "1:\n\t"
      : "=&r"(out)
      : "a"(value), "d"(mask)
      : "esi", "cc");
  return out;
}

extern "C" __attribute__((noinline, used))
uint64_t negative_path(uint64_t value) {
  uint64_t out;
  asm volatile(
      "movabs $0x123456789abcdef0, %%rsi\n\t"
      "mov    %%esi, %%esi\n\t"
      "mov    %%rsi, %0\n\t"
      : "=r"(out)
      : "r"(value)
      : "rsi");
  return out;
}

int main(int argc, char **argv) {
  uint64_t iterations = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1000000;
  uint64_t acc = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (uint64_t i = 0; i < iterations; ++i) {
    acc ^= positive_path(i & 0xff, acc | 1);
    acc += negative_path(acc);
  }
  const auto t1 = std::chrono::steady_clock::now();
  const uint64_t elapsed_ns =
      std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
  std::printf("RESULT iterations=%llu checksum=%llx elapsed_ns=%llu\n",
              (unsigned long long)iterations, (unsigned long long)acc,
              (unsigned long long)elapsed_ns);
  return 0;
}
