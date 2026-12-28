# Using a Keyboard

GS2 maps your modern computer keyboard, as best it can, to Apple II Keyboard functions.

The below tables explain how this is done, where it isn't obvious.

NOTE: Some platforms "eat" keystrokes intended for the Apple II window. E.g. Control-ALT(OA)-ESC on Windows minimizes the window (it's control-ESC). On Windows, doing a mouse capture (F1) can also help capture these keystrokes and let them do the Apple II thing instead of the Windows thing.

On the Mac, disable “Pressing Option 5 Times enables Mouse Keys” and Dictation. Otherwise pressing Control or Option repeatedly can interfere with the emulator.

| Key | Platform | Action |
| --- | --- | --- |
| F1 | All | Release (or capture) the mouse cursor |
| F2 | All | Cycle Composite, RGB, Monochrome, and (IIgs) GS Composite display engines |
| F3 | All | Toggle fullscreen and windowed mode |
| F4 | All | Open/Close Control Panel |
| F5 | All | Toggle Smooth and Sharp scaling |
| F6 | All | Cycle Joystick, Joyport, and mouse-emulated joystick modes |
| F7 | All | Toggle Shadow Mask (when the GPU shader is available) |
| F9 | All | Increase speed — 1 MHz, 2.8 MHz, 7.1 MHz, 14.3 MHz, and Ludicrous Speed |
| Shift - F9 | All | Decrease speed |
| F10 | All | Open/close the debugger window |
| F11 | All | Cycle **Display → Card Monitor** (with a card that has a video output). macOS uses F11 to show the desktop, unless you change that in System Settings |
| PrintScreen | All | Copy Screen to the host clipboard |
| Shift + PrintScreen | All | Save Screenshot to a PNG on the Desktop |
| Shift + Insert | All | Paste Text from the host clipboard into the emulated keyboard |
| Ctrl + F12 | MacOS,Windows | Reset |
| Ctrl + BREAK | Linux | Reset (sometimes this key is labelled Pause) |

F5 is a **scaling** preference (Smooth vs Sharp), not a switch between “accurate NTSC” and a legacy renderer. Composite / RGB / GS Composite / mono is **F2**. See [Displays](Displays.md).

# Apple Keys - Modifier Keys

**Settings → Keyboard** chooses which host keys are Open Apple and Closed Apple. The choice is stored in `system_settings.toml` as `keyboard.apple_keys` and is remembered across sessions. The default depends on the platform: Command = Open Apple on macOS, Alt = Open Apple on Windows and Linux, and Left Option = Open Apple in the browser.

| Menu | Settings file | Open Apple | Closed Apple |
| --- | --- | --- | --- |
| Command = Open Apple | `command_open_apple` | Command / Windows (both) | Option / Alt (both) |
| Alt = Open Apple | `alt_open_apple` | Alt / Option (both) | Command / Windows (both) |
| Left Option = Open Apple | `left_option_open_apple` | Left Option | Right Option |

On a Mac keyboard, Command is the GUI key and Option is Alt. On a PC keyboard, the Windows key is the GUI key. Left Option uses only the left Alt key for Open Apple and the right Alt key for Closed Apple, so browser Command shortcuts stay with the browser.

Shift and Caps Lock are unchanged on every layout.

# Platform keyboards

## Apple II+

Control, Shift, Escape, Reset, Backspace, and left/right arrows work. A real II+ has no up/down arrows, so those keys do nothing in II+ mode. There is no **REPT** key — use your host keyboard’s autorepeat.

**Ctrl-OpenApple-Reset** (Machine → Restart) force-reboots a II+ even though Open-Apple and Closed-Apple are not mapped to the game-port buttons on a real II+. That is a GSSquared convenience.

On a real II+ keyboard, **@** is printed on the **P** key and **^** is printed on the **N** key. Holding Control with those keys produces the control code for the shifted glyph, the same way Control-A produces `$01`. A modern keyboard puts those glyphs on the number row instead, so GSSquared accepts both the II+ key positions and the modern ones:

| Host keys | Apple II character | Code |
| --- | --- | --- |
| Control-Shift-P, or Control-Shift-2 | Control-@ | `$00` (NUL) |
| Control-Shift-N, or Control-Shift-6 | Control-^ | `$1E` |

`$00` is the only way to type a null on the II+. Software that asks for Control-@ (for example some game cheats and monitor tricks) will take either chord.

## Apple IIe

Control, Shift, Escape, Reset, all four arrows, Open-Apple, and Closed-Apple work. The host keyboard handles autorepeat.

Backspace sends Delete (`0x7F`) by default. Enable **Settings → Keyboard → Delete as Backspace** to send `0x08`, the same code as Left Arrow. GSSquared saves this choice in `system_settings.toml` as `keyboard.delete_as_backspace`.

## Apple IIgs (ADB)

Choose **Machine → Control Panel** to send **Control–Open Apple–Escape** if your computer intercepts the shortcut. In the IIgs Control Panel, select the keyboard layout. GSSquared assumes a modern keyboard in the selected language, even if the host input source is US. It checks SDL for variants within that language. French retains its existing AZERTY mapping on every host. Choose the corresponding display character set separately to see national characters in text mode. For example, German Shift+3 produces byte `$40`, which appears as § with the German display and @ with the US display.

| IIgs keyboard | Display | Try these physical positions on a US keyboard |
| --- | --- | --- |
| US | US | Shift+3 gives # |
| UK | UK | Shift+3 gives £ |
| French | French | Q gives A, 2 gives é |
| Danish | Danish | Semicolon gives æ |
| Spanish | Spanish | Semicolon gives ñ, Shift+Equals gives ¿ |
| Italian | Italian | W gives W, semicolon gives ò |
| German | German | Y gives Z, left bracket gives ü |
| Swedish | Swedish | Left bracket gives å |
| Dvorak | US | S gives O |
| French Canadian | French | Slash gives é |

Letter examples identify the key. Shift or Caps Lock selects uppercase. Some modern characters have no IIgs glyph. The emulator does not compose host dead keys. GS/OS handles its own Option sequences. The [interactive comparison](InternationalKeyboards.html) highlights substitutions. The emulator uses plain and Shift positions. AltGr and Option still participate in Apple key handling.

Host typing uses the modern mapping when the keyboard microcontroller delivers a byte to `$C000`. Software reading ADB transitions directly still receives physical key positions. Guest SendInfo `$11` uses the [original IIgs layouts](https://gsosconsortium.org/reader/IIgs_HW_Ref_2nd/chapter/B#international-keyboards).

### Accented characters in GS/OS

If a character works in the shell but appears as punctuation in Teach or AppleWorks GS, open **Apple menu → Control Panels → General** on the System 6 desktop. Set **Translation** to **Standard**. Choosing **None** disables Option-key translation. The Monitor setting selects the character set for text mode. Desktop applications use their own fonts.

Hold **Option** (Closed Apple) while pressing the accent key, release both keys, then type the letter. The first combination may display nothing until you type the letter. On the on-screen keyboard, click **Option → N → N** to type **ñ**. Option releases automatically after the first N.

| Accent | Press together | Then type | Result |
| --- | --- | --- | --- |
| Acute | Option+E | e or a | é or á |
| Tilde | Option+N | n | ñ |
| Umlaut | Option+U | u or o | ü or ö |
| Circumflex | Option+I | e | ê |
| Grave | Option+grave (\`) | a | à |

If the on-screen sequence works but the physical keyboard does not, check which host key sends **Closed Apple** under **Settings → Keyboard**.

### On-screen keyboard

Choose **Settings → Keyboard → Show IIgs Keyboard** to open the original keyboard for the language selected in the IIgs. Click a key to type it. Hold the mouse button to repeat at the guest’s configured rate. Releasing the button anywhere releases the original key.

Click Shift, Control, Command (Open Apple) or Option (Closed Apple) to latch it. Click it again to cancel, or click a character to use the modifier once. Multiple modifiers can be combined. For example, click Control, Command and Escape in sequence to request the IIgs Control Panel. Caps Lock stays on until toggled again.

For a warm reset, click **Control → Power** (the triangle key). To reboot, click **Control → Command (Open Apple) → Power**. Release Power normally. The keyboard holds the modifiers for another half second of emulated time so the ROM can detect the chord.

When you type on your physical keyboard, the corresponding original IIgs keys light up blue. A teal outline suggests Shift without pressing it. If the typed character differs from the current key legend, the smaller upper legend shows what clicking would type. An amber key indicates a physical position with no matching original character.

In text mode with the IIgs keyboard and display set to Spanish, click Shift and then 2 to type **¿**. The [on-screen keyboard design and tests](OnScreenKeyboard.md) cover the other layouts.

### Modern host positions

Open the [interactive keyboard comparison](InternationalKeyboards.html) locally in a browser. Select the host input source and search for a character to find both its modern position and the SDL scancode that produces it on the IIgs. The comparison uses the corresponding display character set, including French for French Canadian.

Keep using `event.key.scancode` for ADB input. [USB HID Usage Tables, page 0x07](https://www.usb.org/sites/default/files/hut1_5.pdf) and [SDL3 scancodes](https://wiki.libsdl.org/SDL3/SDL_Scancode) identify positions using US names. The input source determines the host character. ADB software can read raw key transitions, so changing the scancode to match a printed character would also move keys in games and other software.

| Position | SDL scancode suffix and decimal value | Injection guidance |
| --- | --- | --- |
| Below Escape, left of 1 | `GRAVE` 53 | On ISO Macs, SDL already handles the Apple virtual key 10/50 swap. |
| Beside Return | `BACKSLASH` 49 | Use 49 for normal tests. GSSquared accepts `NONUSHASH` 50 as an alias outside French. |
| ISO key beside left Shift | `NONUSBACKSLASH` 100 | Test separately. Usually < and >. UK and Canadian layouts have their own mappings. |
| Right of L | `SEMICOLON` 51 | Spanish ñ, German ö, Danish æ and French M all use this position. |

**Spanish example.** These are the keys to inject for a specific character. Hold left Shift with a separate key-down event when indicated.

| Glyph | Spanish default (Spain ISO) | Detected Mac Spanish | Original IIgs hardware |
| --- | --- | --- | --- |
| ñ / Ñ | `SEMICOLON` / Shift+same | Same | Same |
| ¡ | `EQUALS` 46 | Shift+`1` 30 | Shift+`1` 30 |
| ¿ | Shift+`EQUALS` 46 | Shift+`COMMA` 54 | Shift+`2` 31 |
| ç | `BACKSLASH` 49 | `SLASH` 56 | `SLASH` 56 |
| - / _ | `SLASH` / Shift+same | `MINUS` / Shift+same | `MINUS` 45 / Shift+same |

The default works with Windows Spanish, Linux es and Mac Spanish-ISO. If SDL reports ¿ on unshifted Equals, GSSquared uses the Latin American positions (¿ plain and ¡ shifted). If SDL reports ¡ on Shift+1, it uses Mac Spanish.

**Other variants**

- Italian defaults to modern QWERTY. If SDL reports Q and Z at the first two letter positions, GSSquared uses the Mac Italian QZERTY layout.
- French keeps the previously tested number row and punctuation, including § on 6 and ! on 8. PC French legends can differ. The French display renders the extra host @/# bytes as à/£. French Canadian is a separate layout, with a CSA variant when SDL reports à beside Return.
- UK Shift+2 produces a double quote by default. A host with @ on Shift+2 and £ on Shift+3 selects Mac British.
- For Danish and Swedish, the grave position provides @ and ~. German uses this position for ^. Use the extra ISO key beside left Shift for < and >.

**How the comparison was made.** Each profile compares the plain and Shift glyphs for the same 47 positions, excluding the ISO extra key, keypad and modifiers. Each state counts separately. Dead keys use their accent legends. Matching a legend does not verify composition. The comparison excludes Option, AltGr and custom remaps.

- For macOS 15.7.7, the audit enumerated installed input sources and queried `UCKeyTranslate` with keyboard type 41 (ISO) or 40 (ANSI for US and Dvorak), applying the [SDL Cocoa ISO correction](../vendored/SDL/src/video/cocoa/SDL_cocoakeyboard.m) and [Darwin scancode table](../vendored/SDL/src/events/scancodes_darwin.h).
- For Windows, the audit joined the physical scan codes in [Keyboard Layout Info](https://kbdlayout.info/) XML exports to [SDL's Windows table](../vendored/SDL/src/events/scancodes_windows.h). The profile names identify the DLLs, e.g. [KBDSP](https://kbdlayout.info/KBDSP/) and [KBDIT](https://kbdlayout.info/KBDIT/).
- Linux samples use Microsoft's VS Code [US](https://github.com/microsoft/vscode/blob/main/src/vs/workbench/services/keybinding/browser/keyboardLayouts/en.linux.ts), [French](https://github.com/microsoft/vscode/blob/main/src/vs/workbench/services/keybinding/browser/keyboardLayouts/fr.linux.ts), [Spanish](https://github.com/microsoft/vscode/blob/main/src/vs/workbench/services/keybinding/browser/keyboardLayouts/es.linux.ts) and [German](https://github.com/microsoft/vscode/blob/main/src/vs/workbench/services/keybinding/browser/keyboardLayouts/de.linux.ts) layout data, mapped by [physical code](https://www.w3.org/TR/uievents-code/). Combining accents were normalized to spacing legends.
- Guest bytes come from [ADB_ASCII.hpp](../src/devices/adb/ADB_ASCII.hpp) interpreted with the corresponding character ROM glyphs. The report is a snapshot. Recheck it if the mapping changes.

### Checking layouts without international hardware

Run the synthetic SDL scancode and modifier tests from the repository root after configuring CMake.

```sh
cmake --build build --target adb_layouts
ctest --test-dir build -R adb_layouts --output-on-failure
```

If you have local IIgs KeyGLU ROMs, pass one or both files to compare the original SendInfo translations for all 47 typing positions and 16 printable keypad keys, plain and shifted, with their decoder tables.

```sh
build/adb_layouts build/resources/roms/cards/keyglu/rom01-adb-341s0345.bin build/resources/roms/cards/keyglu/rom03-adb-341s0632-2.bin
```

These checks start at SDL scancodes. For a host-specific discrepancy, record the OS, keyboard model, ANSI or ISO geometry, host input source, guest keyboard and display settings, scancode, modifiers, and expected and actual output. Pay particular attention to the keys beside left Shift and Return and the key above Tab.

### Live IIgs keyboard and glyph test

Use a fresh emulator session and a US host input source to exercise the default layouts. The C++ tests cover variant selection separately. **The test replaces guest RAM and CPU registers and quits the emulator.** It needs Python 3 with Pillow and the native 644×480 IIgs screenshot format. Launch the emulator, then run the Python command in a second terminal once the IIgs has started.

```sh
./build/GSSquared --debug /tmp/gs2-layouts.sock -p 5
```

```sh
python3 clients/python/examples/test_iigs_layouts.py /tmp/gs2-layouts.sock build/keyboard-check/rom01 build/resources/roms/apple2gs/char.rom
```

For ROM 03 use `-p 6`, `build/keyboard-check/rom03`, and `build/resources/roms/apple2gs_rom3/char.rom`. Add `--layout 4` to the Python command for Spanish alone. The script moves its verified PNGs from the Desktop into the output directory. Use `--desktop PATH` if SDL saves screenshots elsewhere.

A guest program selects the layout through KeyGLU command `$06` and the display through `$C02B`. It echoes each strobed `$C000` byte to text RAM and acknowledges `$C010`. The script sends SDL key events for 12 positions per layout, plain and shifted, checks the bytes, then triggers Shift+PrintScreen and compares the captured glyphs with the character ROM. This bypasses the Control Panel menus and the host keyboard driver.

### IIe Hebrew follow-up

The IIe has a separate keyboard and display path. Its current input handler accepts only 7-bit characters after SDL translation. A Hebrew layout needs a documented target IIe keyboard decoder and matching character ROM or a verified table from the intended Hebrew software.

1. Record each key position, modifier state, resulting low seven bits of `$C000`, and displayed glyph on the target system. Include final letter forms, punctuation, and any language switch.
2. Add an opt-in IIe profile that maps physical SDL positions to those bytes before the ASCII filter in `handle_keydown_iie`. Keep the current default and preserve reset, arrows, and Apple keys.
3. Select the matching character ROM and test both latch bytes and rendered glyphs. Check whether the target software handles right-to-left text before changing cursor behavior.
