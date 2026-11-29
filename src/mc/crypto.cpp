#include "crypto.h"

#include <string.h>

#ifdef ARDUINO
// ---------------------------------------------------------------- ESP32 / mbedTLS
#include <esp_system.h>
#if __has_include(<esp_random.h>)
#include <esp_random.h>
#endif
#include <mbedtls/aes.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha1.h>
#include <mbedtls/version.h>

Cfb8::Cfb8() : ctx_(nullptr), enc_(true), ready_(false) {}
Cfb8::~Cfb8() {
  if (ctx_) {
    mbedtls_aes_free((mbedtls_aes_context*)ctx_);
    delete (mbedtls_aes_context*)ctx_;
  }
}
void Cfb8::init(const uint8_t key[16], bool encrypt) {
  if (!ctx_) {
    ctx_ = new mbedtls_aes_context;
    mbedtls_aes_init((mbedtls_aes_context*)ctx_);
  }
  // CFB mode always uses the AES *encrypt* key schedule.
  mbedtls_aes_setkey_enc((mbedtls_aes_context*)ctx_, key, 128);
  memcpy(iv_, key, 16);
  enc_ = encrypt;
  ready_ = true;
}
void Cfb8::process(uint8_t* data, size_t len) {
  if (!ready_ || !len) return;
#ifdef MBEDTLS_CIPHER_MODE_CFB
  mbedtls_aes_crypt_cfb8((mbedtls_aes_context*)ctx_, enc_ ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, len, iv_,
                         data, data);
#else
  uint8_t tmp[16];
  for (size_t i = 0; i < len; i++) {
    mbedtls_aes_crypt_ecb((mbedtls_aes_context*)ctx_, MBEDTLS_AES_ENCRYPT, iv_, tmp);
    uint8_t in = data[i];
    uint8_t outb = in ^ tmp[0];
    data[i] = outb;
    memmove(iv_, iv_ + 1, 15);
    iv_[15] = enc_ ? outb : in;
  }
#endif
}

void cryptoRandom(uint8_t* buf, size_t len) { esp_fill_random(buf, len); }

static int rngCb(void*, unsigned char* out, size_t len) {
  esp_fill_random(out, len);
  return 0;
}

bool rsaEncryptPkcs1(const uint8_t* der, size_t derLen, const uint8_t* in, size_t inLen, std::vector<uint8_t>& out) {
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  bool ok = false;
  if (mbedtls_pk_parse_public_key(&pk, der, derLen) == 0) {
    out.assign(512, 0);
    size_t olen = 0;
    if (mbedtls_pk_encrypt(&pk, in, inLen, out.data(), &olen, out.size(), rngCb, nullptr) == 0) {
      out.resize(olen);
      ok = true;
    }
  }
  mbedtls_pk_free(&pk);
  return ok;
}

static void sha1(const std::string& a, const uint8_t* b, size_t bl, const uint8_t* c, size_t cl, uint8_t out[20]) {
  mbedtls_sha1_context ctx;
  mbedtls_sha1_init(&ctx);
#if MBEDTLS_VERSION_MAJOR >= 3
  mbedtls_sha1_starts(&ctx);
  mbedtls_sha1_update(&ctx, (const unsigned char*)a.data(), a.size());
  mbedtls_sha1_update(&ctx, b, bl);
  mbedtls_sha1_update(&ctx, c, cl);
  mbedtls_sha1_finish(&ctx, out);
#else
  mbedtls_sha1_starts_ret(&ctx);
  mbedtls_sha1_update_ret(&ctx, (const unsigned char*)a.data(), a.size());
  mbedtls_sha1_update_ret(&ctx, b, bl);
  mbedtls_sha1_update_ret(&ctx, c, cl);
  mbedtls_sha1_finish_ret(&ctx, out);
#endif
  mbedtls_sha1_free(&ctx);
}

#else
// ---------------------------------------------------------------- PC / OpenSSL (tests)
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/x509.h>

Cfb8::Cfb8() : ctx_(nullptr), enc_(true), ready_(false) {}
Cfb8::~Cfb8() {
  if (ctx_) EVP_CIPHER_CTX_free((EVP_CIPHER_CTX*)ctx_);
}
void Cfb8::init(const uint8_t key[16], bool encrypt) {
  if (!ctx_) ctx_ = EVP_CIPHER_CTX_new();
  EVP_CipherInit_ex((EVP_CIPHER_CTX*)ctx_, EVP_aes_128_cfb8(), nullptr, key, key, encrypt ? 1 : 0);
  enc_ = encrypt;
  ready_ = true;
}
void Cfb8::process(uint8_t* data, size_t len) {
  if (!ready_ || !len) return;
  int outl = 0;
  EVP_CipherUpdate((EVP_CIPHER_CTX*)ctx_, data, &outl, data, (int)len);
}

void cryptoRandom(uint8_t* buf, size_t len) { RAND_bytes(buf, (int)len); }

bool rsaEncryptPkcs1(const uint8_t* der, size_t derLen, const uint8_t* in, size_t inLen, std::vector<uint8_t>& out) {
  const unsigned char* p = der;
  EVP_PKEY* key = d2i_PUBKEY(nullptr, &p, (long)derLen);
  if (!key) return false;
  EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new(key, nullptr);
  bool ok = false;
  size_t olen = 0;
  if (ctx && EVP_PKEY_encrypt_init(ctx) > 0 && EVP_PKEY_CTX_set_rsa_padding(ctx, 1 /*RSA_PKCS1_PADDING*/) > 0 &&
      EVP_PKEY_encrypt(ctx, nullptr, &olen, in, inLen) > 0) {
    out.assign(olen, 0);
    if (EVP_PKEY_encrypt(ctx, out.data(), &olen, in, inLen) > 0) {
      out.resize(olen);
      ok = true;
    }
  }
  EVP_PKEY_CTX_free(ctx);
  EVP_PKEY_free(key);
  return ok;
}

static void sha1(const std::string& a, const uint8_t* b, size_t bl, const uint8_t* c, size_t cl, uint8_t out[20]) {
  SHA_CTX ctx;
  SHA1_Init(&ctx);
  SHA1_Update(&ctx, a.data(), a.size());
  SHA1_Update(&ctx, b, bl);
  SHA1_Update(&ctx, c, cl);
  SHA1_Final(out, &ctx);
}
#endif

std::string minecraftServerHash(const std::string& serverId, const uint8_t* secret, size_t secretLen,
                                const uint8_t* pubKey, size_t pubKeyLen) {
  uint8_t h[20];
  sha1(serverId, secret, secretLen, pubKey, pubKeyLen, h);
  bool neg = h[0] & 0x80;
  if (neg) {  // two's complement
    bool carry = true;
    for (int i = 19; i >= 0; i--) {
      h[i] = ~h[i];
      if (carry) {
        h[i]++;
        carry = (h[i] == 0);
      }
    }
  }
  static const char* hex = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < 20; i++) {
    s += hex[h[i] >> 4];
    s += hex[h[i] & 15];
  }
  size_t nz = s.find_first_not_of('0');
  s = (nz == std::string::npos) ? "0" : s.substr(nz);
  return neg ? "-" + s : s;
}
