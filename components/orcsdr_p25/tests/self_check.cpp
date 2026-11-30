#include <orcsdr_p25/p25_decoder_core.hpp>

int main() {
  return orcsdr::p25core::self_check() ? 0 : 1;
}
