// What the tests need from the chip's ROM and from an operating system.

#include <reent.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

#include "espnow2mqtt/random.h"

extern "C" {

int qemu_write(const char* text, int size);
int main(int argc, char** argv);

extern void (*__ctors[])();
extern void (*__ctors_end[])();
extern char __heap[];
extern char __stack[];

[[noreturn]] void _exit(int code) {
  register int number asm("a2") = 1;
  register int status asm("a3") = code;
  asm volatile("simcall" : : "r"(number), "r"(status));
  for (;;) {
  }
}
int atexit(void (*)()) { return 0; }

int run() {
  for (auto constructor = __ctors; constructor != __ctors_end; ++constructor) (*constructor)();
  const int result = main(0, nullptr);
  std::fflush(stdout);
  return result;
}

_ssize_t _write_r(_reent*, int, const void* text, size_t size) {
  return qemu_write(static_cast<const char*>(text), static_cast<int>(size));
}

int _fstat_r(_reent*, int, struct stat* status) {
  status->st_mode = S_IFCHR;  // so that every line is printed at once
  return 0;
}
int _close_r(_reent*, int) { return 0; }
_off_t _lseek_r(_reent*, int, _off_t, int) { return 0; }
_ssize_t _read_r(_reent*, int, void*, size_t) { return 0; }

constexpr size_t kStackRoom = 0x4000;

// A freed block waits in the list of its size for the next one of that size.
struct alignas(16) FreeBlock {
  size_t size;
  FreeBlock* next;
};
static FreeBlock* free_blocks[1024];  // by their size in 16 bytes
static char* next_block = __heap;

static FreeBlock*& free_blocks_of(size_t size) {
  const size_t sixteens = size / 16;
  return free_blocks[sixteens < std::size(free_blocks) ? sixteens : 0];  // 0 is never taken
}

void* _malloc_r(_reent*, size_t size) {
  size = size == 0 ? 16 : (size + 15) & ~size_t{15};
  FreeBlock*& first = free_blocks_of(size);
  if (first && first->size == size) return std::exchange(first, first->next) + 1;
  if (next_block + sizeof(FreeBlock) + size + kStackRoom > __stack) {
    qemu_write("out of memory\n", 14);
    _exit(1);
  }
  auto* block = reinterpret_cast<FreeBlock*>(next_block);
  block->size = size;
  next_block += sizeof(FreeBlock) + size;
  return block + 1;
}
void* malloc(size_t size) { return _malloc_r(_REENT, size); }
void* _calloc_r(_reent*, size_t count, size_t size) {
  return memset(_malloc_r(_REENT, count * size), 0, count * size);
}
void free(void* data) {
  if (!data) return;
  auto* block = static_cast<FreeBlock*>(data) - 1;
  block->next = std::exchange(free_blocks_of(block->size), block);
}
void* _realloc_r(_reent*, void* data, size_t size) {
  void* larger = _malloc_r(_REENT, size);
  if (data) memcpy(larger, data, std::min(size, (static_cast<FreeBlock*>(data) - 1)->size));
  free(data);
  return larger;
}
void _free_r(_reent*, void* data) { free(data); }

[[noreturn]] void abort() {
  qemu_write("aborted\n", 8);
  exit(1);
}
[[noreturn]] void __stack_chk_fail() { abort(); }  // the second stack overflowed
int ets_printf(const char*, ...) { return 0; }

// In the ROM
void* memcpy(void* to, const void* from, size_t size) {
  for (size_t i = 0; i < size; ++i) static_cast<char*>(to)[i] = static_cast<const char*>(from)[i];
  return to;
}
void* memmove(void* to, const void* from, size_t size) {
  if (to <= from) return memcpy(to, from, size);
  while (size-- > 0) static_cast<char*>(to)[size] = static_cast<const char*>(from)[size];
  return to;
}
void* memset(void* to, int value, size_t size) {
  for (size_t i = 0; i < size; ++i) static_cast<char*>(to)[i] = static_cast<char>(value);
  return to;
}
int memcmp(const void* a, const void* b, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    const int difference = static_cast<const uint8_t*>(a)[i] - static_cast<const uint8_t*>(b)[i];
    if (difference != 0) return difference;
  }
  return 0;
}
size_t strlen(const char* text) {
  size_t size = 0;
  while (text[size] != 0) ++size;
  return size;
}
int strcmp(const char* a, const char* b) {
  while (*a != 0 && *a == *b) ++a, ++b;
  return static_cast<uint8_t>(*a) - static_cast<uint8_t>(*b);
}

