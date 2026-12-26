// Standalone OSK harness. No emulator, SDL window or ROM is needed for phase 1.
#include "ui/osk/IIgsKeyboard.hpp"
#include "devices/adb/ADB_ASCII.hpp"

#include <algorithm>
#include <bitset>
#include <cstdio>

namespace {
using namespace osk;
using namespace osk::iigs;

constexpr const char *languages[] = {
    "US", "UK", "French", "Danish", "Spanish", "Italian", "German",
    "Swedish", "Dvorak", "French Canadian"
};
static_assert(std::size(languages) == std::size(adb_ascii::layouts));

int failures = 0;

void check(bool ok, const char *message, int code = -1, int lang = -1) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s (key %d, language %d)\n", message, code, lang);
    ++failures;
}

bool overlaps(Rect a, Rect b) {
    return std::max(a.x, b.x) < std::min(a.x + a.width, b.x + b.width)
        && std::max(a.y, b.y) < std::min(a.y + a.height, b.y + b.height);
}

void test_geometry() {
    std::bitset<256> ids;
    std::bitset<256> codes;
    int shifts = 0;
    for (const auto &key : keys) {
        check(!ids.test(key.id), "duplicate cap", key.id);
        ids.set(key.id);
        if (key.code == ADB_LEFT_SHIFT) ++shifts;
        else check(!codes.test(key.code), "duplicate native code", key.code);
        codes.set(key.code);
        check(key.code <= ADB_POWER && key.code != ADB_ISO_102, "non-native code", key.id);
        for (auto r : {key.body, key.extension}) {
            if (!r.width && !r.height) continue;
            check(r.x >= 0 && r.y >= 0 && r.width > 0 && r.height > 0 &&
                  r.x + r.width <= width && r.y + r.height <= height, "bounds", key.id);
            check(hit_test(r.x + r.width / 2, r.y + r.height / 2) == &key, "hit test", key.id);
            for (const auto &other : keys) {
                if (other.id == key.id) continue;
                check(!overlaps(r, other.body) && !overlaps(r, other.extension), "overlap", key.id);
            }
        }
    }
    check(shifts == 2, "both Shift caps");
    for (auto code : adb_ascii::positions) check(codes.test(code), "missing position", code);
    check(!hit_test(-1, 2) && !hit_test(15.5f, 3) && !hit_test(1.98f, 1.5f), "gaps");
    auto hit = [](float x, float y, int code) {
        auto key = hit_test(x, y);
        check(key && key->code == code, "unexpected physical position", code);
    };
    hit(13, 2.6f, ADB_RIGHT_BRACKET);
    hit(14, 2.6f, ADB_RETURN);
    hit(13, 3.6f, ADB_RETURN);
    hit(4.5f, 5.6f, ADB_GRAVE);
    hit(10.5f, 5.6f, ADB_BACKSLASH);
    hit(19.5f, 5.6f, ADB_KEYPAD_ENTER);
    hit(17.5f, 5.6f, ADB_KEYPAD_0);
}

void test_legends(uint8_t lang) {
    std::bitset<256> expected, reachable;
    const auto &layout = adb_ascii::layouts[lang];
    for (size_t i = 0; i < std::size(adb_ascii::positions); ++i) {
        const auto code = adb_ascii::positions[i];
        const bool french_iso = lang == 2 && code == ADB_GRAVE;
        const char plain = french_iso ? '<' : layout.plain[i];
        const char shifted = french_iso ? '>' : layout.shift[i];
        expected.set(plain);
        expected.set(shifted);

        // Caps follows letter identity, including letters in punctuation slots.
        const auto lower = glyph(lang, plain);
        const bool letter = (plain >= 'a' && plain <= 'z') || lower == "æ" || lower == "ø" ||
                            lower == "å" || lower == "ñ" || lower == "ä" || lower == "ö" || lower == "ü";
        adb_mod_key_t mods{};
        mods.caps = 1;
        check(adb_ascii::original_key(lang, code, mods) == (letter ? shifted : plain),
              "Caps byte", code, lang);
        mods.shift = 1;
        check(adb_ascii::original_key(lang, code, mods) == shifted, "Shift+Caps byte", code, lang);
    }
    for (const auto &key : keys) {
        for (int state : {0, 1, 4, 5}) {
            adb_mod_key_t mods{};
            mods.value = state;
            const auto text = legend(key, lang, mods);
            check(!text.empty(), "empty legend", key.id, lang);
            if (key.label.empty()) {
                const auto byte = adb_ascii::original_key(lang, key.code, mods);
                check(text == glyph(lang, byte), "incorrect glyph", key.id, lang);
                if (!mods.caps && key.code < ADB_KEYPAD_PERIOD) reachable.set(byte);
            } else {
                check(text == key.label, "changed fixed legend", key.id, lang);
            }
            mods.ctrl = mods.open = mods.closed = 1;
            check(legend(key, lang, mods) == text, "hidden chord legend", key.id, lang);
        }
    }
    check(expected == reachable, "printable repertoire differs", -1, lang);
}

