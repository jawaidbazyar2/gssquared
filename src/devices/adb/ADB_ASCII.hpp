#pragma once

#include <iterator>
#include <string_view>
#include <SDL3/SDL_scancode.h>
#include "ADB_Keycodes.hpp"

namespace adb_ascii {

// Physical positions in typing order. The two keys flanking the original
// space bar are represented by grave and backslash on modern keyboards.
inline constexpr uint8_t positions[] = {
    ADB_GRAVE, ADB_1, ADB_2, ADB_3, ADB_4, ADB_5, ADB_6, ADB_7, ADB_8, ADB_9, ADB_0, ADB_MINUS, ADB_EQUAL,
    ADB_Q, ADB_W, ADB_E, ADB_R, ADB_T, ADB_Y, ADB_U, ADB_I, ADB_O, ADB_P, ADB_LEFT_BRACKET, ADB_RIGHT_BRACKET, ADB_BACKSLASH,
    ADB_A, ADB_S, ADB_D, ADB_F, ADB_G, ADB_H, ADB_J, ADB_K, ADB_L, ADB_SEMICOLON, ADB_QUOTE,
    ADB_Z, ADB_X, ADB_C, ADB_V, ADB_B, ADB_N, ADB_M, ADB_COMMA, ADB_PERIOD, ADB_SLASH
};

enum class Keypad { Standard, US, French };

struct Layout {
    std::string_view plain;
    std::string_view shift;
    char decimal;
    std::string_view iso = "<>";
    Keypad keypad = Keypad::Standard;
    bool national_case = true;
};

// KeyGLU configuration byte 1, low nibble. Appendix B gives the legends.
// These are 7-bit latch bytes in the corresponding IIgs character set.
// For example German { | } display as ä ö ü. The UK uses the US bytes
// with a different glyph for #. French retains the extra host @/# key.
inline constexpr Layout us = {
    "`1234567890-=" "qwertyuiop[]\\" "asdfghjkl;'" "zxcvbnm,./",
    "~!@#$%^&*()_+" "QWERTYUIOP{}|"  "ASDFGHJKL:\"" "ZXCVBNM<>?", '.', "<>", Keypad::US
};
inline constexpr Layout layouts[] = {
    us, {us.plain, us.shift, '.'},
    { // French
        "@&{\"'(]}!\\@)-" "azertyuiop^$`" "qsdfghjklm|" "wxcvbn,;:=",
        "#1234567890[_"  "AZERTYUIOP~*#" "QSDFGHJKLM%" "WXCVBN?./+", ',', "<>", Keypad::French
    },
    { // Danish
        ";1234567890-=" "qwertyuiop}'`" "asdfghjkl{|"  "zxcvbnm,./",
        ":!@#$%^&*()_+" "QWERTYUIOP]\"~" "ASDFGHJKL[\\" "ZXCVBNM<>?", ','
    },
    { // Spanish
        "<1234567890-=" "qwertyuiop'`~" "asdfghjkl|;"  "zxcvbnm,.}",
        ">[]#$%/&*()_+" "QWERTYUIOP{^@" "ASDFGHJKL\\:" "ZXCVBNM?!\"", ','
    },
    { // Italian QZERTY
        "<&\"'(\\})#{]-=" "qzertyuiop~$@" "asdfghjklm`" "wxcvbn,;:|",
        ">1234567890_+"  "QZERTYUIOP^*[" "ASDFGHJKLM%" "WXCVBN?./!", ','
    },
    { // German
        "<1234567890~'" "qwertzuiop}+#" "asdfghjkl|{"  "yxcvbnm,.-",
        ">!\"@$%&/()=?`" "QWERTZUIOP]*^" "ASDFGHJKL\\[" "YXCVBNM;:_", ','
    },
    { // Swedish
        "<1234567890+'" "qwertyuiop}~@" "asdfghjkl|{"  "zxcvbnm,.-",
        ">!\"#$%&/()=?`" "QWERTYUIOP]^*" "ASDFGHJKL\\[" "ZXCVBNM;:_", ','
    },
    { // Dvorak
        "`1234567890[]" "',.pyfgcrl/=\\" "aoeuidhtns-" ";qjkxbmwvz",
        "~!@#$%^&*(){}" "\"<>PYFGCRL?+|" "AOEUIDHTNS_" ":QJKXBMWVZ", '.'
    },
    { // French Canadian, French display
        "~1234567890-=" "qwertyuiop@|`" "asdfghjkl;'"  "zxcvbnm,.{",
        "/![#$%]&*()_+" "QWERTYUIOP}^?" "ASDFGHJKL:\"" "ZXCVBNM<>\\", '.'
    }
};

// Host typing uses modern positions in the guest-selected language. These
// strings hold IIgs bytes, as above. Keep the ROM layouts for SendInfo $11.
// Each pair covers number, Q, A, Z rows followed by keypad and ISO keys.
inline constexpr Layout british = {
    "`1234567890-=" "qwertyuiop[]#" "asdfghjkl;'" "zxcvbnm,./",
    "~!\"#$%^&*()_+" "QWERTYUIOP{}~" "ASDFGHJKL:@" "ZXCVBNM<>?", '.', "\\|"
};
inline constexpr Layout british_mac = {us.plain, us.shift, '.', "`~"};
inline constexpr Layout danish = {
    "@1234567890+'" "qwertyuiop}~'" "asdfghjkl{|"  "zxcvbnm,.-",
    "~!\"#$%&/()=?`" "QWERTYUIOP]^*" "ASDFGHJKL[\\" "ZXCVBNM;:_", ','
};
inline constexpr Layout spanish = {
    "{1234567890'[" "qwertyuiop`+}" "asdfghjkl|'"  "zxcvbnm,.-",
    "~!\"#$%&/()=?]" "QWERTYUIOP^*@" "ASDFGHJKL\\{" "ZXCVBNM;:_", ','
};
inline constexpr Layout latin_american = {
    "~1234567890']" "qwertyuiop`+}" "asdfghjkl|'"  "zxcvbnm,.-",
    "{!\"#$%&/()=?[" "QWERTYUIOP^*@" "ASDFGHJKL\\{" "ZXCVBNM;:_", ','
};
inline constexpr Layout spanish_mac = {
    "<1234567890-=" "qwertyuiop'`'" "asdfghjkl|;"  "zxcvbnm,.}",
    ">[!#$%/&*()_+" "QWERTYUIOP{^\"" "ASDFGHJKL\\:" "ZXCVBNM]?@", ','
};
inline constexpr Layout italian = {
    "<1234567890'~" "qwertyuiop}+`" "asdfghjkl|{"  "zxcvbnm,.-",
    ">!\"#$%&/()=?^" "QWERTYUIOP]*@" "ASDFGHJKL\\[" "ZXCVBNM;:_", ',', "<>", Keypad::Standard, false
};
inline constexpr Layout german = {
    "^1234567890~'" "qwertzuiop}+#" "asdfghjkl|{"  "yxcvbnm,.-",
    ">!\"@$%&/()=?`" "QWERTZUIOP]*'" "ASDFGHJKL\\[" "YXCVBNM;:_", ','
};
inline constexpr Layout swedish = {
    "@1234567890+'" "qwertyuiop}~'" "asdfghjkl|{"  "zxcvbnm,.-",
    "~!\"#$%&/()=?`" "QWERTYUIOP]^*" "ASDFGHJKL\\[" "ZXCVBNM;:_", ','
};
inline constexpr Layout canadian = {
    "#1234567890-=" "qwertyuiop^\\<" "asdfghjkl;`" "zxcvbnm,.{",
    "]!\"/$%?&*()_+" "QWERTYUIOP[~>"  "ASDFGHJKL:|" "ZXCVBNM'.\\", '.', "@}"
};
inline constexpr Layout canadian_csa = {
    "/1234567890-=" "qwertyuiop^\\@" "asdfghjkl;}" "zxcvbnm,.{",
    "`!@#$%?&*()_+" "QWERTYUIOP~\\@" "ASDFGHJKL:}" "ZXCVBNM'\"{", '.', "||"
};

// Preserve the original French SDL mapping, including the handling of
// uncommon ISO and keypad aliases.
constexpr SDL_Scancode host_scancode(uint8_t lang, SDL_Scancode scan) {
    if (lang != 2) {
        if (scan == SDL_SCANCODE_NONUSHASH) return SDL_SCANCODE_BACKSLASH;
        if (scan == SDL_SCANCODE_KP_COMMA) return SDL_SCANCODE_KP_PERIOD;
    }
    return scan;
}

// Probe only differences within the selected language. A US input source
// must not override a guest's Spanish selection, for example.
template<class Lookup>
constexpr const Layout &typing_layout(uint8_t lang, Lookup lookup) {
    switch (lang) {
        case 1: return lookup(SDL_SCANCODE_3, true) == U'£' &&
                       lookup(SDL_SCANCODE_2, true) == '@' ? british_mac : british;
        case 2: return layouts[2]; // Keep the existing user-tested French mapping.
        case 3: return danish;
        case 4:
            if (lookup(SDL_SCANCODE_EQUALS, false) == U'¿') return latin_american;
            if (lookup(SDL_SCANCODE_1, true) == U'¡') return spanish_mac;
            return spanish;
        case 5: return lookup(SDL_SCANCODE_W, false) == 'z' &&
                       lookup(SDL_SCANCODE_Q, false) == 'q' ? layouts[5] : italian;
        case 6: return german;
        case 7: return swedish;
        case 8: return layouts[8];
        case 9: return lookup(SDL_SCANCODE_BACKSLASH, false) == U'à' ? canadian_csa : canadian;
        default: return us;
    }
}

static_assert([] {
    for (auto layout : layouts)
        if (layout.plain.size() != std::size(positions) || layout.shift.size() != std::size(positions))
            return false;
    for (auto layout : {british, british_mac, danish, spanish, latin_american,
                        spanish_mac, italian, german, swedish, canadian, canadian_csa})
        if (layout.plain.size() != std::size(positions) || layout.shift.size() != std::size(positions)
            || layout.iso.size() != 2) return false;
    return true;
}());

inline uint8_t map_key(const Layout &layout, uint8_t code, adb_mod_key_t mods) {
    for (size_t i = 0; i < std::size(positions); ++i) {
        if (positions[i] != code) continue;
        const uint8_t plain = layout.plain[i];
        const uint8_t shifted = layout.shift[i];
        const bool letter = plain >= 'a' && plain <= 'z';
        if (mods.ctrl) {
            if (letter) return plain - 'a' + 1;
            if (mods.shift && (shifted == '@' || shifted == '^') &&
                (code == ADB_2 || code == ADB_6)) return shifted & 0x1f;
            return plain;
        }
        // Some national letters occupy punctuation slots, e.g. ü/Ü.
        const bool national = layout.national_case && plain >= '{' && plain <= '}' && shifted == plain - 32;
        return mods.shift || (mods.caps && (letter || national)) ? shifted : plain;
    }

    // Retain the existing US and French host mappings. Original hardware
    // keypad positions are handled separately by original_key().
    if (mods.shift && layout.keypad == Keypad::US) {
        if (code >= ADB_KEYPAD_0 && code <= ADB_KEYPAD_9 && code != 0x5a) {
            const int digit = code - ADB_KEYPAD_0 - (code >= ADB_KEYPAD_8);
            if (!mods.ctrl) return ")!@#$%^&*("[digit];
            if (digit == 2) return 0;
            if (digit == 6) return 0x1e;
        }
        if (code == ADB_KEYPAD_DIVIDE && !mods.ctrl) return '?';
    }
    if (mods.shift && !mods.ctrl && layout.keypad != Keypad::Standard) {
        if (code == ADB_KEYPAD_PERIOD) return layout.keypad == Keypad::French ? '?' : '>';
        if (code == ADB_KEYPAD_MINUS) return '_';
        if (code == ADB_KEYPAD_EQUAL) return '+';
    }
    switch (code) {
        case ADB_ISO_102: return layout.iso[mods.shift && !mods.ctrl];
        case ADB_RETURN:
        case ADB_KEYPAD_ENTER: return 0x0d;
        case ADB_TAB: return 0x09;
        case ADB_SPACE: return ' ';
        case ADB_DELETE: return 0x7f;
        case ADB_ESCAPE: return 0x1b;
        case ADB_LEFT_ARROW: return 0x08;
        case ADB_RIGHT_ARROW: return 0x15;
        case ADB_DOWN_ARROW: return 0x0a;
        case ADB_UP_ARROW: return 0x0b;
        case ADB_KEYPAD_PERIOD: return layout.decimal;
        case ADB_KEYPAD_MULTIPLY: return '*';
        case ADB_KEYPAD_PLUS: return '+';
        case ADB_KEYPAD_DIVIDE: return '/';
        case ADB_KEYPAD_MINUS: return '-';
        case ADB_KEYPAD_EQUAL: return '=';
        case ADB_KEYPAD_8: return '8';
        case ADB_KEYPAD_9: return '9';
        default:
            if (code >= ADB_KEYPAD_0 && code <= ADB_KEYPAD_7) return '0' + code - ADB_KEYPAD_0;
            return code >= 0x3f && code <= ADB_KEYPAD_9 ? 0xff : 0;
    }
}

inline uint8_t map_key(uint8_t lang, uint8_t code, adb_mod_key_t mods) {
    return map_key(lang < std::size(layouts) ? layouts[lang] : us, code, mods);
}

// Translate a position on the original IIgs keyboard. The left-of-space
// French key uses the ISO legend, but retains ADB_GRAVE on the wire.
inline uint8_t original_key(uint8_t lang, uint8_t position, adb_mod_key_t mods) {
    // KeyGLU reads keypad characters directly, bypassing the shifted
    // typing rows. Only decimal ($AE) swaps period and comma with Shift.
    if (position >= ADB_KEYPAD_PERIOD && position <= ADB_KEYPAD_9) {
        if (position == ADB_KEYPAD_PERIOD && mods.shift)
            return map_key(lang, position, {}) == '.' ? ',' : '.';
        mods.shift = 0;
    }
    if (lang == 2 && position == ADB_GRAVE) position = ADB_ISO_102;
    return map_key(lang, position, mods);
}

} // namespace adb_ascii
