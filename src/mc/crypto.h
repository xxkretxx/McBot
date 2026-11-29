// Crypto needed by the Minecraft login: AES-128-CFB8, RSA PKCS#1 v1.5, SHA-1.
// ESP32 build uses mbedTLS (built into the core), PC test build uses OpenSSL.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

class Cfb8 {
 public:
  Cfb8();
  ~Cfb8();
  void init(const uint8_t key[16], bool encrypt);
  void process(uint8_t* data, size_t len);  // in place
 private:
  void* ctx_;
  uint8_t iv_[16];
  bool enc_;
  bool ready_;
};

void cryptoRandom(uint8_t* buf, size_t len);

// Encrypt data with an RSA public key given as DER SubjectPublicKeyInfo.
bool rsaEncryptPkcs1(const uint8_t* der, size_t derLen, const uint8_t* in, size_t inLen,
                     std::vector<uint8_t>& out);

// Minecraft "server hash": SHA1(serverId + secret + pubkey) as signed hex (Java BigInteger style).
std::string minecraftServerHash(const std::string& serverId, const uint8_t* secret, size_t secretLen,
                                const uint8_t* pubKey, size_t pubKeyLen);
