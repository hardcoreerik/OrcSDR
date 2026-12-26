// Host test: g++ -std=c++17 -I ../ui gsl3680_report_tests.cpp
#include "gsl3680_report.hpp"

#include <cstdio>
#include <cstdlib>

using namespace orcsdr::gsl3680;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main() {
  Contact c[5];
  const uint8_t none[24] = {};
  CHECK(decode(none, 5, c) == 0);

  const uint8_t two[24] = {2, 0, 0, 0, 0x34, 0x02, 0x78, 0x15, 0x01, 0x00, 0xFF, 0x0F};
  CHECK(decode(two, 5, c) == 2);
  CHECK(c[0].across == 0x234 && c[0].down == 0x578);  // the high nibble of the second word is a contact id
  CHECK(c[1].across == 1 && c[1].down == 0xFFF);

  const uint8_t flagged[24] = {2, 0, 0, 0, 0x34, 0x12, 0x78, 0x05, 0x07, 0x00, 0x08, 0x00};
  CHECK(decode(flagged, 5, c) == 1);  // the flagged contact is dropped, the next one kept
  CHECK(c[0].across == 7 && c[0].down == 8);

  const uint8_t more_than_buffer[24] = {10};
  CHECK(decode(more_than_buffer, 5, c) == 5);
  const uint8_t garbage[24] = {0xFF, 0xFF};
  CHECK(decode(garbage, 5, c) == 0);
  std::printf("gsl3680_report_tests: PASS\n");
}
