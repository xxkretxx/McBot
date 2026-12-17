#include "conn.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "inflate.h"

#ifdef ARDUINO
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <fcntl.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

// Frames bigger than this are not kept in RAM (chunks etc.) - we only peek at their id.
static const size_t MAX_FRAME = 16 * 1024;
static const size_t MAX_UNCOMPRESSED = 32 * 1024;
static const size_t RBUF_CAP = MAX_FRAME + 16 + 2048;
// Static buffers (in .bss, not on the heap): on the ESP32 the heap gets fragmented after WiFi/TLS,
// so big heap blocks may be impossible to get even with plenty of free RAM.
static uint8_t g_rbuf[RBUF_CAP];
static uint8_t g_pkt[MAX_UNCOMPRESSED];

bool Conn::connectTo(const std::string& host, uint16_t port, std::string& err, int timeoutMs) {
  close();
  rlen_ = 0;
  rpos_ = 0;
  skip_ = 0;
  threshold_ = -1;
  encrypted_ = false;
  struct addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  char portStr[8];
  snprintf(portStr, sizeof(portStr), "%u", port);
  if (getaddrinfo(host.c_str(), portStr, &hints, &res) != 0 || !res) {
    err = "DNS: nie znaleziono " + host;
    return false;
  }
  int fd = socket(res->ai_family, SOCK_STREAM, 0);
  if (fd < 0) {
    freeaddrinfo(res);
    err = "socket() failed";
    return false;
  }
  int flags = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  int rc = ::connect(fd, res->ai_addr, res->ai_addrlen);
  freeaddrinfo(res);
  if (rc < 0 && errno != EINPROGRESS) {
    ::close(fd);
    err = "connect() failed";
    return false;
  }
  if (rc < 0) {
    fd_set wf;
    FD_ZERO(&wf);
    FD_SET(fd, &wf);
    struct timeval tv = {timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    if (select(fd + 1, nullptr, &wf, nullptr, &tv) <= 0) {
      ::close(fd);
      err = "Timeout polaczenia";
      return false;
    }
    int soerr = 0;
    socklen_t len = sizeof(soerr);
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len);
    if (soerr != 0) {
      ::close(fd);
      err = "Serwer odrzucil polaczenie";
      return false;
    }
  }
  int one = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  fd_ = fd;
  return true;
}

void Conn::close() {
  if (bigBuf_) {
    free(bigBuf_);
    bigBuf_ = nullptr;
  }
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
}

void Conn::enableEncryption(const uint8_t key[16]) {
  encOut_.init(key, true);
  encIn_.init(key, false);
  encrypted_ = true;
}

bool Conn::send(const Writer& w) {
  if (fd_ < 0) return false;
  std::vector<uint8_t> body;
  if (threshold_ >= 0) {
    Writer inner;
    if ((int)w.b.size() >= threshold_) {
      inner.varint((int32_t)w.b.size());
      std::vector<uint8_t> z;
      zlibStore(w.b.data(), w.b.size(), z);
      inner.bytes(z.data(), z.size());
    } else {
      inner.varint(0);
      inner.bytes(w.b.data(), w.b.size());
    }
    body.swap(inner.b);
  } else {
    body = w.b;
  }
  Writer frame;
  frame.varint((int32_t)body.size());
  frame.bytes(body.data(), body.size());
  if (encrypted_) encOut_.process(frame.b.data(), frame.b.size());
  size_t off = 0;
  int spins = 0;
  while (off < frame.b.size()) {
    ssize_t n = ::send(fd_, frame.b.data() + off, frame.b.size() - off, 0);
    if (n > 0) {
      off += (size_t)n;
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && spins++ < 500) {
      fd_set wf;
      FD_ZERO(&wf);
      FD_SET(fd_, &wf);
      struct timeval tv = {0, 10000};
      select(fd_ + 1, nullptr, &wf, nullptr, &tv);
      continue;
    }
    err_ = "Blad wysylania";
    close();
    return false;
  }
  return true;
}

