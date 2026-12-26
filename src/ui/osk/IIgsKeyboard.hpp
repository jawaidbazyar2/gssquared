#pragma once

#include <array>
#include <string>
#include "KeyboardGeometry.hpp"
#include "devices/adb/ADB_Keycodes.hpp"

namespace osk::iigs {

inline constexpr float width = 20;
inline constexpr float height = 6.25f;
extern const std::array<Key, 81> keys;

const Key *hit_test(float x, float y);

// UTF-8 for the display set paired with this keyboard language.
std::string glyph(uint8_t language, uint8_t byte);
std::string legend(const Key &key, uint8_t language, adb_mod_key_t modifiers);

} // namespace osk::iigs
