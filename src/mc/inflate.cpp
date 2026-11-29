// Canonical-Huffman inflate in the spirit of zlib's puff.c (simple, small RAM use).
#include "inflate.h"

#include <string.h>

namespace {

struct Huff {
  short count[16];
  short symbol[288];
};

struct State {
  const uint8_t* in;
  size_t inLen, inPos;
  uint32_t bitbuf;
  int bitcnt;
  uint8_t* out;
  size_t outCap, outPos;
  int err;   // 0 ok, -1 corrupt, -2 input ended
  bool full; // output buffer full
};

int bits(State& s, int need) {
  uint32_t val = s.bitbuf;
  while (s.bitcnt < need) {
    if (s.inPos >= s.inLen) { s.err = -2; return 0; }
    val |= (uint32_t)s.in[s.inPos++] << s.bitcnt;
    s.bitcnt += 8;
  }
  s.bitbuf = val >> need;
  s.bitcnt -= need;
  return (int)(val & ((1u << need) - 1));
}

inline void put(State& s, uint8_t b) {
  if (s.outPos < s.outCap) s.out[s.outPos++] = b;
  else s.full = true;
}

int build(Huff& h, const short* length, int n) {
  for (int len = 0; len < 16; len++) h.count[len] = 0;
  for (int sym = 0; sym < n; sym++) h.count[length[sym]]++;
  if (h.count[0] == n) return 0;
  int left = 1;
  for (int len = 1; len < 16; len++) {
    left <<= 1;
    left -= h.count[len];
    if (left < 0) return left;  // over-subscribed
  }
  short offs[16];
  offs[1] = 0;
  for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + h.count[len];
  for (int sym = 0; sym < n; sym++)
    if (length[sym] != 0) h.symbol[offs[length[sym]]++] = (short)sym;
  return left;
}

int decode(State& s, const Huff& h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len < 16; len++) {
    code |= bits(s, 1);
    if (s.err) return -1;
    int count = h.count[len];
    if (code - count < first) return h.symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  s.err = -1;
  return -1;
}

const short LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                         35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const short LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const short DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                         257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const short DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

void codes(State& s, const Huff& lencode, const Huff& distcode) {
  for (;;) {
    int sym = decode(s, lencode);
    if (s.err) return;
    if (sym < 256) {
      put(s, (uint8_t)sym);
      if (s.full) return;
    } else if (sym == 256) {
      return;
    } else {
      sym -= 257;
      if (sym >= 29) { s.err = -1; return; }
      int len = LBASE[sym] + bits(s, LEXT[sym]);
      int dsym = decode(s, distcode);
      if (s.err) return;
      if (dsym < 0 || dsym >= 30) { s.err = -1; return; }
      size_t dist = (size_t)(DBASE[dsym] + bits(s, DEXT[dsym]));
      if (s.err) return;
      if (dist > s.outPos) { s.err = -1; return; }
      while (len--) {
        put(s, s.out[s.outPos - dist]);
        if (s.full) return;
      }
    }
  }
}

void stored(State& s) {
  s.bitbuf = 0;
  s.bitcnt = 0;
  if (s.inPos + 4 > s.inLen) { s.err = -2; return; }
  unsigned len = s.in[s.inPos] | (s.in[s.inPos + 1] << 8);
  unsigned nlen = s.in[s.inPos + 2] | (s.in[s.inPos + 3] << 8);
  s.inPos += 4;
  if (len != (~nlen & 0xffff)) { s.err = -1; return; }
  while (len--) {
    if (s.inPos >= s.inLen) { s.err = -2; return; }
    put(s, s.in[s.inPos++]);
    if (s.full) return;
  }
}

void fixedBlock(State& s) {
  static Huff lencode, distcode;
  static bool ready = false;
  if (!ready) {
    short lengths[288];
    int sym = 0;
    for (; sym < 144; sym++) lengths[sym] = 8;
    for (; sym < 256; sym++) lengths[sym] = 9;
    for (; sym < 280; sym++) lengths[sym] = 7;
    for (; sym < 288; sym++) lengths[sym] = 8;
    build(lencode, lengths, 288);
    for (sym = 0; sym < 30; sym++) lengths[sym] = 5;
    build(distcode, lengths, 30);
    ready = true;
  }
  codes(s, lencode, distcode);
}

void dynamicBlock(State& s) {
  static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  short lengths[320];
  Huff lencode, distcode;
  int nlen = bits(s, 5) + 257;
  int ndist = bits(s, 5) + 1;
  int ncode = bits(s, 4) + 4;
  if (s.err) return;
  if (nlen > 286 || ndist > 30) { s.err = -1; return; }
  int index;
  for (index = 0; index < ncode; index++) lengths[order[index]] = (short)bits(s, 3);
  for (; index < 19; index++) lengths[order[index]] = 0;
  if (s.err) return;
  if (build(lencode, lengths, 19) != 0) { s.err = -1; return; }
  index = 0;
  while (index < nlen + ndist) {
    int sym = decode(s, lencode);
    if (s.err) return;
    if (sym < 16) {
      lengths[index++] = (short)sym;
    } else {
      int len = 0, rep;
      if (sym == 16) {
        if (index == 0) { s.err = -1; return; }
        len = lengths[index - 1];
        rep = 3 + bits(s, 2);
      } else if (sym == 17) {
        rep = 3 + bits(s, 3);
      } else {
        rep = 11 + bits(s, 7);
      }
      if (s.err) return;
      if (index + rep > nlen + ndist) { s.err = -1; return; }
      while (rep--) lengths[index++] = (short)len;
    }
  }
  if (lengths[256] == 0) { s.err = -1; return; }
  int err = build(lencode, lengths, nlen);
  if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) { s.err = -1; return; }
  err = build(distcode, lengths + nlen, ndist);
  if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) { s.err = -1; return; }
  codes(s, lencode, distcode);
}

}  // namespace

