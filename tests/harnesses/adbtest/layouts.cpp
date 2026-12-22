// Standalone hardware-free test. See Docs/KeyboardShortcuts.md.
#include "devices/adb/ADB_Keyboard.hpp"
#include "devices/adb/ADB_ASCII.hpp"
#include <fstream>
#include <iterator>
#include <vector>

// Use default Apple-key preferences without loading emulator settings.
SystemSettings &SystemSettings::instance() {
    static SystemSettings settings;
    return settings;
}

static int failures = 0;
static void check(int lang, int code, int mods, int got, int expected) {
    if (got == expected) return;
    fprintf(stderr, "layout %d key %02x mods %d got %02x expected %02x\n",
            lang, code, mods, got, expected);
    ++failures;
}

// Independent lookup using the compressed tables in a local KeyGLU ROM.
// Both revisions share the character tables, with different matrix offsets.
static void compare_rom(const char *path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> rom(std::istreambuf_iterator<char>(file), {});
    if (rom.size() != 3072 && rom.size() != 4096) {
        fprintf(stderr, "Missing or unexpected ROM size for %s\n", path);
        ++failures;
        return;
    }
    const bool later = rom.size() == 4096;
    const int base = later ? 0xd00 : 0x900;
    for (int lang = 0; lang < 10; ++lang) {
        const int format = rom.at((later ? 0xb13 : 0x727) + lang);
        // Keypad entries are direct bytes, separate from the main matrix.
        // ROM 01 $1A90 and ROM 03 $FA54 toggle bit 1 of the decimal
        // byte for format bit 7 and again for Shift (default decimal mode).
        for (auto code : {ADB_KEYPAD_PERIOD, ADB_KEYPAD_MULTIPLY, ADB_KEYPAD_PLUS,
                          ADB_KEYPAD_DIVIDE, ADB_KEYPAD_MINUS, ADB_KEYPAD_EQUAL,
                          ADB_KEYPAD_0, ADB_KEYPAD_1, ADB_KEYPAD_2, ADB_KEYPAD_3,
                          ADB_KEYPAD_4, ADB_KEYPAD_5, ADB_KEYPAD_6, ADB_KEYPAD_7,
                          ADB_KEYPAD_8, ADB_KEYPAD_9}) {
            const int raw = rom.at((later ? 0xb1d : 0x731) + code);
            for (int shift = 0; shift <= 1; ++shift) {
                int expected = raw & 0x7f;
                if (raw == 0xae && ((format >> 7) ^ shift)) expected ^= 2;
                adb_mod_key_t mods{};
                mods.shift = shift;
                check(lang, code, shift, adb_ascii::original_key(lang, code, mods), expected);
            }
        }
        for (auto code : adb_ascii::positions) {
            const int matrix = rom.at((later ? 0xb1d : 0x731) + code);
            int key = rom.at((later ? 0xc7e : 0x8a3) + matrix);
            if (key & 64) {
                key &= 63;
                if (lang == 6 && (key == 4 || key == 6)) key = rom.at(base + 0x19a + key);
                if (key < 6 && (lang == 2 || (lang == 5 && key != 1 && key != 3)))
                    key = rom.at(base + 0x193 + key) & 63;
            }
            if (lang == 8 && key < 30) key = rom.at(base + 0x1b3 + key);
            const int symbol = key < 35 ? rom.at(base + 0x1d1 + key) : key - 26;
            for (int shift = 0; shift <= 1; ++shift) {
                int value = symbol;
                if (symbol < 128) {
                    // Each block holds two rows of 21 symbols and a final
                    // row of 11. The ten digits are implicit in that row.
                    int row = shift ? 1 : 2;
                    if (lang == 2 || (lang == 5 && symbol >= 11)) row = shift ? 2 : 1;
                    if (symbol >= 11 && row == 2) {
                        value = '0' + symbol - 11;
                    } else {
                        value = rom.at(base + 53 * (format & 7) + 21 * row + symbol);
                        if ((value & 0xc0) == 0x80)
                            value = rom.at(base + 0x109 + 2 * (format & 0x70) + (value & 31));
                    }
                }
                if (value & 128) value = (value & 31) + (shift ? 64 : 96);
                adb_mod_key_t mods{};
                mods.shift = shift;
                check(lang, code, shift, adb_ascii::original_key(lang, code, mods), value);
            }
        }
    }
}

