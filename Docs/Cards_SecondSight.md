# Second Sight

Second Sight is a video card for the Apple IIgs and IIe with its own monitor output. GSSquared offers two implementations:

* **Second Sight** is the simulated card. It provides a VGA output path and an optional text mode that uses the card's font.
* **Second Sight (with Z180)** runs the card's firmware on its Z180 processor, with the Oak video chip, Bt481 DAC and capture logic. Its firmware handles Apple II video modes and programs written for Second Sight.

Built-in IIgs machines use the simulated card. A shipped config, `IIgs_SecondSight.gs2` (**Apple IIgs / Second Sight**), has Second Sight (with Z180) in slot 3. Choose one version per machine.

## How to enable it

### In the config editor

1. Open **+ New** or **Edit…** from System Select.
2. Choose an **Apple IIgs** platform (ROM 01 or ROM 03). Second Sight (with Z180) also fits **Apple IIe Enhanced** and **Apple IIe Enh+65816**.
3. Click **slot 3** and pick **Second Sight (with Z180)**, or **Second Sight** for the simulated card.
4. Save and launch.

Second Sight (with Z180) goes in slots 1–6. On a ROM 03 IIgs and on a IIe the real card works in each of them. On a ROM 01 IIgs it works only in slot 3 (Second Sight manual, p. 30): in another slot the card does not show Super Hi-Res, the same as the real card. Slot 3 is the usual choice, also for the simulated card and the Video Overlay Card.

### In a `.gs2` file

```toml
[[cards]]
slot = 3
card = "second_sight_z180"
```

Use `card = "second_sight"` for the simulated card.

Second Sight (with Z180) keeps its options in this entry: `firmware`, `lattice_chip`, `int0_pullup` and `monitor`. They are set in the menus below, which show only when the machine has this card. Each machine has its own options. This entry also has the card's EEPROM, which the included firmware does not use, but programs for the card can. See [SystemConfigTOML.md](SystemConfigTOML.md#second_sight_z180) for the values.

## Display choices for Second Sight with Z180

**Display → Second Sight → Monitor → AppleColor RGB** is the default. **VGA CRT** selects a VGA monitor, and **VGA LCD** puts a current LCD monitor on the same VGA cable (see [Displays](Displays.md)). This choice tells the firmware which modes it can use; some VGA modes are unavailable on RGB. It takes effect at the next card mode change, when the ROM reads the monitor sense. **Machine → Restart** shows the change at once.

[**Display → Card Monitor**](Displays.md#two-monitors) selects where the card's picture shows, as for each other card with a video output: **Off**, **Primary** or **Separate**. **F11** goes to the next choice. **Separate** is the default for a machine with this card, so the firmware's startup does not hide the Apple's screen.

Both outputs are independent and keep running with each choice. On the Apple's output, its normal renderer and the **Display → Monitor** choice apply. Second Sight's monitor uses only the card's VRAM and DAC. When its firmware mirrors the Apple's screen, it renders the card's captured copy.

## Display → Second Sight Text

For the simulated card, **Display → Second Sight Text** renders fullscreen Apple II 40- or 80-column text through the card's VGA path (an Apple-ified font from the Second Sight ROM). Graphics modes and the card's own VGA modes are unchanged.

Without the simulated card, the menu item is grayed out: Second Sight (with Z180) renders text through its firmware. See [Displays](Displays.md).

## Firmware and Lattice chip options

Choose **Settings → Second Sight → Firmware** and **Settings → Second Sight → Lattice chip**.
Both choices take effect at the next power-on or **Machine → Restart**; Reset
leaves the running card unchanged.

| Firmware option | Included ROM |
|---|---|
| 1.4-BEEF (original), the default | `ROM_BEEF.bin` |
| 1.5-CBFC | `ROM_CBFC.bin` |
| 2.0-3277 | `ROM_3277.bin` |

Lattice chip options are **Original (BE8C)**, the default, and **v2.0 (BBB1)**.
Every firmware/chip pairing can run. Firmware 1.5 is intended for the original
Lattice chip; firmware 2.0 is intended for Lattice v2.0. Changing one option
leaves the other choice intact.

On the card, the Lattice chip is the square 44-pin socketed chip at the right
end, above the slot connector. An original one has a white BE8C sticker.

Firmware 1.5-CBFC and 2.0-3277 split uploads at the 512 KB video-memory
boundary and use level-sensed DMA for the second piece. They also keep Apple
display switches from resetting a native video mode. SetPalette preserves the
user font when font 3 is selected by using the command buffer at SRAM `$0A600`.
With fonts 0, 1 or 2, it uses `$0F000–$0F2FF`, as firmware 1.4 does. These
builds acknowledge a mode-change command after its pending mode change is
applied, so an interrupt during the main loop cannot leave the previous mode
active.
AppleColor RGB double hires (mode `$FA`) uses 260 lines at 59.9 Hz in these
builds, correcting the original 222-line, 70.2 Hz timing
([firmware fault E30](https://github.com/Webifi/second-sight-reference/blob/master/docs/reference/errata.md#e30-double-hires-on-the-applecolor-rgb-monitor-runs-at-70-hz)).

**Settings → Second Sight → INT0 pull-up** selects **None (stock card)**, the
default, or **Added (card modification)**. The card wires the VGA chip's
vertical retrace interrupt to the Z180 INT0 input with no pull-up resistor, so
on a stock card that interrupt never reaches the Z180. A pull-up resistor from
Z180 pin 10 to +5 V makes it work. No Second Sight firmware uses it; software
that waits for the vertical retrace must read port `$3DA` bit 3 on a stock card.
Like the other hardware options, it takes effect at the next power-on or
**Machine → Restart**.

**Original (BE8C)** reproduces the factory BE8C map, including its
hardware faults. Lattice v2.0 corrects direct bank-1 capture with RAMWRT on,
supplies the border-write event, and selects the right capture bank with
80STORE on. Both maps flag every copied write in `$9000–$9FFF`, including
palette and scan-line control bytes.

Firmware images are in `assets/roms/cards/secondsight/`.

## Apple IIe

There is no separate IIe mode: the same firmware copies the IIe's text and graphics screens, and programs reach the card at `$C0B0`–`$C0BF` in each slot.

GSSquared offers the card on the **Apple IIe Enhanced** and **Apple IIe Enh+65816** platforms. It does not offer it on the unenhanced **Apple IIe**: the 6502 of that machine does not stop a write when a card holds RDY, and GSSquared does not model that.

## Debugging

Both the debugger and the [debug protocol](DebugProtocol.md) read and write memory without Apple bus cycles, so the card does not see those accesses and a paused machine stays paused. A debugger read of `$C0B0`–`$C0BF` returns the card's output latch. Debugger panels `ss-z180`, `z180`, `oti087` and `bt481` show the board and its chips without changing them.

`dump` and `watch` show the card's memory: `"ssram"` is its 128 KB of RAM, `"ssvram"` its 1 MB of video RAM, and `"z180"` the 64 KB that the Z180 sees now. `list "z180" 0100` shows the Z180's instructions. If the machine stops while the Z180 is inside an instruction, the list starts at its PC. See [Using the Debugger](UsingTheDebugger.md#card-memory).

If a card timing check fails, the card stops and its monitor goes black. A message names the failed check, and the machine keeps running. To run the card again, start the machine again.

## Related

- [Displays](Displays.md)
- [Video Overlay Card](Cards_VOC.md)
- [Writing Config Files Manually](ConfigFiles.md)
