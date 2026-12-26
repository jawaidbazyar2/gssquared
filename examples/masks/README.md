# MASKS.SYSTEM — CRT photography targets

Boot `masks.po` (800K, 3.5-inch/SmartPort) or `masks.do` (140K, 5.25-inch,
DOS sector order). Both are ProDOS 8 disks that launch the same program.
The IIgs offers A–R; a IIe with an 80-column card offers O–R.

Press **Space**, **Return** or **Right** to advance, **Left** to go back,
or a letter to jump directly to a target. The sequence wraps. **?** shows
the menu and last selection; type that letter to return to the same target.
**Esc** quits to ProDOS. Each target stays up without a cursor, labels or
timer until you change it.

## Shot list

For the AppleColor RGB and AppleColor Composite, use the same IIgs and
repeat the sequence for each monitor. On composite, enable color in the
IIgs control panel. Keep the camera position, focus, white balance and
exposure fixed across each set. Use the letter in the photo filename.

- **A–F** — SHR 320 solid white `$FFF`, red `$F00`, green `$0F0`,
  blue `$00F`, gray `$888`, dark gray `$444`, in that order.
- **G–K** — SHR 640 crosshairs in the same order as A–E, on black.
  One pixel at x=320 and one scanline at y=100 (zero-based). All four
  subpalettes match. Measure the arms away from the intersection.
- **L / M** — alternating single white and black pixel columns at SHR
  320 / 640. These test the whole signal path, including the composite
  encoder and decoder, not just the phosphor pattern.
- **N** — black reference.
- **O / P** — HGR white field / one-pixel crosshair at (140, 96).
  The vertical line can produce artifact color on a color display.
- **Q / R** — 40 / 80 columns of white text on black.

For the Monitor III, start at **O**. Record the illuminated picture width
and take a full-screen reference as well as close-ups. Switch away from
bright static patterns when you're done shooting.

## Build and run

From the repository root, with Merlin32, its macro library, CiderPress II
and a ProDOS 8 disk containing `PRODOS`:

```sh
make -C examples/masks
./build/GSSquared -p 5 -ds7d1=examples/masks/masks.po
./build/GSSquared -p 3 -ds6d1=examples/masks/masks.do
```

Override `MERLIN32`, `MACROS`, `CP2` and `SYSTEM` on the make command line
as needed. `SYSTEM` is the source disk image. To use an existing ProDOS 8
volume, copy `MASKS.SYSTEM` as type `SYS` (`$FF`), auxiliary type `$2000`.