int zlibInflate(const uint8_t* in, size_t inLen, uint8_t* out, size_t outCap) {
  if (inLen < 2) return -2;
  uint8_t cmf = in[0], flg = in[1];
  if ((cmf & 0x0f) != 8 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20)) return -1;
  State s;
  memset(&s, 0, sizeof(s));
  s.in = in;
  s.inLen = inLen;
  s.inPos = 2;
  s.out = out;
  s.outCap = outCap;
  int last;
  do {
    last = bits(s, 1);
    int type = bits(s, 2);
    if (s.err) return s.err;
    if (type == 0) stored(s);
    else if (type == 1) fixedBlock(s);
    else if (type == 2) dynamicBlock(s);
    else return -1;
    if (s.full) return (int)s.outCap;
    if (s.err) return s.err;
  } while (!last);
  return (int)s.outPos;
}

void zlibStore(const uint8_t* in, size_t len, std::vector<uint8_t>& out) {
  out.push_back(0x78);
  out.push_back(0x01);
  size_t pos = 0;
  do {
    size_t blk = len - pos;
    if (blk > 65535) blk = 65535;
    bool last = (pos + blk == len);
    out.push_back(last ? 1 : 0);
    out.push_back((uint8_t)blk);
    out.push_back((uint8_t)(blk >> 8));
    out.push_back((uint8_t)~blk);
    out.push_back((uint8_t)(~blk >> 8));
    out.insert(out.end(), in + pos, in + pos + blk);
    pos += blk;
  } while (pos < len);
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < len; i++) {
    a = (a + in[i]) % 65521;
    b = (b + a) % 65521;
  }
  uint32_t ad = (b << 16) | a;
  out.push_back((uint8_t)(ad >> 24));
  out.push_back((uint8_t)(ad >> 16));
  out.push_back((uint8_t)(ad >> 8));
  out.push_back((uint8_t)ad);
}