bool Conn::fillBuffer(int timeoutMs) {
  fd_set rf;
  FD_ZERO(&rf);
  FD_SET(fd_, &rf);
  struct timeval tv = {timeoutMs / 1000, (timeoutMs % 1000) * 1000};
  int s = select(fd_ + 1, &rf, nullptr, nullptr, &tv);
  if (s <= 0) return true;  // nothing (or interrupted)
  // compact: move unread bytes to the front (no reallocation)
  if (rpos_ > 0) {
    size_t left = rlen_ - rpos_;
    if (left) memmove(g_rbuf, g_rbuf + rpos_, left);
    rlen_ = left;
    rpos_ = 0;
  }
  size_t space = RBUF_CAP - rlen_;
  uint8_t tmp[2048];
  size_t want = skip_ ? skip_ + space : space;
  if (want > sizeof(tmp)) want = sizeof(tmp);
  if (want == 0) return true;  // buffer full - caller will parse first
  ssize_t n = recv(fd_, tmp, want, 0);
  if (n == 0) {
    err_ = "Serwer zamknal polaczenie";
    close();
    return false;
  }
  if (n < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
    err_ = "Blad odbioru";
    close();
    return false;
  }
  if (encrypted_) encIn_.process(tmp, (size_t)n);
  size_t start = 0;
  if (skip_) {
    size_t d = skip_ < (size_t)n ? skip_ : (size_t)n;
    skip_ -= d;
    start = d;
  }
  memcpy(g_rbuf + rlen_, tmp + start, (size_t)n - start);
  rlen_ += (size_t)n - start;
  return true;
}

int Conn::poll(const uint8_t*& out, size_t& outLen, int timeoutMs) {
  if (bigBuf_) {  // previous big packet has been handled by now
    free(bigBuf_);
    bigBuf_ = nullptr;
  }
  truncated = false;
  if (fd_ < 0) return -1;
  for (int round = 0; round < 2; round++) {
    // Try to parse a frame from what we have.
    while (!skip_) {
      Reader hr(g_rbuf + rpos_, rlen_ - rpos_);
      int32_t len = hr.varint();
      if (hr.err) {
        if (rlen_ - rpos_ >= 5) { err_ = "Zly pakiet"; close(); return -1; }
        break;  // header incomplete
      }
      if (len <= 0 || len > 4 * 1024 * 1024) { err_ = "Zla dlugosc pakietu"; close(); return -1; }
      size_t hdr = hr.pos;
      size_t have = rlen_ - rpos_ - hdr;
      if ((size_t)len > MAX_FRAME) {
        // Oversized: drop it (we never need big packets like chunks).
        skippedPackets++;
        size_t drop = have < (size_t)len ? have : (size_t)len;
        rpos_ += hdr + drop;
        skip_ = (size_t)len - drop;
        continue;
      }
      if (have < (size_t)len) break;  // need more bytes
      const uint8_t* body = g_rbuf + rpos_ + hdr;
      rpos_ += hdr + (size_t)len;
      if (threshold_ >= 0) {
        Reader br(body, (size_t)len);
        int32_t dataLen = br.varint();
        if (br.err) continue;
        if (dataLen == 0) {
          out = body + br.pos;
          outLen = (size_t)len - br.pos;
        } else {
          // peek at the packet id first - most big packets (tags, commands, chunks...) are not needed
          uint8_t pre[5];
          int pr = zlibInflate(body + br.pos, (size_t)len - br.pos, pre, sizeof(pre));
          if (pr < 1) { err_ = "Blad dekompresji"; close(); return -1; }
          Reader idr(pre, (size_t)pr);
          int pid = idr.varint();
          if (want && !idr.err && !want(pid, (size_t)dataLen)) {
            skippedPackets++;
            continue;
          }
          uint8_t* dst = g_pkt;
          if ((size_t)dataLen > MAX_UNCOMPRESSED) {
            // a packet we need but bigger than the static buffer (GUI with lots of lore): borrow RAM for it
#ifndef CONN_NO_BIGBUF
            if ((size_t)dataLen <= 160 * 1024) bigBuf_ = (uint8_t*)malloc((size_t)dataLen);
#endif
            if (bigBuf_) dst = bigBuf_;
          }
          size_t cap = (dst == g_pkt && (size_t)dataLen > MAX_UNCOMPRESSED) ? MAX_UNCOMPRESSED : (size_t)dataLen;
          int r = zlibInflate(body + br.pos, (size_t)len - br.pos, dst, cap);
          if (r != (int)cap) { err_ = "Blad dekompresji"; close(); return -1; }
          if (cap < (size_t)dataLen) {
            // No RAM for the whole packet: keep only its beginning. For a GUI that's the container slots
            // (the job offers); the player's own inventory at the end is not needed.
            truncated = true;
            bigSkippedId = pid;
            bigSkippedLen = (size_t)dataLen;
          }
          out = dst;
          outLen = cap;
          return 1;
        }
      } else {
        out = body;
        outLen = (size_t)len;
      }
      return 1;
    }
    if (round == 0 && !fillBuffer(timeoutMs)) return -1;
  }
  return 0;
}

