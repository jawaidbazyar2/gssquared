#include "IIgsKeyboard.hpp"
#include "devices/adb/ADB_ASCII.hpp"

namespace osk::iigs {
namespace {

constexpr float gap = 0.06f;

// Row zero is the number row. Reserve space above it for Power.
constexpr Key cap(uint8_t id, float x, float row, std::string_view label = {},
                  float w = 1, float h = 1) {
    const uint8_t code = id == ADB_RIGHT_SHIFT ? ADB_LEFT_SHIFT : id;
    return {id, code, {x, 1.25f + row, w - gap, h - gap}, {}, label};
}

constexpr Key return_key() {
    auto key = cap(ADB_RETURN, 12.75f, 2, "Return", 2.25f);
    key.extension = {13.5f, 2.25f, 1.5f - gap, 1};
    return key;
}

} // namespace

// Apple IIgs Hardware Reference, Appendix B. Physical positions are shared
// by all layouts. The two symbols flanking Space are part of the main block.
const std::array<Key, 81> keys = {{
    cap(ADB_POWER, 5, -1.25f, "◁", 2),

    cap(ADB_ESCAPE, 0, 0, "Esc"),
    cap(ADB_1, 1, 0), cap(ADB_2, 2, 0), cap(ADB_3, 3, 0), cap(ADB_4, 4, 0),
    cap(ADB_5, 5, 0), cap(ADB_6, 6, 0), cap(ADB_7, 7, 0), cap(ADB_8, 8, 0),
    cap(ADB_9, 9, 0), cap(ADB_0, 10, 0), cap(ADB_MINUS, 11, 0), cap(ADB_EQUAL, 12, 0),
    cap(ADB_DELETE, 13, 0, "Delete", 2),

    cap(ADB_TAB, 0, 1, "Tab", 1.5f),
    cap(ADB_Q, 1.5f, 1), cap(ADB_W, 2.5f, 1), cap(ADB_E, 3.5f, 1), cap(ADB_R, 4.5f, 1),
    cap(ADB_T, 5.5f, 1), cap(ADB_Y, 6.5f, 1), cap(ADB_U, 7.5f, 1), cap(ADB_I, 8.5f, 1),
    cap(ADB_O, 9.5f, 1), cap(ADB_P, 10.5f, 1),
    cap(ADB_LEFT_BRACKET, 11.5f, 1), cap(ADB_RIGHT_BRACKET, 12.5f, 1),

    cap(ADB_CONTROL, 0, 2, "Control", 1.75f),
    cap(ADB_A, 1.75f, 2), cap(ADB_S, 2.75f, 2), cap(ADB_D, 3.75f, 2), cap(ADB_F, 4.75f, 2),
    cap(ADB_G, 5.75f, 2), cap(ADB_H, 6.75f, 2), cap(ADB_J, 7.75f, 2), cap(ADB_K, 8.75f, 2),
    cap(ADB_L, 9.75f, 2), cap(ADB_SEMICOLON, 10.75f, 2), cap(ADB_QUOTE, 11.75f, 2),
    return_key(),

    cap(ADB_LEFT_SHIFT, 0, 3, "Shift", 2.25f),
    cap(ADB_Z, 2.25f, 3), cap(ADB_X, 3.25f, 3), cap(ADB_C, 4.25f, 3), cap(ADB_V, 5.25f, 3),
    cap(ADB_B, 6.25f, 3), cap(ADB_N, 7.25f, 3), cap(ADB_M, 8.25f, 3),
    cap(ADB_COMMA, 9.25f, 3), cap(ADB_PERIOD, 10.25f, 3), cap(ADB_SLASH, 11.25f, 3),
    cap(ADB_RIGHT_SHIFT, 12.25f, 3, "Shift", 2.75f),

    cap(ADB_CAPS_LOCK, 0, 4, "Caps Lock"), cap(ADB_OPTION, 1, 4, "Option"),
    cap(ADB_COMMAND, 2, 4, "⌘", 2), cap(ADB_GRAVE, 4, 4),
    cap(ADB_SPACE, 5, 4, "Space", 5), cap(ADB_BACKSLASH, 10, 4),
    cap(ADB_LEFT_ARROW, 11, 4, "←"), cap(ADB_RIGHT_ARROW, 12, 4, "→"),
    cap(ADB_DOWN_ARROW, 13, 4, "↓"), cap(ADB_UP_ARROW, 14, 4, "↑"),

    cap(ADB_KEYPAD_CLEAR, 16, 0, "Clear"), cap(ADB_KEYPAD_EQUAL, 17, 0),
    cap(ADB_KEYPAD_DIVIDE, 18, 0), cap(ADB_KEYPAD_MULTIPLY, 19, 0),
    cap(ADB_KEYPAD_7, 16, 1), cap(ADB_KEYPAD_8, 17, 1), cap(ADB_KEYPAD_9, 18, 1),
    cap(ADB_KEYPAD_PLUS, 19, 1),
    cap(ADB_KEYPAD_4, 16, 2), cap(ADB_KEYPAD_5, 17, 2), cap(ADB_KEYPAD_6, 18, 2),
    cap(ADB_KEYPAD_MINUS, 19, 2),
    cap(ADB_KEYPAD_1, 16, 3), cap(ADB_KEYPAD_2, 17, 3), cap(ADB_KEYPAD_3, 18, 3),
    cap(ADB_KEYPAD_ENTER, 19, 3, "Enter", 1, 2),
    cap(ADB_KEYPAD_0, 16, 4, {}, 2), cap(ADB_KEYPAD_PERIOD, 18, 4)
}};

const Key *hit_test(float x, float y) {
    for (const auto &key : keys)
        if (key.contains(x, y)) return &key;
    return nullptr;
}

std::string glyph(uint8_t language, uint8_t byte) {
    // National characters occupy these ten slots of the 7-bit display set.
    constexpr std::string_view slots = "#@[\\]`{|}~";
    static constexpr const char *sets[][10] = {
        {"#", "@", "[", "\\", "]", "`", "{", "|", "}", "~"},
        {"£", "@", "[", "\\", "]", "`", "{", "|", "}", "~"},
        {"£", "à", "°", "ç", "§", "`", "é", "ù", "è", "¨"},
        {"#", "@", "Æ", "Ø", "Å", "`", "æ", "ø", "å", "~"},
        {"£", "§", "¡", "Ñ", "¿", "`", "°", "ñ", "ç", "~"},
        {"£", "§", "°", "ç", "é", "ù", "à", "ò", "è", "ì"},
        {"#", "§", "Ä", "Ö", "Ü", "`", "ä", "ö", "ü", "ß"},
        {"#", "@", "Ä", "Ö", "Å", "`", "ä", "ö", "å", "~"}
    };
    if (byte < 0x20 || byte >= 0x7f) return {};
    const auto slot = slots.find(static_cast<char>(byte));
    if (slot == slots.npos) return std::string(1, static_cast<char>(byte));
    // French Canadian shares the French display. Dvorak uses US.
    const auto display = language == 9 ? 2 : language < std::size(sets) ? language : 0;
    return sets[display][slot];
}

std::string legend(const Key &key, uint8_t language, adb_mod_key_t modifiers) {
    if (!key.label.empty()) return std::string(key.label);
    modifiers.ctrl = 0; // Keep printable legends readable during Control chords.
    return glyph(language, adb_ascii::original_key(language, key.code, modifiers));
}

} // namespace osk::iigs
