#pragma once
#include <Arduino.h>
#define FILE_READ "r"
#define FILE_WRITE "w"
struct File : Stream { operator bool() const; bool available(); String readStringUntil(char); void close(); size_t print(const String&); size_t write(uint8_t) override; size_t write(const uint8_t*, size_t) override; int read() override; int peek(); size_t readBytes(char*, size_t) override; };
struct SDClass { bool begin(int, struct SPIClass&, int); File open(const String&, const char*); bool mkdir(const char*); bool remove(const String&); };
extern SDClass SD;
