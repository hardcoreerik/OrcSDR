#pragma once
// Host-test stand-in for the PSA calls in orcsdr_sha256_compat.hpp. Hashing goes through the same fake digest
// and failure switches as the mbedtls stub, so expected digests in the tests match the code under test.
#include <cstddef>
#include <cstdint>

#include "../mbedtls/sha256.h"

using psa_status_t = int32_t;
using psa_algorithm_t = uint32_t;
using psa_key_id_t = uint32_t;
using psa_key_type_t = uint16_t;
using psa_key_usage_t = uint32_t;

#define PSA_SUCCESS (static_cast<psa_status_t>(0))
#define PSA_ERROR_GENERIC_ERROR (static_cast<psa_status_t>(-132))
#define PSA_ALG_SHA_256 (static_cast<psa_algorithm_t>(0x02000009))
#define PSA_ALG_HMAC(hash) (static_cast<psa_algorithm_t>(0x03800000u | ((hash) & 0xffu)))
#define PSA_KEY_TYPE_HMAC (static_cast<psa_key_type_t>(0x1100))
#define PSA_KEY_USAGE_SIGN_MESSAGE (static_cast<psa_key_usage_t>(0x400))
#define PSA_KEY_ID_NULL (static_cast<psa_key_id_t>(0))

struct psa_hash_operation_t {
  mbedtls_sha256_context sha;
};
struct psa_key_attributes_t {
  psa_key_type_t type;
};
#define PSA_HASH_OPERATION_INIT (psa_hash_operation_t{})
#define PSA_KEY_ATTRIBUTES_INIT (psa_key_attributes_t{})

inline psa_status_t psa_crypto_init() { return PSA_SUCCESS; }

inline psa_status_t psa_hash_setup(psa_hash_operation_t* op, psa_algorithm_t) {
  return mbedtls_sha256_starts(&op->sha, 0) == 0 ? PSA_SUCCESS : PSA_ERROR_GENERIC_ERROR;
}
inline psa_status_t psa_hash_update(psa_hash_operation_t* op, const uint8_t* input, size_t size) {
  return mbedtls_sha256_update(&op->sha, input, size) == 0 ? PSA_SUCCESS : PSA_ERROR_GENERIC_ERROR;
}
inline psa_status_t psa_hash_finish(psa_hash_operation_t* op, uint8_t* output, size_t capacity, size_t* size) {
  if (capacity < 32 || mbedtls_sha256_finish(&op->sha, output) != 0) return PSA_ERROR_GENERIC_ERROR;
  *size = 32;
  return PSA_SUCCESS;
}
inline psa_status_t psa_hash_abort(psa_hash_operation_t* op) {
  mbedtls_sha256_free(&op->sha);
  return PSA_SUCCESS;
}
inline psa_status_t psa_hash_compute(psa_algorithm_t alg, const uint8_t* input, size_t input_size, uint8_t* output,
                                     size_t capacity, size_t* size) {
  psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
  if (psa_hash_setup(&op, alg) != PSA_SUCCESS || psa_hash_update(&op, input, input_size) != PSA_SUCCESS)
    return PSA_ERROR_GENERIC_ERROR;
  return psa_hash_finish(&op, output, capacity, size);
}

// No host test exercises HMAC: these only let the header compile, and fail if they are ever called.
inline void psa_set_key_type(psa_key_attributes_t* attributes, psa_key_type_t type) { attributes->type = type; }
inline void psa_set_key_usage_flags(psa_key_attributes_t*, psa_key_usage_t) {}
inline void psa_set_key_algorithm(psa_key_attributes_t*, psa_algorithm_t) {}
inline void psa_reset_key_attributes(psa_key_attributes_t*) {}
inline psa_status_t psa_import_key(const psa_key_attributes_t*, const uint8_t*, size_t, psa_key_id_t*) {
  return PSA_ERROR_GENERIC_ERROR;
}
inline psa_status_t psa_mac_compute(psa_key_id_t, psa_algorithm_t, const uint8_t*, size_t, uint8_t*, size_t, size_t*) {
  return PSA_ERROR_GENERIC_ERROR;
}
inline psa_status_t psa_destroy_key(psa_key_id_t) { return PSA_SUCCESS; }
