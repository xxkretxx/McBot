// Item stack ("Slot") parsing for protocol 775 (Minecraft 26.1.x).
#pragma once
#include <string>
#include <vector>

#include "buf.h"

struct Item {
  int id = -1;        // -1 empty, -2 unknown (parse stopped before this slot)
  int count = 0;
  std::string name;   // custom name / item name (plain text), empty if none
  std::vector<std::string> lore;
  bool empty() const { return id == -1; }
};

// Reads one Slot. Returns false if the data could not be understood (stream position lost).
bool readSlot(Reader& r, Item& it);
// Registry name of an item id ("red_wool"), or "?".
const char* itemRegistryName(int id);
// Display name: custom name if present, otherwise prettified registry name.
std::string itemDisplayName(const Item& it);