void test_examples() {
    auto expect = [](int lang, int code, const char *plain, const char *shift, const char *caps) {
        const auto key = std::find_if(keys.begin(), keys.end(), [=](const Key &k) { return k.code == code; });
        check(key != keys.end(), "missing key", code, lang);
        if (key == keys.end()) return;
        adb_mod_key_t mods{};
        check(legend(*key, lang, mods) == plain, "plain legend", code, lang);
        mods.shift = 1;
        check(legend(*key, lang, mods) == shift, "Shift legend", code, lang);
        mods.shift = 0;
        mods.caps = 1;
        check(legend(*key, lang, mods) == caps, "Caps legend", code, lang);
    };
    expect(0, ADB_2, "2", "@", "2");
    expect(1, ADB_3, "3", "£", "3");
    expect(2, ADB_GRAVE, "<", ">", "<");
    expect(2, ADB_2, "é", "2", "é");
    for (int lang = 0; lang < 10; ++lang) {
        expect(lang, ADB_KEYPAD_MINUS, "-", "-", "-");
        expect(lang, ADB_KEYPAD_EQUAL, "=", "=", "=");
        expect(lang, ADB_KEYPAD_DIVIDE, "/", "/", "/");
        expect(lang, ADB_KEYPAD_2, "2", "2", "2");
        if (lang >= 2 && lang <= 7) expect(lang, ADB_KEYPAD_PERIOD, ",", ".", ",");
        else expect(lang, ADB_KEYPAD_PERIOD, ".", ",", ".");
    }
    expect(3, ADB_SEMICOLON, "æ", "Æ", "Æ");
    expect(4, ADB_2, "2", "¿", "2");
    expect(4, ADB_BACKSLASH, "~", "§", "~");
    expect(4, ADB_SEMICOLON, "ñ", "Ñ", "Ñ");
    expect(5, ADB_W, "z", "Z", "Z");
    expect(5, ADB_SEMICOLON, "m", "M", "M");
    expect(6, ADB_LEFT_BRACKET, "ü", "Ü", "Ü");
    expect(7, ADB_LEFT_BRACKET, "å", "Å", "Å");
    expect(8, ADB_S, "o", "O", "O");
    expect(9, ADB_SLASH, "é", "ç", "é");
}

void dump(uint8_t lang) {
    std::printf("%s\n", languages[lang]);
    for (int state : {0, 1, 4}) {
        adb_mod_key_t mods{};
        mods.value = state;
        std::printf("\n%s\n", mods.shift ? "Shift" : mods.caps ? "Caps Lock" : "Plain");
        for (int row = 0; row < 6; ++row) {
            for (const auto &key : keys) {
                if (static_cast<int>(key.body.y) != row) continue;
                if (key.body.x == 16) std::printf("    ");
                std::printf(" [%s]", legend(key, lang, mods).c_str());
            }
            std::puts("");
        }
    }
}
} // namespace

int test_input();
int window_test(bool manual, const char *capture);
int main(int argc, char **argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--window") return window_test(true, nullptr);
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--window-test")
        return window_test(false, argc == 3 ? argv[2] : nullptr);
    if (argc == 3 && std::string_view(argv[1]) == "--layout" &&
        std::string_view(argv[2]).size() == 1 && argv[2][0] >= '0' && argv[2][0] <= '9') {
        dump(argv[2][0] - '0');
        return 0;
    }
    if (argc > 1 && (argc != 2 || std::string_view(argv[1]) != "--self-test")) {
        std::fprintf(stderr, "Usage: osktest [--self-test | --layout 0-9 | --window | --window-test [image.bmp]]\n");
        return 2;
    }
    failures += test_input();
    test_geometry();
    for (uint8_t lang = 0; lang < std::size(languages); ++lang) test_legends(lang);
    test_examples();
    std::printf("%zu keys, %zu layouts, %d failures\n", keys.size(), std::size(languages), failures);
    return failures != 0;
}
