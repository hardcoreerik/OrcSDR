#pragma once
#include "secure_frame.hpp"
#if defined(__has_include) && __has_include(<esp_idf_version.h>)
#include <esp_idf_version.h>
#endif
#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6,0,0)
// ESP-IDF 6 / mbedTLS 4 removed the public legacy aes/ecdh/gcm headers;
// PSA Crypto is the supported interface there. OrcDial Arduino firmware and
// the host tests still build against mbedTLS 3.6 and keep the legacy
// implementation below. Wire formats (CMAC, ECDH point/shared secret, GCM
// tag) are identical on both paths.
#define ORC_SECURE_USE_PSA 1
#include <mbedtls/md.h>
#include <psa/crypto.h>
#else
#include <mbedtls/aes.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#endif

namespace orc::secure {
#ifdef ORC_SECURE_USE_PSA
inline void wipe(void* p,size_t n) { volatile uint8_t* v=static_cast<volatile uint8_t*>(p);while(n--)*v++=0; }
namespace detail {
inline psa_key_id_t import_aes_key(const uint8_t* key,size_t bits,psa_algorithm_t alg) {
  if(psa_crypto_init()!=PSA_SUCCESS)return PSA_KEY_ID_NULL;
  psa_key_attributes_t attr=PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attr,PSA_KEY_TYPE_AES);
  psa_set_key_bits(&attr,bits);
  psa_set_key_usage_flags(&attr,PSA_KEY_USAGE_ENCRYPT|PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&attr,alg);
  psa_key_id_t id=PSA_KEY_ID_NULL;
  const psa_status_t status=psa_import_key(&attr,key,bits/8,&id);
  psa_reset_key_attributes(&attr);
  return status==PSA_SUCCESS?id:PSA_KEY_ID_NULL;
}
// Single-block AES-ECB encrypt, the primitive the RFC 4493 CMAC below and
// the CTR-DRBG in secure_runtime.hpp are built on.
inline bool aes_ecb_encrypt(psa_key_id_t key,const uint8_t in[16],uint8_t out[16]) {
  size_t n=0;
  return psa_cipher_encrypt(key,PSA_ALG_ECB_NO_PADDING,in,16,out,16,&n)==PSA_SUCCESS && n==16;
}
} // namespace detail
#else
inline void wipe(void* p,size_t n) { mbedtls_platform_zeroize(p,n); }
#endif
// RFC 4493 CMAC using AES: Arduino's bundled mbedTLS disables its
// cipher-CMAC wrapper. This avoids changing either firmware's library config.
inline bool cmac(const uint8_t key[16],const uint8_t* data,size_t n,uint8_t out[16]) {
#ifdef ORC_SECURE_USE_PSA
  const psa_key_id_t aes=detail::import_aes_key(key,128,PSA_ALG_ECB_NO_PADDING);
  bool ok=aes!=PSA_KEY_ID_NULL;
#else
  mbedtls_aes_context aes;mbedtls_aes_init(&aes);
  bool ok=mbedtls_aes_setkey_enc(&aes,key,128)==0;
#endif
  uint8_t k[16]{},x[16]{},block[16]{};
#ifdef ORC_SECURE_USE_PSA
  if(ok) ok=detail::aes_ecb_encrypt(aes,k,k);
#else
  if(ok) ok=mbedtls_aes_crypt_ecb(&aes,MBEDTLS_AES_ENCRYPT,k,k)==0;
#endif
  auto shift=[](uint8_t* v) { const bool high=v[0]&128;for(int i=0;i<15;++i) v[i]=uint8_t((v[i]<<1)|(v[i+1]>>7));v[15]<<=1;if(high)v[15]^=0x87; };
  shift(k);const bool complete=n && !(n%16);if(!complete) shift(k);
  const size_t blocks=n?(n+15)/16:1;
  for(size_t b=0;ok && b<blocks;++b) {
    std::memset(block,0,16);size_t length=n-b*16;if(length>16)length=16;
    if(length)std::memcpy(block,data+b*16,length);
    if(b+1==blocks) { if(!complete) block[length]=0x80;for(int j=0;j<16;++j)block[j]^=k[j]; }
    for(int j=0;j<16;++j) block[j]^=x[j];
#ifdef ORC_SECURE_USE_PSA
    ok=detail::aes_ecb_encrypt(aes,block,x);
#else
    ok=mbedtls_aes_crypt_ecb(&aes,MBEDTLS_AES_ENCRYPT,block,x)==0;
#endif
  }
  if(ok)std::memcpy(out,x,16);else std::memset(out,0,16);
  wipe(k,16);wipe(x,16);wipe(block,16);
#ifdef ORC_SECURE_USE_PSA
  if(aes!=PSA_KEY_ID_NULL)psa_destroy_key(aes);
#else
  mbedtls_aes_free(&aes);
#endif
  return ok;
}
// Bluetooth Core Vol 3 Part H 2.2.6-2.2.9. Inputs are MSB-first octets,
// unlike the little-endian fragment/control serialization.
inline bool f4(const uint8_t u[32],const uint8_t v[32],const uint8_t x[16],uint8_t z,uint8_t out[16]) {
  uint8_t m[65];std::memcpy(m,u,32);std::memcpy(m+32,v,32);m[64]=z;return cmac(x,m,sizeof m,out);
}
inline bool f5(const uint8_t w[32],const uint8_t n1[16],const uint8_t n2[16],const uint8_t a1[7],const uint8_t a2[7],uint8_t mac[16],uint8_t ltk[16]) {
  const uint8_t salt[16]={0x6c,0x88,0x83,0x91,0xaa,0xf5,0xa5,0x38,0x60,0x37,0x0b,0xdb,0x5a,0x60,0x83,0xbe};
  uint8_t t[16]{},m[53]={0,'b','t','l','e'};std::memcpy(m+5,n1,16);std::memcpy(m+21,n2,16);
  std::memcpy(m+37,a1,7);std::memcpy(m+44,a2,7);m[51]=1;m[52]=0;
  bool ok=cmac(salt,w,32,t)&&cmac(t,m,sizeof m,mac);m[0]=1;ok=ok&&cmac(t,m,sizeof m,ltk);wipe(t,16);return ok;
}
inline bool f6(const uint8_t w[16],const uint8_t n1[16],const uint8_t n2[16],const uint8_t r[16],const uint8_t io[3],const uint8_t a1[7],const uint8_t a2[7],uint8_t out[16]) {
  uint8_t m[65];std::memcpy(m,n1,16);std::memcpy(m+16,n2,16);std::memcpy(m+32,r,16);std::memcpy(m+48,io,3);std::memcpy(m+51,a1,7);std::memcpy(m+58,a2,7);return cmac(w,m,sizeof m,out);
}
inline bool g2(const uint8_t u[32],const uint8_t v[32],const uint8_t x[16],const uint8_t y[16],uint32_t& code) {
  uint8_t m[80],out[16];std::memcpy(m,u,32);std::memcpy(m+32,v,32);std::memcpy(m+64,y,16);
  if(!cmac(x,m,sizeof m,out))return false;
  code=((uint32_t(out[12])<<24)|(uint32_t(out[13])<<16)|(uint32_t(out[14])<<8)|out[15])%1000000;return true;
}
inline bool hmac(const uint8_t* key,size_t kn,const uint8_t* p,size_t n,uint8_t out[32]) {
#ifdef ORC_SECURE_USE_PSA
  // mbedtls_md_hmac is a private identifier in mbedTLS 4; PSA MAC instead.
  if(psa_crypto_init()!=PSA_SUCCESS)return false;
  psa_key_attributes_t attr=PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attr,PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&attr,PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&attr,PSA_ALG_HMAC(PSA_ALG_SHA_256));
  psa_key_id_t id=PSA_KEY_ID_NULL;
  psa_status_t status=psa_import_key(&attr,key,kn,&id);
  psa_reset_key_attributes(&attr);
  if(status!=PSA_SUCCESS)return false;
  size_t out_n=0;
  status=psa_mac_compute(id,PSA_ALG_HMAC(PSA_ALG_SHA_256),p,n,out,32,&out_n);
  psa_destroy_key(id);
  return status==PSA_SUCCESS && out_n==32;
