// Byte buffer helpers for the Minecraft protocol (big-endian, VarInt).
#pragma once
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

struct Writer {
  std::vector<uint8_t> b;
  void u8(uint8_t v) { b.push_back(v); }
  void boolean(bool v) { u8(v ? 1 : 0); }
  void varint(int32_t v) {
    uint32_t u = (uint32_t)v;
    do {
      uint8_t t = u & 0x7F;
      u >>= 7;
      if (u) t |= 0x80;
      b.push_back(t);
    } while (u);
  }
  void i16(int16_t v) { u8((uint16_t)v >> 8); u8((uint8_t)v); }
  void i32(int32_t v) { for (int i = 3; i >= 0; i--) u8((uint8_t)((uint32_t)v >> (i * 8))); }
  void i64(int64_t v) { for (int i = 7; i >= 0; i--) u8((uint8_t)((uint64_t)v >> (i * 8))); }
  void f32(float f) { uint32_t u; memcpy(&u, &f, 4); i32((int32_t)u); }
  void f64(double d) { uint64_t u; memcpy(&u, &d, 8); i64((int64_t)u); }
  void bytes(const void* p, size_t n) { const uint8_t* c = (const uint8_t*)p; b.insert(b.end(), c, c + n); }
  void str(const std::string& s) { varint((int32_t)s.size()); bytes(s.data(), s.size()); }
};

static inline size_t varintSize(uint32_t u) { size_t n = 1; while (u >= 0x80) { u >>= 7; n++; } return n; }

struct Reader {
  const uint8_t* p;
  size_t n;
  size_t pos = 0;
  bool err = false;
  Reader(const uint8_t* p_, size_t n_) : p(p_), n(n_) {}
  bool need(size_t k) {
    if (err || k > n - pos) { err = true; return false; }
    return true;
  }
  uint8_t u8() { if (!need(1)) return 0; return p[pos++]; }
  bool boolean() { return u8() != 0; }
  int32_t varint() {
    uint32_t r = 0;
    for (int i = 0; i < 5; i++) {
      uint8_t c = u8();
      if (err) return 0;
      r |= (uint32_t)(c & 0x7F) << (7 * i);
      if (!(c & 0x80)) return (int32_t)r;
    }
    err = true;
    return 0;
  }
  uint16_t u16() { if (!need(2)) return 0; uint16_t v = (p[pos] << 8) | p[pos + 1]; pos += 2; return v; }
  int16_t i16() { return (int16_t)u16(); }
  int32_t i32() {
    if (!need(4)) return 0;
    uint32_t v = ((uint32_t)p[pos] << 24) | ((uint32_t)p[pos + 1] << 16) | ((uint32_t)p[pos + 2] << 8) | p[pos + 3];
    pos += 4;
    return (int32_t)v;
  }
  int64_t i64() { uint64_t hi = (uint32_t)i32(); uint64_t lo = (uint32_t)i32(); return (int64_t)((hi << 32) | lo); }
  float f32() { uint32_t u = (uint32_t)i32(); float f; memcpy(&f, &u, 4); return f; }
  double f64() { uint64_t u = (uint64_t)i64(); double d; memcpy(&d, &u, 8); return d; }
  void skip(size_t k) { if (need(k)) pos += k; }
  std::string str() {
    int32_t l = varint();
    if (l < 0 || !need((size_t)l)) { err = true; return std::string(); }
    std::string s((const char*)p + pos, (size_t)l);
    pos += l;
    return s;
  }
  void skipStr() { int32_t l = varint(); if (l < 0) { err = true; return; } skip((size_t)l); }
  size_t left() const { return err ? 0 : n - pos; }
  const uint8_t* cur() const { return p + pos; }
};
