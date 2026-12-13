// Input for redundant-moves.test.
extern "C" __attribute__((noinline, used))
unsigned long positive_path(unsigned long value, unsigned long mask) {
  unsigned long out = 0;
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
unsigned long negative_path() {
  unsigned long out;
  asm volatile(
      "movabs $0x123456789abcdef0, %%rsi\n\t"
      "mov    %%esi, %%esi\n\t"
      "mov    %%rsi, %0\n\t"
      : "=r"(out)
      :
      : "rsi");
  return out;
}

extern "C" __attribute__((noinline, used))
unsigned long move8(unsigned long x) {
  asm volatile("mov %%sil, %%sil" : "+r"(x) :: "rsi");
  return x;
}

extern "C" __attribute__((noinline, used))
unsigned long move16(unsigned long x) {
  asm volatile("mov %%si, %%si" : "+r"(x) :: "rsi");
  return x;
}

extern "C" __attribute__((noinline, used))
unsigned long move64(unsigned long x) {
  asm volatile("mov %%rsi, %%rsi" : "+r"(x) :: "rsi");
  return x;
}

extern "C" __attribute__((noinline, used))
unsigned long cmov_path(unsigned long a) {
  unsigned long out;
  asm volatile(
      "movabs $0x123456789abcdef0, %%rsi\n\t"
      "testl  %%eax, %%eax\n\t"
      "cmovnel %%eax, %%esi\n\t"
      "movl   %%esi, %%esi\n\t"
      "movq   %%rsi, %0\n\t"
      : "=r"(out)
      : "a"(a)
      : "rsi", "cc");
  return out;
}

int main() { unsigned long x = positive_path(7, 0x8000000000000001ULL);
  x += move8(x) + move16(x) + move64(x) + cmov_path(x);
  return (int)(x ^ negative_path()); }
