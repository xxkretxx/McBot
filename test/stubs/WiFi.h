#pragma once
#include <Arduino.h>
struct IPAddress { String toString() const; };
#define WIFI_STA 1
#define WL_CONNECTED 3
struct WiFiClass { void mode(int); void begin(const char*, const char*); int status(); void disconnect(); IPAddress localIP(); IPAddress dnsIP(); };
extern WiFiClass WiFi;
inline void configTime(long, int, const char*, const char*) {}
