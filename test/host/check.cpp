#include "check.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

namespace check {
namespace {

int g_failures_in_case = 0;

}  // namespace

std::vector<Case>& cases() {
  static std::vector<Case> all;
  return all;
}

void fail(const char* file, int line, const std::string& what) {
  ++g_failures_in_case;
  std::printf("  %s:%d: %s\n", file, line, what.c_str());
}

e2m::Bytes hex(const char* text) {
  e2m::Bytes out;
  int nibble = -1;
  for (const char* p = text; *p; ++p) {
    if (*p == ' ') continue;
    char digit[2] = {*p, 0};
    int v = static_cast<int>(std::strtol(digit, nullptr, 16));
    if (nibble < 0) {
      nibble = v;
    } else {
      out.push_back(static_cast<uint8_t>(nibble << 4 | v));
      nibble = -1;
    }
  }
  return out;
}

e2m::Bytes text(std::string_view s) { return e2m::Bytes(s.begin(), s.end()); }

std::string show(const e2m::Bytes& bytes) {
  std::string out;
  char buf[4];
  for (uint8_t b : bytes) {
    std::snprintf(buf, sizeof buf, "%02X ", b);
    out += buf;
  }
  return out.empty() ? "(empty)" : out;
}

std::string show(const std::string& s) { return "\"" + s + "\""; }

std::string show(e2m::Error error) { return e2m::error_name(error); }

std::string show(float value) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.9g", value);
  return buf;
}

}  // namespace check

static const char* g_running = "";

int main() {
  // An index out of range in a test throws and ends the run.
  std::set_terminate([] {
    std::printf("FAIL %s (aborted, the tests after it did not run)\n", g_running);
    std::fflush(stdout);
    std::abort();
  });
  int failed = 0;
  for (const check::Case& c : check::cases()) {
    check::g_failures_in_case = 0;
    g_running = c.name;
    c.run();
    if (check::g_failures_in_case > 0) {
      ++failed;
      std::printf("FAIL %s\n", c.name);
    }
  }
  std::printf("%zu tests, %d failed\n", check::cases().size(), failed);
  return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
