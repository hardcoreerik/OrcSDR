#pragma once
#include <cstddef>
inline int mbedtls_base64_encode(unsigned char*, size_t, size_t* out_length, const unsigned char*, size_t) {
  *out_length = 0;
  return 0;
}