uint64_t __udivmoddi4(uint64_t a, uint64_t b, uint64_t* rest) {
  uint64_t quotient = 0;
  *rest = 0;
  for (int i = 63; i >= 0; --i) {
    *rest = *rest << 1 | (a >> i & 1);
    if (*rest < b) continue;
    *rest -= b;
    quotient |= uint64_t{1} << i;
  }
  return quotient;
}
uint64_t __udivdi3(uint64_t a, uint64_t b) {
  uint64_t rest;
  return __udivmoddi4(a, b, &rest);
}
uint64_t __umoddi3(uint64_t a, uint64_t b) {
  uint64_t rest;
  __udivmoddi4(a, b, &rest);
  return rest;
}
int64_t __divdi3(int64_t a, int64_t b) {
  const uint64_t size = __udivdi3(static_cast<uint64_t>(std::llabs(a)), static_cast<uint64_t>(std::llabs(b)));
  return static_cast<int64_t>((a < 0) != (b < 0) ? 0 - size : size);
}
uint64_t __umulsidi3(uint32_t a, uint32_t b) {
  uint64_t product = 0;
  for (int i = 0; i < 32; ++i) {
    if (b >> i & 1) product += static_cast<uint64_t>(a) << i;
  }
  return product;
}
uint32_t __udivsi3(uint32_t a, uint32_t b) { return static_cast<uint32_t>(__udivdi3(a, b)); }
uint32_t __umodsi3(uint32_t a, uint32_t b) { return static_cast<uint32_t>(__umoddi3(a, b)); }
int32_t __divsi3(int32_t a, int32_t b) {
  const uint32_t size = __udivsi3(static_cast<uint32_t>(std::abs(a)), static_cast<uint32_t>(std::abs(b)));
  return static_cast<int32_t>((a < 0) != (b < 0) ? 0 - size : size);
}

// These two cut off what doesn't fit, where the ROM rounds. The tests need no more.
float __floatunsisf(uint32_t value) {
  if (value == 0) return 0;
  const int zeros = __builtin_clz(value);
  const uint32_t bits = static_cast<uint32_t>(127 + 31 - zeros) << 23 | (value << zeros << 1) >> 9;
  float out;
  memcpy(&out, &bits, sizeof out);
  return out;
}
uint32_t __fixunssfsi(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof bits);
  const int shift = static_cast<int>(bits >> 23 & 0xff) - 127 - 23;
  const uint32_t digits = (bits & 0x7fffff) | 0x800000;
  if (bits >> 31 || shift < -23) return 0;
  if (shift > 8) return UINT32_MAX;
  return shift < 0 ? digits >> -shift : digits << shift;
}
float __addsf3(float x, float y) {
  uint32_t a, b;
  memcpy(&a, &x, sizeof a);
  memcpy(&b, &y, sizeof b);
  if ((a & 0x7fffffff) < (b & 0x7fffffff)) std::swap(a, b);
  int exponent = a >> 23 & 0xff;
  const int shift = exponent - static_cast<int>(b >> 23 & 0xff);
  if ((b & 0x7f800000) == 0 || shift > 23) return a == 0 ? 0 : (memcpy(&x, &a, sizeof x), x);
  uint32_t sum = (a & 0x7fffff) | 0x800000;
  const uint32_t other = ((b & 0x7fffff) | 0x800000) >> shift;
  sum = (a ^ b) >> 31 ? sum - other : sum + other;
  if (sum == 0) return 0;
  for (; sum >= 0x1000000; sum >>= 1) ++exponent;
  for (; sum < 0x800000; sum <<= 1) --exponent;
  a = (a & 0x80000000) | static_cast<uint32_t>(exponent) << 23 | (sum & 0x7fffff);
  memcpy(&x, &a, sizeof x);
  return x;
}
}

// Different every time, and not random at all.
bool e2m::fill_random(uint8_t* out, size_t size) {
  static uint8_t next = 1;
  for (size_t i = 0; i < size; ++i) out[i] = next += 89;
  return true;
}
