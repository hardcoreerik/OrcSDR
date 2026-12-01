// Host tests for the talkgroup name table (dv_names.hpp).
#include <cstdio>
#include <cstring>
#include <string>

#include "dv_names.hpp"

using namespace orcsdr::dv_names;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)

int main() {
  {  // profile.cfg talkgroup lines; everything else is ignored
    const char* cfg = "version=2\r\nsystem_name=Example\r\ntalkgroup=20391,Firecom 1 Eugene Springfield\r\ntalkgroup=20392, Firecom 2 \n# talkgroup=1,no\ncontrol_channel_hz=453925000\ntalkgroup=0,zero\ntalkgroup=abc,bad\ntalkgroup=5\n";
    CHECK(reserve(count_lines(cfg, std::strlen(cfg))));
    CHECK(parse_profile_cfg(cfg, std::strlen(cfg)) == 2);
    finalize();
    CHECK(count() == 2);
    CHECK(find(20391) && std::strcmp(find(20391), "Firecom 1 Eugene Springfield") == 0);
    CHECK(find(20392) && std::strcmp(find(20392), "Firecom 2") == 0);     // surrounding blanks trimmed
    CHECK(find(20393) == nullptr && find(0) == nullptr);
    clear();
  }
  {  // csv: header skipped, quoted label with a comma, extra columns ignored, last duplicate wins, non-ASCII replaced, long label cut
    const char* csv = "id,label,category,flags\n12345,Example Fire Dispatch,fire,\n12346,\"Police, Dispatch\",law,enc\n12345,Example Fire Dispatch 2,fire,\n12347,caf\xc3\xa9,x,\n"
                      "12348,0123456789012345678901234567890123456789,x,\n; comment\n\n99999999999,toolarge\n";
    CHECK(reserve(count_lines(csv, std::strlen(csv))));
    CHECK(parse_talkgroup_csv(csv, std::strlen(csv)) == 5);
    finalize();
    CHECK(count() == 4);
    CHECK(std::strcmp(find(12345), "Example Fire Dispatch 2") == 0);
    CHECK(std::strcmp(find(12346), "Police, Dispatch") == 0);
    CHECK(std::strcmp(find(12347), "caf??") == 0);
    CHECK(std::strlen(find(12348)) == kLabelBytes - 1);
    clear();
  }
  {  // thousands of entries: every one is found, near misses are not
    std::string csv = "id,label\n";
    for (int i = 1; i <= 20000; ++i) { csv += std::to_string(i * 3); csv += ",TG "; csv += std::to_string(i * 3); csv += "\n"; }
    CHECK(reserve(count_lines(csv.c_str(), csv.size())));
    CHECK(parse_talkgroup_csv(csv.c_str(), csv.size()) == 20000);
    finalize();
    CHECK(count() == 20000);
    bool ok = true;
    for (int i = 1; i <= 20000; ++i) { const char* l = find(i * 3); char want[32]; std::snprintf(want, sizeof(want), "TG %d", i * 3); if (!l || std::strcmp(l, want) != 0) ok = false; if (find(i * 3 + 1)) ok = false; }
    CHECK(ok);
    clear();
  }
  {  // nothing loaded: no names, no crash
    CHECK(find(20391) == nullptr && count() == 0);
    add(5, "x", 1);                                                          // no table: ignored
    CHECK(count() == 0);
  }
  std::printf(g_fail ? "dv_names_tests: %d FAILED\n" : "dv_names_tests: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}