// ------------------------------------------------------------------ DNS SRV lookup
bool resolveMinecraftSrv(const std::string& dnsServer, const std::string& name, std::string& host, uint16_t& port) {
  if (dnsServer.empty()) return false;
  std::string q = "_minecraft._tcp." + name;
  std::vector<uint8_t> m = {0x4d, 0x43, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0};
  size_t s = 0;
  while (s <= q.size()) {
    size_t e = q.find('.', s);
    if (e == std::string::npos) e = q.size();
    m.push_back((uint8_t)(e - s));
    m.insert(m.end(), q.begin() + s, q.begin() + e);
    s = e + 1;
  }
  m.push_back(0);
  m.push_back(0); m.push_back(33);  // QTYPE SRV
  m.push_back(0); m.push_back(1);   // QCLASS IN
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return false;
  struct sockaddr_in a;
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(53);
  if (inet_pton(AF_INET, dnsServer.c_str(), &a.sin_addr) != 1) { ::close(fd); return false; }
  uint8_t resp[512];
  ssize_t n = -1;
  for (int attempt = 0; attempt < 2 && n <= 0; attempt++) {
    sendto(fd, m.data(), m.size(), 0, (struct sockaddr*)&a, sizeof(a));
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(fd, &rf);
    struct timeval tv = {2, 0};
    if (select(fd + 1, &rf, nullptr, nullptr, &tv) > 0) n = recv(fd, resp, sizeof(resp), 0);
  }
  ::close(fd);
  if (n < 12 || resp[0] != 0x4d || resp[1] != 0x43) return false;
  int qd = (resp[4] << 8) | resp[5], an = (resp[6] << 8) | resp[7];
  size_t p = 12;
  auto skipName = [&](size_t& pp) -> bool {
    while (pp < (size_t)n) {
      uint8_t l = resp[pp];
      if (l == 0) { pp++; return true; }
      if ((l & 0xC0) == 0xC0) { pp += 2; return true; }
      pp += l + 1;
    }
    return false;
  };
  auto readName = [&](size_t pp, std::string& out) -> bool {
    int jumps = 0;
    while (pp < (size_t)n && jumps < 10) {
      uint8_t l = resp[pp];
      if (l == 0) return true;
      if ((l & 0xC0) == 0xC0) {
        if (pp + 1 >= (size_t)n) return false;
        pp = ((l & 0x3F) << 8) | resp[pp + 1];
        jumps++;
        continue;
      }
      if (pp + 1 + l > (size_t)n) return false;
      if (!out.empty()) out += '.';
      out.append((const char*)resp + pp + 1, l);
      pp += l + 1;
    }
    return false;
  };
  for (int i = 0; i < qd; i++) { if (!skipName(p)) return false; p += 4; }
  for (int i = 0; i < an && p + 10 <= (size_t)n; i++) {
    if (!skipName(p) || p + 10 > (size_t)n) return false;
    int type = (resp[p] << 8) | resp[p + 1];
    int rdlen = (resp[p + 8] << 8) | resp[p + 9];
    p += 10;
    if (type == 33 && rdlen >= 7 && p + rdlen <= (size_t)n) {
      port = (uint16_t)((resp[p + 4] << 8) | resp[p + 5]);
      std::string target;
      if (!readName(p + 6, target) || target.empty()) return false;
      host = target;
      return true;
    }
    p += rdlen;
  }
  return false;
}
