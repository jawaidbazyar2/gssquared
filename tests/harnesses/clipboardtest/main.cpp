#include "display/text_screen.hpp"
#include "util/KeyboardPaste.hpp"
#include <array>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s failed\n", __LINE__, #expr); \
    return 1; \
} } while (0)

int main() {
    CHECK(normalize_keyboard_paste("").empty());
    CHECK(normalize_keyboard_paste("a\r\nb\nc\rd\r\n") == "a\rb\rc\rd\r");
    CHECK(normalize_keyboard_paste("\r\n\r\n\n\r\r") == "\r\r\r\r\r");

    std::array<uint8_t, 0x20000> ram;
    ram.fill(0xa0);
    VideoSoftSwitches ss;
    auto copy = [&] { return text_page::visible_text(ram.data(), ram.size(), ss, false); };
    CHECK(copy().empty());
    ram[0x401] = 0x01; // inverse A
    ram[0x402] = 0x42; // flashing B
    ram[0x403] = 0xe3; // lowercase c
    ram[0x500] = 0xc4; // row 2
    CHECK(copy() == " ABc\n\nD");
    CHECK(normalize_keyboard_paste(copy()) == " ABc\r\rD");
    CHECK(text_page::screen_ascii(0x81, false, true) == 'A');
    CHECK(text_page::screen_ascii(0x61, false, false) == '!');
    CHECK(text_page::screen_ascii(0x61, true, false) == 'a');
    ss.altcharset = true;
    CHECK(copy() == " A c\n\nD");
    ss.altcharset = false;

    ss.page = DISPLAY_PAGE_2;
    ram[0x800] = 0xc2;
    ram[0x10800] = 0xc1;
    CHECK(copy() == "B");
    ss.col80 = true;
    CHECK(copy() == "AB");
    CHECK(text_page::visible_text(ram.data(), 0x10000, ss, false).empty());
    ss.store80 = true;
    ram[0x10400] = 0xda;
    CHECK(copy() == "Z  A B c\n\n D");

    ss.mode = GRAPHICS_MODE;
    CHECK(copy().empty());
    ss.split = SPLIT_SCREEN;
    ram[0x10650] = 0xc1; // row 20, aux
    ram[0x7f7] = 0xc2;   // row 23, last main column
    CHECK(copy() == "A\n\n\n" + std::string(79, ' ') + "B");
    ss.new_video = 0x80;
    CHECK(copy().empty());
    return 0;
}
