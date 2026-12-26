#!/usr/bin/env python3
"""Run against a disposable IIgs debug session. Replaces guest RAM and quits.
See Docs/KeyboardShortcuts.md for the commands and screenshot location.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import sys
import time

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
from gs2debug import Client, MEM_MAIN, REG_PC, REG_PB, REG_DB, REG_E, REG_P
from gs2debug.keys import ascii_to_key, KMOD_LSHIFT, SCANCODE_LSHIFT

# Use a US host input source to test default modern layouts. Each case
# lists US positions and the plain and shifted seven-bit latch bytes.
CASES = [
    ("US", 0, "qaz1236[];'/", "qaz1236[];'/", 'QAZ!@#^{}:"?'),
    ("UK", 1, "qaz1236[];'/", "qaz1236[];'/", 'QAZ!"#^{}:@?'),
    ("French", 2, "qawz26790;'/", "aqzw{]}\\@m|=", "AQZW26790M%+"),
    ("Danish", 3, "qa23[];'\\,./", "qa23}~{|',.-", 'QA"#]^[\\*;:_'),
    ("Spanish", 4, "n12=[];'\\,./", "n12[`+|'},.-", 'N!"]^*\\{@;:_'),
    ("Italian", 5, "wzm3-=[];'\\/", "wzm3'~}+|{`-", 'WZM#?^]*\\[@_'),
    ("German", 6, "yz23-[];'\\,/", "zy23~}+|{#,-", 'ZY"@?]*\\[\';_'),
    ("Swedish", 7, "yz23-[];'\\,/", "yz23+}~|{',-", 'YZ"#?]^\\[*;_'),
    ("Dvorak", 0, "qwertyasdf;z", "',.pyfaoeus;", '"<>PYFAOEUS:'),
    ("French Canadian", 2, "qaz236[];'/\\", "qaz236^\\;`{<", 'QAZ"/?[~:|\\>'),
]

BANK = 0xE00000
FIRST_ROW = 7
PLAIN, SHIFT = 24, 33
KEY_NAMES = dict(zip("=[];'\\,./-", ("EQUALS", "LEFT BRACKET", "RIGHT BRACKET", "SEMICOLON",
                                   "QUOTE", "BACKSLASH", "COMMA", "PERIOD", "SLASH", "MINUS")))


def row(n):
    return 0x400 + (n % 8) * 128 + (n // 8) * 40


def wait_for(predicate, description):
    deadline = time.monotonic() + 4
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(.015)
    raise TimeoutError(description)


def setup(c, lang, display, name, keys):
    c.pause()
    c.write_mem(MEM_MAIN, BANK + 0x400, b"\xa0" * 1024)

    def label(line, col, text):
        c.write_mem(MEM_MAIN, BANK + row(line) + col, bytes(ord(ch) | 128 for ch in text))

    label(2, 3, "APPLE IIGS   /   " + name.upper())
    label(5, 3, "US POSITION        PLAIN    SHIFT")
    for pos, ch in enumerate(keys):
        label(FIRST_ROW + pos, 3, KEY_NAMES.get(ch, ch.upper()))

    # 65816, PB = DB = E0. Set text page 1, white on black, 40 columns.
    # $C02B selects the display. KeyGLU command $06 at $C026 sets
    # the keyboard layout and disables repeat for the test.
    program = bytearray([0x78])  # SEI
    for reg, value in [(0x29, 0x41), (0x51, 0), (0x54, 0), (0x0c, 0), (0x22, 0xf0),
                       (0x2b, display << 5), (0x26, 6), (0x26, 0x32),
                       (0x26, display << 4 | lang), (0x26, 0x44), (0x10, 0)]:
        program.extend([0xa9, value, 0x8d, reg, 0xc0])  # LDA #value / STA $C0xx
    program.extend(bytes.fromhex("a9 01 8d 00 30"))  # ready flag
    for col in (PLAIN, SHIFT):
        for pos in range(len(keys)):
            # Poll $C000 until strobed, echo directly to text RAM, acknowledge $C010.
            program.extend(bytes.fromhex("ad 00 c0 10 fb 8d"))
            program.extend((row(FIRST_ROW + pos) + col).to_bytes(2, "little"))
            program.extend(bytes.fromhex("ad 10 c0"))
    program.extend(b"\x80\xfe")  # BRA *
    c.write_mem(MEM_MAIN, BANK + 0x3000, b"\0")
    c.write_mem(MEM_MAIN, BANK + 0x2000, program)
    c.set_regs(REG_PC | REG_PB | REG_DB | REG_E | REG_P,
               pc=0x2000, pb=0xe0, db=0xe0, e=1, p=0x34)
    c.continue_()
    wait_for(lambda: c.read_mem(MEM_MAIN, BANK + 0x3000, 1) == b"\1", "guest setup")


def check_pixels(path, rom, display, plain, shifted):
    with Image.open(path) as image:
        # Native NTSC IIgs capture, 40-column text, 7x8 dots per cell.
        if image.size != (644, 480):
            raise ValueError(f"expected 644x480 IIgs capture, got {image.size}")
        x0, y0 = 42, 38
        for col, expected in [(PLAIN, plain), (SHIFT, shifted)]:
            for pos, ch in enumerate(expected):
                offset = display * 2048 + (ord(ch) | 128) * 8
                for y in range(8):
                    for x in range(7):
                        ink = (~rom[offset + y] >> x) & 1
                        px = x0 + 14 * col + 2 * x
                        py = y0 + 16 * (FIRST_ROW + pos) + 2 * y
                        if any((image.getpixel((px + dx, py + dy))[0] > 127) != ink
                               for dx in (0, 1) for dy in (0, 1)):
                            raise ValueError(f"{path}: glyph mismatch at {px},{py} for byte {ord(ch):02x}")


def run(c, lang, output, desktop, rom):
    name, display, keys, plain, shifted = CASES[lang]
    assert len(keys) == len(plain) == len(shifted)
    setup(c, lang, display, name, keys)
    for col, expected in [(PLAIN, plain), (SHIFT, shifted)]:
        mod = KMOD_LSHIFT if col == SHIFT else 0
        if mod:
            c.key_down(SCANCODE_LSHIFT, mod)
        for pos, ch in enumerate(keys):
            c.tap_key(ascii_to_key(ch)[0], mod, hold_s=.01)
            addr = BANK + row(FIRST_ROW + pos) + col
            def read_echo():
                value = c.read_mem(MEM_MAIN, addr, 1)[0]
                return value if value != 0xa0 else None

            got = wait_for(read_echo, f"{name} key {ch}")
            if got != ord(expected[pos]) | 128:
                raise ValueError(f"{name} {ch} mod {mod}: got {got:02x}, expected {ord(expected[pos]) | 128:02x}")
        if mod:
            c.key_up(SCANCODE_LSHIFT)
    print(name, "latch OK", flush=True)
    time.sleep(.1)
    before = set(desktop.glob("GS2 Screenshot *.png"))
    c.tap_key(70, KMOD_LSHIFT)  # SDL_SCANCODE_PRINTSCREEN
    new = wait_for(lambda: set(desktop.glob("GS2 Screenshot *.png")) - before, "screenshot")
    path, = new
    wait_for(lambda: path.read_bytes().endswith(b"IEND\xaeB`\x82"), "PNG completion")
    dest = output / (name.lower().replace(" ", "-") + ".png")
    check_pixels(path, rom, display, plain, shifted)
    path.replace(dest)
    print(dest, "pixels OK", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("socket")
    parser.add_argument("output", type=Path)
    parser.add_argument("char_rom", type=Path)
    parser.add_argument("--desktop", type=Path, default=Path.home() / "Desktop")
    parser.add_argument("--layout", type=int, choices=range(10))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with Client() as c:
        c.connect(args.socket)
        c.hello()
        if c.get_status().platform_id not in (5, 6):
            raise ValueError("expected a disposable IIgs session")
        try:
            rom = args.char_rom.read_bytes()
            for lang in range(10) if args.layout is None else [args.layout]:
                run(c, lang, args.output, args.desktop, rom)
        finally:
            c.quit()


if __name__ == "__main__":
    main()
