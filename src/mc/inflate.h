// Small zlib (RFC1950/1951) decoder + "stored" zlib encoder.
// No external library needed, works the same on ESP32 and on a PC.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vector>

// Decompress a zlib stream into out (capacity outCap).
// Returns bytes written. If out fills up before the stream ends, returns outCap
// (a valid prefix). Returns -1 on corrupt data, -2 if input ended too early.
int zlibInflate(const uint8_t* in, size_t inLen, uint8_t* out, size_t outCap);

// Wrap data in a valid zlib stream using uncompressed ("stored") blocks.
void zlibStore(const uint8_t* in, size_t len, std::vector<uint8_t>& out);
