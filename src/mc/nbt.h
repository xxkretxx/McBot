// Network NBT (1.20.2+ "anonymous" root) reading: skipping and text-component -> plain text.
#pragma once
#include <string>

#include "buf.h"

// Skip one anonymous NBT value (root type byte + payload). Returns false on error.
bool nbtSkip(Reader& r);
// Read one anonymous NBT text component and return it as plain text (no colors).
std::string nbtReadText(Reader& r);
// Remove legacy "§x" colour codes.
std::string stripLegacyColors(const std::string& s);
// Plain text from a JSON text component (used by login "disconnect").
std::string jsonTextToPlain(const std::string& json);
