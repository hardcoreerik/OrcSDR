#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "pocsag_store.hpp"

namespace {

[[noreturn]] void fail(const char* expression, int line) {
  std::fprintf(stderr, "FAIL line=%d check=%s\n", line, expression);
  std::exit(1);
}

#define CHECK(expression) \
  do { if (!(expression)) fail(#expression, __LINE__); } while (false)

void test_self_check() {
  CHECK(orcsdr::pocsag_store::Table::self_check());
}

void test_reset_clears_table() {
  using namespace orcsdr::pocsag_store;
  Table table;
  table.record_hit(7, 100);
  table.record_hit(8, 200);
  CHECK(table.count() == 2);
  table.reset();
  CHECK(table.count() == 0);
  CHECK(table.find(7) < 0);
}

void test_mute_independent_of_watch() {
  using namespace orcsdr::pocsag_store;
  Table table;
  table.record_hit(9001, 1);
  CHECK(table.set_muted(9001, true));
  CHECK(table.set_watched(9001, true));
  const Identity* identity = table.at(0);
  CHECK(identity != nullptr && identity->muted && identity->watched);
  CHECK(table.set_muted(9001, false));
  identity = table.at(0);
  CHECK(identity->muted == false && identity->watched == true);
}

void test_field_truncation_is_bounded_and_terminated() {
  using namespace orcsdr::pocsag_store;
  Table table;
  table.record_hit(1, 1);
  char long_alias[64];
  std::memset(long_alias, 'A', sizeof(long_alias) - 1);
  long_alias[sizeof(long_alias) - 1] = '\0';
  CHECK(table.set_alias(1, long_alias));
  const Identity* identity = table.at(0);
  CHECK(std::strlen(identity->alias) == kAliasLen - 1);
  CHECK(identity->alias[kAliasLen - 1] == '\0');
}

void test_retry_append_offset() {
  // '|' stands in for a line break; the comparison is byte for byte either way.
  const std::string head = "h|", rows = "row-one|row-two|";
  const auto at = [&](const std::string& file, size_t failed_at) {
    return orcsdr::pocsag_store::retry_append_offset(
        file.size(), failed_at, head.data(), head.size(), rows.data(), rows.size(),
        [&](size_t from, uint8_t* into, size_t n) { std::memcpy(into, file.data() + from, n); return true; });
  };
  CHECK(at("old|row-on", 4) == 4);   // our own partial write: overwrite it
  CHECK(at("h|row", 0) == 0);        // partial first write, header included
  const std::string replaced = "old|someone else's rows|";
  CHECK(at(replaced, 4) == replaced.size());  // replaced file: append, never overwrite
  CHECK(at("old|", 4) == 4);         // nothing was written
  CHECK(at("ol", 4) == 2);           // shorter replacement
  const std::string longer = "old|" + rows + "more|";
  CHECK(at(longer, 4) == longer.size());
}

}  // namespace

int main() {
  test_retry_append_offset();
  test_self_check();
  test_reset_clears_table();
  test_mute_independent_of_watch();
  test_field_truncation_is_bounded_and_terminated();
  std::puts("pocsag_store_tests: all checks passed");
  return 0;
}
