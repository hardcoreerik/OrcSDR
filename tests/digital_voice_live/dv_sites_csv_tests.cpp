// Host tests for the sites.csv control channel reader (dv_sites_csv.hpp).
#include <cstdio>
#include <cstring>
#include <string>

#include "dv_sites_csv.hpp"

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)

int main() {
  using orcsdr::dv_sites::parse_control_frequencies;
  uint32_t f[16];
  {
    const char* csv = "site,name,rfss,nac,kind,frequency_hz,source\r\n"
                      "1,Example Simulcast,1,496,control,453925000,hand\r\n"
                      "1,Example Simulcast,1,496,voice,453237500,fcc:WQXX123\r\n"
                      "1,\"Site, with comma\",1,496,control,453812500,paste\r\n"
                      "2,Dup,1,496,control,453925000,hand\r\n"
                      "2,Low,1,496,control,1000,hand\r\n"
                      "2,Bad,1,496,control,12x45,hand\r\n"
                      "2,Short,1,496\r\n"
                      "3,Hi,1,496,control,851162500,hand";
    const size_t n = parse_control_frequencies(csv, std::strlen(csv), f, 16);
    CHECK(n == 3 && f[0] == 453925000 && f[1] == 453812500 && f[2] == 851162500);
  }
  {  // thousands of rows, capped by the caller
    std::string csv = "site,name,rfss,nac,kind,frequency_hz,source\n";
    for (int i = 0; i < 5000; ++i) { csv += "1,S,1,1,control,"; csv += std::to_string(400000000 + i * 12500); csv += ",hand\n"; }
    uint32_t big[1000];
    CHECK(parse_control_frequencies(csv.c_str(), csv.size(), big, 1000) == 1000);
    CHECK(big[0] == 400000000 && big[999] == 400000000 + 999 * 12500);
  }
  CHECK(parse_control_frequencies("", 0, f, 16) == 0);
  CHECK(parse_control_frequencies("kind\n", 5, f, 16) == 0);
  std::printf(g_fail ? "dv_sites_csv_tests: %d FAILED\n" : "dv_sites_csv_tests: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}