int main(int argc, char **argv) {
    ADB_Keyboard keyboard;
    auto press = [&](SDL_Scancode scan) {
        SDL_Event event{};
        event.key.scancode = scan;
        event.type = SDL_EVENT_KEY_DOWN;
        keyboard.map_sdl_to_adb_key_enqueue(event);
        event.type = SDL_EVENT_KEY_UP;
        keyboard.map_sdl_to_adb_key_enqueue(event);
        event.type = SDL_EVENT_FIRST;
        keyboard.process_event(event);
        auto data = keyboard.talk(0, 0);
        check(0, scan, 0, data.data[1], data.data[0] | 128);
        return data.data[0];
    };
    // Check the complete SDL -> raw ADB path in physical row order.
    constexpr SDL_Scancode scans[] = {
        SDL_SCANCODE_GRAVE, SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4,
        SDL_SCANCODE_5, SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9,
        SDL_SCANCODE_0, SDL_SCANCODE_MINUS, SDL_SCANCODE_EQUALS,
        SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_E, SDL_SCANCODE_R, SDL_SCANCODE_T,
        SDL_SCANCODE_Y, SDL_SCANCODE_U, SDL_SCANCODE_I, SDL_SCANCODE_O, SDL_SCANCODE_P,
        SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET, SDL_SCANCODE_BACKSLASH,
        SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D, SDL_SCANCODE_F, SDL_SCANCODE_G,
        SDL_SCANCODE_H, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L, SDL_SCANCODE_SEMICOLON,
        SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_V,
        SDL_SCANCODE_B, SDL_SCANCODE_N, SDL_SCANCODE_M, SDL_SCANCODE_COMMA, SDL_SCANCODE_PERIOD,
        SDL_SCANCODE_SLASH
    };
    static_assert(std::size(scans) == std::size(adb_ascii::positions));
    for (size_t i = 0; i < std::size(scans); ++i)
        check(0, scans[i], 0, press(scans[i]), adb_ascii::positions[i]);

    auto test = [&](int lang, SDL_Scancode scan, int raw, int plain, int shift, int caps, int ctrl) {
        const auto code = press(adb_ascii::host_scancode(lang, scan));
        check(lang, scan, 0, code, raw);
        for (int bits = 0; bits < 8; ++bits) {
            adb_mod_key_t mods{};
            mods.value = bits;
            check(lang, raw, bits, adb_ascii::map_key(lang, code, mods),
                  mods.ctrl ? ctrl : mods.shift ? shift : mods.caps ? caps : plain);
        }
    };
    test(0, SDL_SCANCODE_A, ADB_A, 'a', 'A', 'A', 1);
    test(1, SDL_SCANCODE_3, ADB_3, '3', '#', '3', '3');
    test(2, SDL_SCANCODE_Q, ADB_Q, 'a', 'A', 'A', 1);
    test(2, SDL_SCANCODE_GRAVE, ADB_GRAVE, '@', '#', '@', '@');
    test(2, SDL_SCANCODE_NONUSBACKSLASH, ADB_ISO_102, '<', '>', '<', '<');
    test(3, SDL_SCANCODE_SEMICOLON, ADB_SEMICOLON, '{', '[', '[', '{');
    test(4, SDL_SCANCODE_SEMICOLON, ADB_SEMICOLON, '|', '\\', '\\', '|');
    test(5, SDL_SCANCODE_W, ADB_W, 'z', 'Z', 'Z', 26);
    test(6, SDL_SCANCODE_Y, ADB_Y, 'z', 'Z', 'Z', 26);
    test(6, SDL_SCANCODE_NONUSHASH, ADB_BACKSLASH, '#', '^', '#', '#');
    test(7, SDL_SCANCODE_LEFTBRACKET, ADB_LEFT_BRACKET, '}', ']', ']', '}');
    test(8, SDL_SCANCODE_SEMICOLON, ADB_SEMICOLON, 's', 'S', 'S', 19);
    test(9, SDL_SCANCODE_SLASH, ADB_SLASH, '{', '\\', '{', '{');
    test(15, SDL_SCANCODE_Y, ADB_Y, 'y', 'Y', 'Y', 25);
    for (int lang = 0; lang < 10; ++lang) {
        int decimal = lang >= 2 && lang <= 7 ? ',' : '.';
        int shifted = lang == 0 ? '>' : lang == 2 ? '?' : decimal;
        test(lang, SDL_SCANCODE_KP_PERIOD, ADB_KEYPAD_PERIOD, decimal, shifted, decimal, decimal);
        if (lang != 2) test(lang, SDL_SCANCODE_KP_COMMA, ADB_KEYPAD_PERIOD, decimal, shifted, decimal, decimal);
        test(lang, SDL_SCANCODE_LEFT, ADB_LEFT_ARROW, 8, 8, 8, 8);
    }
    test(2, SDL_SCANCODE_KP_MINUS, ADB_KEYPAD_MINUS, '-', '_', '-', '-');
    static_assert(adb_ascii::host_scancode(2, SDL_SCANCODE_NONUSHASH) == SDL_SCANCODE_NONUSHASH);
    static_assert(adb_ascii::host_scancode(2, SDL_SCANCODE_KP_COMMA) == SDL_SCANCODE_KP_COMMA);

    // A mismatched or unknown OS input source must follow the IIgs language.
    using namespace adb_ascii;
    auto unknown = [](SDL_Scancode, bool) { return 0u; };
    auto modern = [&](int lang, SDL_Scancode scan, int plain, int shift, int caps) {
        const auto code = press(host_scancode(lang, scan));
        const auto &layout = typing_layout(lang, unknown);
        for (int bits : {0, 1, 4}) {
            adb_mod_key_t mods{};
            mods.value = bits;
            check(lang, scan, bits, map_key(layout, code, mods), bits == 4 ? caps : bits ? shift : plain);
        }
    };
    modern(1, SDL_SCANCODE_2, '2', '"', '2');
    modern(3, SDL_SCANCODE_7, '7', '/', '7');
    modern(4, SDL_SCANCODE_EQUALS, '[', ']', '[');
    modern(4, SDL_SCANCODE_2, '2', '"', '2');
    modern(4, SDL_SCANCODE_BACKSLASH, '}', '@', '}');
    modern(4, SDL_SCANCODE_SEMICOLON, '|', '\\', '\\');
    modern(5, SDL_SCANCODE_W, 'w', 'W', 'W');
    modern(5, SDL_SCANCODE_M, 'm', 'M', 'M');
    modern(5, SDL_SCANCODE_SEMICOLON, '|', '\\', '|');
    modern(6, SDL_SCANCODE_GRAVE, '^', '>', '^');
    modern(7, SDL_SCANCODE_BACKSLASH, 39, '*', 39);
    modern(9, SDL_SCANCODE_3, '3', '/', '3');
    auto variant = [&](int lang, SDL_Scancode marker, bool shifted, char32_t legend,
                       const Layout &expected) {
        auto lookup = [&](SDL_Scancode key, bool shift) {
            if (key == marker && shift == shifted) return legend;
            if (key == SDL_SCANCODE_2 && shift) return U'@';
            if (key == SDL_SCANCODE_Q && !shift) return U'q';
            return U' ';
        };
        check(lang, marker, shifted, &typing_layout(lang, lookup) == &expected, 1);
    };
    variant(1, SDL_SCANCODE_3, true, U'£', british_mac);
    variant(2, SDL_SCANCODE_6, false, U'-', layouts[2]);
    variant(4, SDL_SCANCODE_EQUALS, false, U'¿', latin_american);
    variant(4, SDL_SCANCODE_1, true, U'¡', spanish_mac);
    variant(5, SDL_SCANCODE_W, false, U'z', layouts[5]);
    variant(9, SDL_SCANCODE_BACKSLASH, false, U'à', canadian_csa);
    for (int i = 1; i < argc; ++i) compare_rom(argv[i]);
    printf("%d ROMs checked, %d failures\n", argc - 1, failures);
    return failures != 0;
}
