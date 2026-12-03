#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "pocsag_scan_list.hpp"

using namespace orcsdr::pocsag_scan_list;

namespace {
[[noreturn]] void fail(const char* expression, int line) {
  std::fprintf(stderr, "FAIL line=%d check=%s\n", line, expression);
  std::exit(1);
}
#define CHECK(expression) do { if (!(expression)) fail(#expression, __LINE__); } while (false)

constexpr uint32_t kMin = 24000000u, kMax = 1766000000u;

Result run(const char* text, std::vector<uint32_t>* out, size_t capacity = 256) {
  out->assign(capacity, 0);
  return parse(text, std::strlen(text), out->data(), capacity, kMin, kMax);
}
}  // namespace

int main() {
  std::vector<uint32_t> v;
  {  // plain Hz, comments, blank lines, CRLF
    Result r = run("# list\r\n152007500\r\n\r\n  158100000 ; tail\r\n", &v);
    CHECK(r.count == 2 && v[0] == 152007500u && v[1] == 158100000u && r.lines_rejected == 0);
  }
  {  // a MHz figure is MHz, not 152 Hz
    Result r = run("152.0075\n931.0125\n", &v);
    CHECK(r.count == 2 && v[0] == 152007500u && v[1] == 931012500u);
  }
  {  // the 931 MHz paging band of 47 CFR 22.531: 931.0125 to 931.9875 in 25 kHz steps is 40 channels
    Result r = run("931.0125-931.9875/25k\n", &v);
    CHECK(r.count == 40 && v[0] == 931012500u && v[39] == 931987500u && v[1] - v[0] == 25000u);
  }
  {  // step forms: kHz with a suffix, decimal kHz, plain Hz
    Result r = run("148.0125-148.0625/25k\n", &v);
    CHECK(r.count == 3 && v[2] == 148062500u);
    r = run("460.000-460.0375/12.5k\n", &v);
    CHECK(r.count == 4 && v[1] == 460012500u);
    r = run("460000000-460050000/25000\n", &v);
    CHECK(r.count == 3);
  }
  {  // dwell
    Result r = run("dwell_ms=6000\n152007500\n", &v);
    CHECK(r.dwell_ms == 6000u && r.count == 1);
    r = run("dwell_ms=10\n152007500\n", &v);
    CHECK(r.dwell_ms == kDefaultDwellMs && r.lines_rejected == 1);
    r = run("152007500\n", &v);
    CHECK(r.dwell_ms == kDefaultDwellMs);
  }
  {  // duplicates and ranges that overlap a listed channel
    Result r = run("931.0125\n931.0125-931.0375/25k\n", &v);
    CHECK(r.count == 2 && r.duplicates == 1);
  }
  {  // bad lines are counted and never become another frequency
    Result r = run("abc\n152.\n152.0075.1\n931-930/25k\n931-932\n931-932/0\n931-932/500\n12.5\n5\n1766000001\n", &v);
    CHECK(r.count == 0 && r.lines_rejected == 10);
  }
  {  // capacity: the list fills, later lines are not added, nothing overruns
    Result r = run("931.0125-931.9875/25k\n", &v, 10);
    CHECK(r.count == 10 && r.full && v[9] == 931237500u);
  }
  {  // no trailing newline, tabs
    Result r = run("\t152007500\t", &v);
    CHECK(r.count == 1);
    r = run("152007500", &v);
    CHECK(r.count == 1);
  }
  {  // a dwell line after a list that filled up still applies
    Result r = run("931.0125-931.9875/25k\ndwell_ms=6000\n", &v, 10);
    CHECK(r.count == 10 && r.full && r.dwell_ms == 6000u);
  }
  {  // a file cut at the read limit loses its cut line instead of gaining another frequency
    const char* text = "152007500\n152.00";
    CHECK(complete_lines(text, std::strlen(text)) == 10);
    CHECK(complete_lines("152.00", 6) == 0);
    CHECK(complete_lines("152007500\n", 10) == 10);
  }
  {  // short reads are continued; a read that stops making progress, or fails, ends the window
    const char* text = "152007500\ndwell_ms=6000\n";
    const size_t size = std::strlen(text);
    char window[64];
    size_t at = 0;
    auto pieces = [&](char* to, size_t n) {
      const size_t step = n < 4 ? n : 4;
      std::memcpy(to, text + at, step);
      at += step;
      return step;
    };
    CHECK(read_window(window, size, pieces) == size && std::memcmp(window, text, size) == 0);
    at = 0;
    auto stalls = [&](char* to, size_t n) { return at >= 8 ? size_t{0} : pieces(to, n); };
    CHECK(read_window(window, size, stalls) == 8);
    CHECK(read_window(window, size, [](char*, size_t) { return -1; }) == 0);
  }
  std::puts("pocsag_scan_list_tests: all checks passed");
  return 0;
}
