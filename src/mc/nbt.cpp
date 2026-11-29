#include "nbt.h"

#include <stdlib.h>

namespace {

enum { T_END = 0, T_BYTE, T_SHORT, T_INT, T_LONG, T_FLOAT, T_DOUBLE, T_BYTE_ARRAY, T_STRING, T_LIST, T_COMPOUND,
       T_INT_ARRAY, T_LONG_ARRAY };

std::string nbtString(Reader& r) {
  uint16_t len = r.u16();
  if (!r.need(len)) return std::string();
  std::string s((const char*)r.cur(), len);
  r.pos += len;
  return s;
}

bool skipPayload(Reader& r, uint8_t type, int depth) {
  if (depth > 64) { r.err = true; return false; }
  switch (type) {
    case T_END: break;
    case T_BYTE: r.skip(1); break;
    case T_SHORT: r.skip(2); break;
    case T_INT: case T_FLOAT: r.skip(4); break;
    case T_LONG: case T_DOUBLE: r.skip(8); break;
    case T_BYTE_ARRAY: { int32_t n = r.i32(); if (n < 0) r.err = true; else r.skip((size_t)n); break; }
    case T_INT_ARRAY: { int32_t n = r.i32(); if (n < 0) r.err = true; else r.skip((size_t)n * 4); break; }
    case T_LONG_ARRAY: { int32_t n = r.i32(); if (n < 0) r.err = true; else r.skip((size_t)n * 8); break; }
    case T_STRING: { uint16_t l = r.u16(); r.skip(l); break; }
    case T_LIST: {
      uint8_t et = r.u8();
      int32_t n = r.i32();
      if (n < 0) { r.err = true; break; }
      for (int32_t i = 0; i < n && !r.err; i++) skipPayload(r, et, depth + 1);
      break;
    }
    case T_COMPOUND:
      while (!r.err) {
        uint8_t t = r.u8();
        if (t == T_END || r.err) break;
        uint16_t l = r.u16();
        r.skip(l);
        skipPayload(r, t, depth + 1);
      }
      break;
    default: r.err = true;
  }
  return !r.err;
}

void textPayload(Reader& r, uint8_t type, std::string& out, int depth) {
  if (depth > 32) { r.err = true; return; }
  if (type == T_STRING) {
    out += nbtString(r);
  } else if (type == T_LIST) {
    uint8_t et = r.u8();
    int32_t n = r.i32();
    if (n < 0) { r.err = true; return; }
    for (int32_t i = 0; i < n && !r.err; i++) textPayload(r, et, out, depth + 1);
  } else if (type == T_COMPOUND) {
    std::string text, translate, extra, with;
    bool hasText = false;
    while (!r.err) {
      uint8_t t = r.u8();
      if (t == T_END || r.err) break;
      std::string key = nbtString(r);
      if ((key == "text" || key.empty()) && (t == T_STRING || t == T_COMPOUND || t == T_LIST)) {
        textPayload(r, t, text, depth + 1);
        hasText = true;
      } else if (key == "translate" && t == T_STRING) {
        translate = nbtString(r);
      } else if (key == "fallback" && t == T_STRING && translate.empty()) {
        translate = nbtString(r);
      } else if (key == "extra" && t == T_LIST) {
        textPayload(r, t, extra, depth + 1);
      } else if (key == "with" && t == T_LIST) {
        textPayload(r, t, with, depth + 1);
      } else {
        skipPayload(r, t, depth + 1);
      }
    }
    if (hasText) out += text;
    else if (!translate.empty()) {
      out += translate;
      if (!with.empty()) out += " " + with;
    }
    out += extra;
  } else {
    skipPayload(r, type, depth + 1);
  }
}

}  // namespace

bool nbtSkip(Reader& r) {
  uint8_t t = r.u8();
  return skipPayload(r, t, 0);
}

std::string nbtReadText(Reader& r) {
  uint8_t t = r.u8();
  std::string out;
  textPayload(r, t, out, 0);
  return stripLegacyColors(out);
}

std::string stripLegacyColors(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    // '§' is 0xC2 0xA7 in UTF-8
    if ((uint8_t)s[i] == 0xC2 && i + 1 < s.size() && (uint8_t)s[i + 1] == 0xA7) {
      i += 2;  // skip code char too
      continue;
    }
    o += s[i];
  }
  return o;
}

std::string jsonTextToPlain(const std::string& json) {
  if (json.empty() || (json[0] != '{' && json[0] != '[' && json[0] != '"')) return stripLegacyColors(json);
  // Collect all string values of "text"/"translate" keys - good enough for kick messages.
  std::string out;
  size_t i = 0;
  while (i < json.size()) {
    if (json[i] != '"') { i++; continue; }
    // read a JSON string
    std::string s;
    size_t j = i + 1;
    while (j < json.size() && json[j] != '"') {
      if (json[j] == '\\' && j + 1 < json.size()) {
        char c = json[j + 1];
        if (c == 'n') s += '\n';
        else if (c == 'u' && j + 5 < json.size()) {
          unsigned cp = (unsigned)strtoul(json.substr(j + 2, 4).c_str(), nullptr, 16);
          if (cp < 0x80) s += (char)cp;
          else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
          else { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
          j += 4;
        } else s += c;
        j += 2;
      } else s += json[j++];
    }
    size_t k = j + 1;
    while (k < json.size() && json[k] == ' ') k++;
    bool isKey = k < json.size() && json[k] == ':';
    if (isKey && (s == "text" || s == "translate")) {
      // value follows
      size_t v = k + 1;
      while (v < json.size() && json[v] == ' ') v++;
      i = v;
      if (v < json.size() && json[v] == '"') {
        // parse value string on next loop iteration: mark by reading here
        std::string val;
        size_t q = v + 1;
        while (q < json.size() && json[q] != '"') {
          if (json[q] == '\\' && q + 1 < json.size()) {
            char c = json[q + 1];
            val += (c == 'n') ? '\n' : c;
            q += 2;
          } else val += json[q++];
        }
        out += val;
        i = q + 1;
      }
      continue;
    }
    if (!isKey && json[0] == '"' && i == 0) out += s;  // plain JSON string
    i = j + 1;
  }
  return stripLegacyColors(out.empty() ? json : out);
}