#else
  const auto* info=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  return info && mbedtls_md_hmac(info,key,kn,p,n,out)==0;
#endif
}
#ifdef ORC_SECURE_USE_PSA
class KeyAgreement {
 public:
  KeyAgreement()=default;
  ~KeyAgreement() {clear();}
  KeyAgreement(const KeyAgreement&)=delete;KeyAgreement& operator=(const KeyAgreement&)=delete;
  bool generate(int (*rng)(void*,unsigned char*,size_t),void* context,uint8_t out[65]) {
    clear();
    if(psa_crypto_init()!=PSA_SUCCESS)return false;
    // Draw the private scalar from the caller's RNG (the boot-seeded DRBG)
    // rather than the platform RNG, preserving the P4 entropy design: SAR
    // entropy is only guaranteed while prepare_entropy() runs.
    static constexpr uint8_t order[32]={0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xbc,0xe6,0xfa,0xad,0xa7,0x17,0x9e,0x84,0xf3,0xb9,0xca,0xc2,0xfc,0x63,0x25,0x51};
    uint8_t scalar[32];
    for(int attempt=0;attempt<16;++attempt) {
      if(rng(context,scalar,sizeof scalar)!=0)break;
      bool zero=true,below=false;
      for(int i=0;i<32;++i){zero=zero&&scalar[i]==0;if(!below&&scalar[i]!=order[i])below=scalar[i]<order[i];}
      if(zero||!below)continue;
      psa_key_attributes_t attr=PSA_KEY_ATTRIBUTES_INIT;
      psa_set_key_type(&attr,PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
      psa_set_key_bits(&attr,256);
      psa_set_key_usage_flags(&attr,PSA_KEY_USAGE_DERIVE);
      psa_set_key_algorithm(&attr,PSA_ALG_ECDH);
      const psa_status_t status=psa_import_key(&attr,scalar,sizeof scalar,&private_);
      psa_reset_key_attributes(&attr);
      if(status!=PSA_SUCCESS)break;
      size_t n=0;
      const bool ok=psa_export_public_key(private_,out,65,&n)==PSA_SUCCESS && n==65 && out[0]==4;
      wipe(scalar,sizeof scalar);
      if(!ok)clear();
      return ok;
    }
    wipe(scalar,sizeof scalar);
    return false;
  }
  bool derive(const uint8_t in[65],int (*)(void*,unsigned char*,size_t),void*,uint8_t out[32]) {
    // PSA validates the peer point is on the curve, as ecp_check_pubkey did.
    size_t n=0;
    const bool ok=in[0]==4 && private_!=PSA_KEY_ID_NULL &&
      psa_raw_key_agreement(PSA_ALG_ECDH,private_,in,65,out,32,&n)==PSA_SUCCESS && n==32;
    if(!ok)wipe(out,32);
    return ok;
  }
  void clear() {if(private_!=PSA_KEY_ID_NULL){psa_destroy_key(private_);private_=PSA_KEY_ID_NULL;}}
 private: psa_key_id_t private_=PSA_KEY_ID_NULL;
};
inline bool gcm(bool encrypt,const uint8_t key[32],const uint8_t nonce[12],const uint8_t* aad,size_t an,
                const uint8_t* in,size_t n,uint8_t* out,uint8_t tag[16]) {
  const psa_key_id_t id=detail::import_aes_key(key,256,PSA_ALG_GCM);
  if(id==PSA_KEY_ID_NULL)return false;
  psa_aead_operation_t op=PSA_AEAD_OPERATION_INIT;
  psa_status_t status=encrypt?psa_aead_encrypt_setup(&op,id,PSA_ALG_GCM)
                              :psa_aead_decrypt_setup(&op,id,PSA_ALG_GCM);
  if(status==PSA_SUCCESS)status=psa_aead_set_nonce(&op,nonce,12);
  if(status==PSA_SUCCESS && an)status=psa_aead_update_ad(&op,aad,an);
  size_t out_n=0,tail_n=0,tag_n=0;
  if(status==PSA_SUCCESS)status=psa_aead_update(&op,in,n,out,n,&out_n);
  if(status==PSA_SUCCESS && encrypt)status=psa_aead_finish(&op,out+out_n,n-out_n,&tail_n,tag,16,&tag_n);
  if(status==PSA_SUCCESS && !encrypt)status=psa_aead_verify(&op,out+out_n,n-out_n,&tail_n,tag,16);
  if(status!=PSA_SUCCESS)psa_aead_abort(&op);
  psa_destroy_key(id);
  const bool ok=status==PSA_SUCCESS && out_n+tail_n==n && (!encrypt || tag_n==16);
  if(!ok && !encrypt)wipe(out,n);
  return ok;
}
#else
class KeyAgreement {
 public:
  KeyAgreement() {mbedtls_ecp_group_init(&group_);mbedtls_mpi_init(&private_);mbedtls_ecp_point_init(&public_);}
  ~KeyAgreement() {mbedtls_ecp_group_free(&group_);mbedtls_mpi_free(&private_);mbedtls_ecp_point_free(&public_);}
  KeyAgreement(const KeyAgreement&)=delete;KeyAgreement& operator=(const KeyAgreement&)=delete;
  bool generate(int (*rng)(void*,unsigned char*,size_t),void* context,uint8_t out[65]) {
    mbedtls_mpi_free(&private_);mbedtls_mpi_init(&private_);
    size_t n=0;
    return mbedtls_ecp_group_load(&group_,MBEDTLS_ECP_DP_SECP256R1)==0 &&
      mbedtls_ecp_gen_keypair(&group_,&private_,&public_,rng,context)==0 &&
      mbedtls_ecp_point_write_binary(&group_,&public_,MBEDTLS_ECP_PF_UNCOMPRESSED,&n,out,65)==0 && n==65;
  }
  bool derive(const uint8_t in[65],int (*rng)(void*,unsigned char*,size_t),void* context,uint8_t out[32]) {
    mbedtls_ecp_point q;mbedtls_ecp_point_init(&q);mbedtls_mpi z;mbedtls_mpi_init(&z);
    bool ok=in[0]==4 && mbedtls_ecp_point_read_binary(&group_,&q,in,65)==0 &&
      mbedtls_ecp_check_pubkey(&group_,&q)==0 && mbedtls_ecdh_compute_shared(&group_,&z,&q,&private_,rng,context)==0 &&
      mbedtls_mpi_write_binary(&z,out,32)==0;
    mbedtls_ecp_point_free(&q);mbedtls_mpi_free(&z);if(!ok)wipe(out,32);return ok;
  }
  void clear() {mbedtls_mpi_free(&private_);mbedtls_mpi_init(&private_);}
 private: mbedtls_ecp_group group_;mbedtls_mpi private_;mbedtls_ecp_point public_;
};
inline bool gcm(bool encrypt,const uint8_t key[32],const uint8_t nonce[12],const uint8_t* aad,size_t an,
                const uint8_t* in,size_t n,uint8_t* out,uint8_t tag[16]) {
  mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
  int result=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256);
  if(!result)result=encrypt?mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,n,nonce,12,aad,an,in,out,16,tag):
    mbedtls_gcm_auth_decrypt(&ctx,n,nonce,12,aad,an,tag,16,in,out);
  mbedtls_gcm_free(&ctx);if(result && !encrypt)wipe(out,n);return result==0;
}
#endif
} // namespace orc::secure
