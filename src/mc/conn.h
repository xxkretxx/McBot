// TCP connection with Minecraft framing, compression and AES-CFB8 encryption.
// Uses BSD sockets, which exist both in ESP32 (lwIP) and on a PC.
#pragma once
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "buf.h"
#include "crypto.h"

class Conn {
 public:
  ~Conn() { close(); }
  bool connectTo(const std::string& host, uint16_t port, std::string& err, int timeoutMs = 10000);
  void close();
  bool isOpen() const { return fd_ >= 0; }

  // Sends one packet; w must contain [packet id][fields].
  bool send(const Writer& w);
  // Waits up to timeoutMs for data. Returns 1 when a packet is ready (data/len point into an internal
  // buffer that stays valid until the next poll()), 0 if nothing yet, -1 on error/closed.
  int poll(const uint8_t*& data, size_t& len, int timeoutMs);

  void setCompression(int threshold) { threshold_ = threshold; }
  void enableEncryption(const uint8_t key[16]);
  const std::string& lastError() const { return err_; }
  uint32_t skippedPackets = 0;
  uint32_t rxBytes = 0;  // total bytes received (any data = server is alive)
  // Decides if a (big) packet is worth decompressing. Unwanted ones are dropped after peeking at the id.
  std::function<bool(int id, size_t len)> want;

 private:
  bool fillBuffer(int timeoutMs, bool& got);
  int fd_ = -1;
  int threshold_ = -1;
  bool encrypted_ = false;
  Cfb8 encOut_, encIn_;
  size_t rlen_ = 0;  // bytes in the (static) receive buffer
  size_t rpos_ = 0;
  size_t skip_ = 0;  // bytes of an oversized frame still to discard
  std::string err_;
};

// Resolve "_minecraft._tcp.<name>" via a DNS server (IPv4 string). Returns false if no SRV record.
bool resolveMinecraftSrv(const std::string& dnsServer, const std::string& name, std::string& host, uint16_t& port);
