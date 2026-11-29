#pragma once
#include <Arduino.h>
#include <WiFiClientSecure.h>
struct HTTPClient { void setTimeout(int); bool begin(WiFiClientSecure&, const String&); void addHeader(const String&, const String&); int POST(const String&); int GET(); String getString(); void end(); };
