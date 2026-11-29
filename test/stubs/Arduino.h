// Minimal Arduino API stubs - ONLY for compile-checking main.cpp/auth.cpp on a PC.
#pragma once
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <functional>
class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const std::string& x) : s(x) {}
  String(char c) : s(1, c) {}
  String(int v) : s(std::to_string(v)) {}
  String(unsigned v) : s(std::to_string(v)) {}
  String(long v) : s(std::to_string(v)) {}
  String(unsigned long v) : s(std::to_string(v)) {}
  const char* c_str() const { return s.c_str(); }
  unsigned length() const { return s.size(); }
  char operator[](unsigned i) const { return s[i]; }
  String substring(unsigned a, unsigned b = (unsigned)-1) const { if (a > s.size()) return String(); return String(s.substr(a, b == (unsigned)-1 ? std::string::npos : b - a)); }
  int indexOf(char c) const { auto p = s.find(c); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(const char* c) const { auto p = s.find(c); return p == std::string::npos ? -1 : (int)p; }
  bool startsWith(const String& p) const { return s.rfind(p.s, 0) == 0; }
  void trim() {}
  void remove(unsigned i) { s.erase(i); }
  long toInt() const { return atol(s.c_str()); }
  float toFloat() const { return atof(s.c_str()); }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { s += o; return *this; }
  String& operator+=(char o) { s += o; return *this; }
  bool concat(const char* c) { s += c; return true; }
  bool concat(char c) { s += c; return true; }
  bool concat(const char* c, unsigned n) { s.append(c, n); return true; }
  bool operator<(const String& o) const { return s < o.s; }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator==(const char* o) const { return s == o; }
  bool operator!=(const String& o) const { return s != o.s; }
  bool operator!=(const char* o) const { return s != o; }
  friend String operator+(const String& a, const String& b) { return String(a.s + b.s); }
  friend String operator+(const String& a, const char* b) { return String(a.s + b); }
  friend String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }
  friend String operator+(const String& a, char b) { return String(a.s + b); }
};
uint32_t millis();
void delay(uint32_t);
struct EspClass { void restart(); };
extern EspClass ESP;
#define SET_LOOP_TASK_STACK_SIZE(x) static int _stk = (x)
struct Print { virtual size_t write(uint8_t) = 0; virtual size_t write(const uint8_t* b, size_t n) { for (size_t i=0;i<n;i++) write(b[i]); return n; } virtual ~Print() {} };
struct Stream : Print { virtual int read() = 0; virtual size_t readBytes(char* b, size_t n) { return 0; } };
struct Printable { virtual size_t printTo(Print&) const = 0; virtual ~Printable() {} };
