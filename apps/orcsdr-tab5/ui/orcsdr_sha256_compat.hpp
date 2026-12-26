#pragma once
// ESP-IDF 6.1 / mbedTLS 4 removed the public <mbedtls/sha256.h> legacy API.
// This shim keeps OrcSDR's existing SHA-256 call sites working on top of
// the PSA Crypto hash API. The orcsdr_ prefix avoids colliding with the
// private TF-PSA sha256 declarations some IDF headers pull in transitively.
// Only SHA-256 (is224 == 0) is supported, which is all OrcSDR uses.
#include <cstddef>
#include <cstdint>

#include <psa/crypto.h>

struct orcsdr_sha256_context {
  psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
  bool active = false;
};

static inline void orcsdr_sha256_init(orcsdr_sha256_context* ctx) {
  if (ctx) {
    ctx->op = PSA_HASH_OPERATION_INIT;
    ctx->active = false;
  }
}

static inline int orcsdr_sha256_starts(orcsdr_sha256_context* ctx, int is224) {
  if (!ctx || is224 != 0) return -1;
  if (psa_crypto_init() != PSA_SUCCESS) return -1;
  ctx->op = PSA_HASH_OPERATION_INIT;
  if (psa_hash_setup(&ctx->op, PSA_ALG_SHA_256) != PSA_SUCCESS) return -1;
  ctx->active = true;
  return 0;
}

static inline int orcsdr_sha256_update(orcsdr_sha256_context* ctx,
                                        const uint8_t* input, size_t ilen) {
  if (!ctx || !ctx->active) return -1;
  return psa_hash_update(&ctx->op, input, ilen) == PSA_SUCCESS ? 0 : -1;
}

static inline int orcsdr_sha256_finish(orcsdr_sha256_context* ctx,
                                        uint8_t output[32]) {
  if (!ctx || !ctx->active || !output) return -1;
  size_t out_len = 0;
  const psa_status_t status =
      psa_hash_finish(&ctx->op, output, 32, &out_len);
  ctx->active = false;
  return (status == PSA_SUCCESS && out_len == 32) ? 0 : -1;
}

static inline void orcsdr_sha256_free(orcsdr_sha256_context* ctx) {
  if (ctx && ctx->active) {
    psa_hash_abort(&ctx->op);
    ctx->active = false;
  }
}

static inline int orcsdr_sha256(const uint8_t* input, size_t ilen,
                                 uint8_t output[32], int is224) {
  if (!output || is224 != 0 || (!input && ilen != 0)) return -1;
  if (psa_crypto_init() != PSA_SUCCESS) return -1;
  size_t out_len = 0;
  const psa_status_t status =
      psa_hash_compute(PSA_ALG_SHA_256, input, ilen, output, 32, &out_len);
  return (status == PSA_SUCCESS && out_len == 32) ? 0 : -1;
}

// HMAC-SHA256 via PSA (mbedtls_md_hmac became a private identifier in
// mbedTLS 4). Returns 0 on success, matching the old call-site convention.
static inline int orcsdr_hmac_sha256(const uint8_t* key, size_t key_len,
                                     const uint8_t* input, size_t ilen,
                                     uint8_t output[32]) {
  if (!key || key_len == 0 || !output || (!input && ilen != 0)) return -1;
  if (psa_crypto_init() != PSA_SUCCESS) return -1;
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));
  psa_key_id_t key_id = PSA_KEY_ID_NULL;
  psa_status_t status = psa_import_key(&attributes, key, key_len, &key_id);
  psa_reset_key_attributes(&attributes);
  if (status != PSA_SUCCESS) return -1;
  size_t out_len = 0;
  status = psa_mac_compute(key_id, PSA_ALG_HMAC(PSA_ALG_SHA_256), input, ilen,
                           output, 32, &out_len);
  psa_destroy_key(key_id);
  return (status == PSA_SUCCESS && out_len == 32) ? 0 : -1;
}
