#include "slot.h"

#include "items.h"
#include "nbt.h"

namespace {

bool optional(Reader& r) { return r.boolean(); }

void skipIdSet(Reader& r) {
  int32_t t = r.varint();
  if (t == 0) r.skipStr();
  else for (int32_t i = 0; i < t - 1 && !r.err; i++) r.varint();
}

void skipSoundHolder(Reader& r) {
  int32_t id = r.varint();
  if (id == 0) {
    r.skipStr();
    if (optional(r)) r.f32();
  }
}

void skipProps(Reader& r) {
  int32_t n = r.varint();
  for (int32_t i = 0; i < n && !r.err; i++) {
    r.skipStr();
    r.skipStr();
    if (optional(r)) r.skipStr();
  }
}

bool readComponents(Reader& r, Item* it, int added, int removed, int depth);

bool skipTemplate(Reader& r, int depth) {
  r.varint();  // item id
  r.varint();  // count
  int added = r.varint();
  int removed = r.varint();
  return readComponents(r, nullptr, added, removed, depth + 1);
}

bool readComponent(Reader& r, int type, Item* it, int depth) {
  switch (type) {
    case 0: nbtSkip(r); break;                                   // custom_data
    case 1: case 2: case 3: r.varint(); break;                   // max_stack_size, max_damage, damage
    case 4: break;                                               // unbreakable
    case 5: r.boolean(); r.boolean(); r.f32(); break;            // use_effects
    case 6: { std::string s = nbtReadText(r); if (it) it->name = s; break; }  // custom_name
    case 7: r.f32(); break;                                      // minimum_attack_charge
    case 9: { std::string s = nbtReadText(r); if (it && it->name.empty()) it->name = s; break; }  // item_name
    case 10: r.skipStr(); break;                                 // item_model
    case 11: {                                                   // lore
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) {
        std::string s = nbtReadText(r);
        if (it && it->lore.size() < 12) it->lore.push_back(s);
      }
      break;
    }
    case 12: r.varint(); break;                                  // rarity
    case 13: case 42: {                                          // enchantments
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) { r.varint(); r.varint(); }
      break;
    }
    case 16: {                                                   // attribute_modifiers
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) {
        r.varint(); r.skipStr(); r.f64(); r.varint(); r.varint();
        int32_t disp = r.varint();
        if (disp == 2) nbtSkip(r);
      }
      break;
    }
    case 17: {                                                   // custom_model_data
      int32_t n = r.varint(); r.skip((size_t)(n < 0 ? 0 : n) * 4);
      n = r.varint(); r.skip((size_t)(n < 0 ? 0 : n));
      n = r.varint(); for (int32_t i = 0; i < n && !r.err; i++) r.skipStr();
      n = r.varint(); r.skip((size_t)(n < 0 ? 0 : n) * 4);
      break;
    }
    case 18: {                                                   // tooltip_display
      r.boolean();
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) r.varint();
      break;
    }
    case 19: r.varint(); break;                                  // repair_cost
    case 20: break;                                              // creative_slot_lock
    case 21: r.boolean(); break;                                 // enchantment_glint_override
    case 22: nbtSkip(r); break;                                  // intangible_projectile
    case 23: r.varint(); r.f32(); r.boolean(); break;            // food
    case 25: return skipTemplate(r, depth);                      // use_remainder
    case 26: r.f32(); if (optional(r)) r.skipStr(); break;       // use_cooldown
    case 27: r.skipStr(); break;                                 // damage_resistant
    case 28: {                                                   // tool
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) {
        skipIdSet(r);
        if (optional(r)) r.f32();
        if (optional(r)) r.boolean();
      }
      r.f32(); r.varint(); r.boolean();
      break;
    }
    case 29: r.varint(); r.f32(); break;                         // weapon
    case 30: r.skip(24); break;                                  // attack_range
    case 31: r.varint(); break;                                  // enchantable
    case 32: {                                                   // equippable
      r.varint(); skipSoundHolder(r);
      if (optional(r)) r.skipStr();
      if (optional(r)) r.skipStr();
      if (optional(r)) skipIdSet(r);
      r.skip(5);
      skipSoundHolder(r);
      break;
    }
    case 33: skipIdSet(r); break;                                // repairable
    case 34: break;                                              // glider
    case 35: r.skipStr(); break;                                 // tooltip_style
    case 38: {                                                   // piercing_weapon
      r.boolean(); r.boolean();
      if (optional(r)) skipSoundHolder(r);
      if (optional(r)) skipSoundHolder(r);
      break;
    }
    case 40: r.varint(); r.varint(); break;                      // swing_animation
    case 41: r.varint(); break;                                  // additional_trade_cost
    case 43: r.varint(); break;                                  // dye
    case 44: case 45: r.i32(); break;                            // dyed_color, map_color
    case 46: r.varint(); break;                                  // map_id
    case 47: nbtSkip(r); break;                                  // map_decorations
    case 48: r.varint(); break;                                  // map_post_processing
    case 49: case 50: {                                          // charged_projectiles, bundle_contents
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) if (!skipTemplate(r, depth)) return false;
      break;
    }
    case 51: {                                                   // potion_contents
      if (optional(r)) r.varint();
      if (optional(r)) r.i32();
      int32_t n = r.varint();
      if (n != 0) return false;  // custom effects not supported
      if (optional(r)) r.skipStr();
      break;
    }
    case 52: r.f32(); break;                                     // potion_duration_scale
    case 53: {                                                   // suspicious_stew_effects
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) { r.varint(); r.varint(); }
      break;
    }
    case 57: nbtSkip(r); break;                                  // debug_stick_state
    case 58: case 60: r.varint(); nbtSkip(r); break;             // entity_data, block_entity_data
    case 59: nbtSkip(r); break;                                  // bucket_entity_data
    case 63: r.varint(); break;                                  // ominous_bottle_amplifier
    case 65: r.skipStr(); break;                                 // provides_banner_patterns
    case 66: nbtSkip(r); break;                                  // recipes
    case 67: {                                                   // lodestone_tracker
      if (optional(r)) { r.skipStr(); r.i64(); }
      r.boolean();
      break;
    }
    case 70: {                                                   // profile (player heads)
      int32_t kind = r.varint();
      if (kind == 0) {
        if (optional(r)) r.skipStr();
        if (optional(r)) r.skip(16);
        skipProps(r);
      } else {
        r.skip(16);
        r.skipStr();
        skipProps(r);
      }
      for (int i = 0; i < 3; i++) if (optional(r)) r.skipStr();
      if (optional(r)) r.varint();
      break;
    }
    case 71: r.skipStr(); break;                                 // note_block_sound
    case 73: r.varint(); break;                                  // base_color
    case 74: {                                                   // pot_decorations
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) r.varint();
      break;
    }
    case 75: {                                                   // container
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++)
        if (optional(r) && !skipTemplate(r, depth)) return false;
      break;
    }
    case 76: {                                                   // block_state
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) { r.skipStr(); r.skipStr(); }
      break;
    }
    case 77: {                                                   // bees
      int32_t n = r.varint();
      for (int32_t i = 0; i < n && !r.err; i++) { nbtSkip(r); r.varint(); r.varint(); }
      break;
    }
    case 78: case 79: nbtSkip(r); break;                         // lock, container_loot
    case 80: skipSoundHolder(r); break;                          // break_sound
    case 97: case 98: case 99: {                                 // chicken/zombie_nautilus variants
      int32_t id = r.varint();
      if (id == 0) r.skipStr();
      break;
    }
    default:
      if (type >= 81 && type <= 109 && type != 102) { r.varint(); break; }  // simple mob variants / dye colors
      return false;  // complex component we don't decode
  }
  return !r.err;
}

bool readComponents(Reader& r, Item* it, int added, int removed, int depth) {
  if (depth > 8 || added < 0 || removed < 0) return false;
  for (int i = 0; i < added; i++) {
    int type = r.varint();
    if (r.err || !readComponent(r, type, it, depth)) return false;
  }
  for (int i = 0; i < removed; i++) r.varint();
  return !r.err;
}

}  // namespace

bool readSlot(Reader& r, Item& it) {
  it = Item();
  int32_t count = r.varint();
  if (r.err) return false;
  if (count <= 0) return true;
  it.count = count;
  it.id = r.varint();
  int added = r.varint();
  int removed = r.varint();
  if (r.err) return false;
  return readComponents(r, &it, added, removed, 0);
}

const char* itemRegistryName(int id) {
  if (id < 0 || id >= ITEM_COUNT) return "?";
  return ITEM_NAMES[id];
}

std::string itemDisplayName(const Item& it) {
  if (it.id == -2) return "(?)";
  if (it.empty()) return "";
  if (!it.name.empty()) return it.name;
  std::string s = itemRegistryName(it.id);
  for (auto& c : s) if (c == '_') c = ' ';
  return s;
}
