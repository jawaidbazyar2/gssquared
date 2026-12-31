# Arekkusu VidModes 260421

The runner boots a private read-only copy of the [original 140 KiB ProDOS
disk](disks/VidModes_260421.po) in slot 6 drive 1. Arekkusu permits
redistribution with the original image intact. Its SHA-256 is
`c71c5e0cff2708c804580404ab6b1b981b90f91c4b0d107f54544a138a844bba`.
The [author's notes](Read_me.txt) describe hardware configurations and
the interactive controls.

Run from the checkout root with a desktop build. The disk has several
programs that switch graphics modes rapidly. SWITCHES and VPR use the default display.

```sh
python3 tests/run.py --tag vidmodes
python3 tests/run.py --tag vidmodes --tag accuracy
python3 tests/run.py --tag beampos
python3 tests/run.py irqtest --platform 5
python3 tests/run.py --tag vidmodes --tag informational
```

The `vidmodes` test ID selects menu item 2 alone. The tag selects all eight
automated programs. The runner checks the machine ID, startup menu and
program entry bytes. Each program starts in a fresh emulator process.

## Scored programs

| Menu | Test ID | Machines | Guest checks |
| --- | --- | --- | --- |
| 6 | `beampos-iie` | IIe Enhanced | C019 alignment only |
| 6 | `beampos` | IIgs ROM 01 and 03 | Six NTSC/PAL vertical counter checks, horizontal sequencing and C019 alignment |
| A | `irqtest` | IIgs ROM 01 and 03 | Softswitches, counters, interaction, scan line, vertical blank, quarter-second and one-second interrupts |

The [collector](collector.py) records verdicts as the guest prints them
so later scrolling cannot erase earlier results. A guest FAIL remains a
failure. It saves the diagnostic code printed by [IRQTEST](src/IRQTEST.txt)
and the final text page, including the diagnostic lines from
[BEAMPOS](src/BEAMPOS.txt). Each program must return to BASIC with every
required verdict. A missing verdict or timeout makes the run incomplete.
The IIe driver skips the counter tests, so it has its own one-check manifest.

## Informational captures

| Menu | Test ID | Capture |
| --- | --- | --- |
| 1 | `video-switches` | Completed softswitch table from this disk, separate from MemState's `switches` |
| 2 | `vidmodes` | Video mode switching display at frame entries 1, 9 and 18 |
| 3 | `vidsync` | Mode and sync sweep with nine timing samples per capture |
| 4 | `flashhz` | Warning, timing pattern and one-frame delay at each available rate |
| 5 | `langsel` | IIe character display or all 32 IIgs language, primary and refresh combinations |

The five main-menu programs run on IIe Enhanced and both IIgs ROMs.
The II Plus runs SWITCHES, VIDMODES, VIDSYNC and CALIBRATE VPR. The [visual collector](visual.py) defaults to offscreen software
rendering. It records nine successive visits
to the assembly `frame` label per measured pattern, including raster
positions and 14 MHz timing. All screenshots are static and unscored.

- VIDMODES changes softswitches within each frame. Its arrow controls
  require a debug flag disabled on the original disk. The first two
  captures show startup. The II Plus and Enhanced IIe also save a live frame after sampling.
- FLASHHZ records the warning before continuing. At 60 Hz and also at
  50 Hz on IIgs, the collector sends D, detects the patched delay
  instruction in FLASHHZ.S and saves the 35 column counters before
  and after the delayed frame. This does not score visible blink rates.
- LANGSEL on IIgs reads the starting settings from the guest and uses
  L, P and H to visit every available combination. The last capture
  returns to the starting settings. IIe lacks these controls.

The intentional hang demonstrations, other CALIBRATE entries and EXAMPLES remain manual.
Their Applesoft listings are available in [src](src/).

## CALIBRATE VPR on the II Plus

Run `python3 tests/run.py calibrate-vpr --platform 1 --repeat 2` for two
independent visible boots. The [collector](calibrate-vpr/run.py) selects
`!` then `1` on the original disk. [VPR](src/CALIBRATE/VPR.txt) locks
to the UNUSED8 pattern via $C052 and switches between the two HGR pages
without compensating for display latency.

Each run records nine consecutive frames after lock. The three `vpr`
events contain raster coordinates and 14 MHz timestamps at $6010 (frame),
$6012 (STA $C055, PAGE2) and $601E (STA $C054, PAGE1). These are instruction
entry positions. The bus writes occur on the fourth cycle of each STA.
The collector clears the breakpoints and waits at least three NTSC frames
before capturing the running display. A screenshot taken while stopped at
the PAGE1 instruction can show the entire display on PAGE2 and hide the
calibration ruler. Frame stability and marker alignment are unscored.

### II Plus baseline before cycle reordering

| Instruction entry | H | V |
| --- | ---: | ---: |
| $6010 frame | 40 | 158 |
| $6012 PAGE2 | 43 | 158 |
| $601E PAGE1 | 43 | 159 |

Two visible boots on 2026-12-24 produced identical live PNGs. All three
instruction entries repeated every 238,944 ticks. The PAGE1 entry followed
PAGE2 by 912 ticks in every pair. In the 644-pixel-wide capture, the
bright segment on line 158 starts near x=337 and the segment on line 159
ends near x=335, using a luminance threshold of 128 on a 0–255 scale.

## SWITCHES on the II Plus

Run `python3 tests/run.py video-switches --platform 1 --repeat 2` for two
visible boots of menu item 1. The [guest](src/SWITCHES.txt) reads $C000–$C08F
with HGR memory filled first with $00 and then with $FF. Each X row covers
offsets 0–7 and each Y row covers offsets 8–F.

The first byte is the initial read. A blank second byte means the value
stayed constant. An inverse FF marks a full floating-bus read. A single
inverse digit marks a read whose low seven bits followed the bus. A
flashing first byte marks other changes. Use the raw character bytes in
the `text-screen` event to compare attributes across runs.

### II Plus baseline before cycle reordering

Both visible boots on 2026-12-24 returned identical 40 × 24 text pages,
including character attributes. Only the cursor cell next to the BASIC
prompt differed in the screenshots. These observations remain unscored.

| Addresses | Count | HGR $00 → $FF | Guest classification |
| --- | ---: | --- | --- |
| $C000–$C00F | 16 | $31 → $31 | Constant (menu key 1) |
| $C010–$C05F, $C070–$C08F | 112 | $00 → $FF | All bits follow the bus |
| $C060, $C063, $C068, $C06B | 4 | $80 → $FF | Bit 7 stays high |
| Remaining $C06x | 12 | $00 → $7F | Bit 7 stays low |

## VIDMODES timing

Run menu item 2 twice in a visible window on the II Plus with

```sh
GS2_VIDMODES_VISIBLE=1 python3 tests/run.py vidmodes --platform 1 --repeat 2
```

Use `--platform 3` for the Enhanced IIe. On both 8-bit profiles the
collector saves paused screenshots at entries 1, 9 and
18 of the frame loop at $6014. The timing event covers entries 10 through
18. It then clears the breakpoint and resumes for at least three NTSC
frames (51,090 CPU cycles). Use the live `result.png` to compare the TXT,
PAGE2, HIRES and MIX rows. In older runs `result.png` was the paused
frame 18, now archived as `frame18.png`.

### II Plus baseline before cycle reordering

On 2026-12-24, two independent visible runs returned H=60, V=192 at all
18 measured stops. All 16 intervals were 238,944 ticks of the 14 MHz clock.
The paused captures at entries 9 and 18 showed only the C052 MIX label.
The live capture also shows C050 TXT, C055 PAGE2 and C057 HIRES. The missing
labels were a capture artifact. Hardware alignment remains unscored.

## VIDSYNC timing

Run `python3 tests/run.py vidsync` for all four machines. Select one with
`--platform 1`, `--platform 3`, `--platform 5` or `--platform 6`. Each attempt
uses a fresh session with a ten-minute limit. To watch two independent
II Plus sweeps in a window, use

```sh
GS2_VIDSYNC_VISIBLE=1 python3 tests/run.py vidsync --platform 1 --repeat 2
```

The default is offscreen software rendering.

| Profile | Display modes | Sync methods | Refresh | Captures |
| --- | ---: | --- | --- | ---: |
| II Plus | 5 | VAPOR | 60 Hz | 8 |
| IIe Enhanced | 11 | VAPOR, VBL | 60 Hz | 27 |
| IIgs ROM 01 or ROM 03 | 17 | POS, VBL, VBLIRQ, SCBIRQ | 60 and 50 Hz | 153 each |

The [collector](vidsync/run.py) follows the [Applesoft controls](src/VIDSYNC.txt)
using M, V, H and the left and right arrows. It confirms the selected mode
and method in $0300–$0301 and the guest's text labels, phase and frequency.
AN2 is specific to the J-Plus and unavailable on these profiles.
Every available combination runs at phase zero. HGR also runs one cycle
early and one cycle late for each method and refresh rate. The final
`result` screenshot repeats the starting configuration.

Each `vidsync` event records nine consecutive visits to the assembly
`frame` label ($6022), the horizontal and vertical raster coordinates,
absolute 14 MHz clock readings and eight differences between readings.
Spread is the longest interval minus the shortest. On the II Plus and Enhanced IIe each
setting has a `paused-` PNG at the ninth stop and a live PNG after at least
three uninterrupted frames. The next key is sent after reacquiring the
frame breakpoint. IIgs profiles capture at the ninth stop. This measures emulated timing within the running loop.
It does not measure host latency or how consistently the guest acquires
sync across independent starts. Hardware alignment remains unscored.

### II Plus baseline before cycle reordering

Across two visible runs on 2026-12-24, all 128 measured intervals were
238,944 ticks.
The debugger reported these positions at $6022 on every sample.

| Setting | H | V |
| --- | ---: | ---: |
| HGR phase −1 | 64 | 5 |
| HGR phase 0, GR, MIX, final HGR | 0 | 6 |
| HGR phase +1, RES, PAG | 1 | 6 |

The phase-zero HGR box contains text in the paused screenshot and the
expected slanted stripes in the live screenshot. Use live screenshots for
visual comparisons of beam-racing programs. The earlier paused captures
remain useful for diagnosing how the debugger affects the display.

### Comparing captures

With [Scanner](../../../../Docs/UsingTheDebugger.md) off, a paused display
uses the soft switches at the stop to reconstruct the entire screen from
memory. Enable Scanner in the debugger to inspect the partial raster.
The II Plus and Enhanced IIe VIDMODES and VIDSYNC collectors use
`GET_SCANNER` and `SET_SCANNER` to save a
`scanner-` PNG at the same stop with dimming off, then restore the previous
settings. Compare that partial raster with the running frame. VPR stops
just before PAGE1, so the current scan has yet to show that transition.
For both 8-bit profiles, sweep 2 uses the running display for
`result.png` and preserves the paused images for comparison.

Across the two live sweeps, VIDMODES matched byte for byte. Five of eight
VIDSYNC live PNGs differed inside the flashing box region. The phase-zero
HGR stripe pixels inside the box matched. Compare the border and interior
separately when the blink phase differs.

Compare timing and pixels separately. In the first sweep both IIgs ROMs
returned to H=0, V=6 on the initial HGR setting, yet the return PNGs
differed from the starting PNGs in a 98 × 96 pixel rectangle. The same
region changed in one IIe repeat. The runner preserves the entire image.

Regenerate the local dashboard and open **Evidence**. Expand a VIDSYNC
run and select a raster position to inspect the timing table and PNG.
Use **Compare this screenshot** to inspect the matching prior capture
or select a reference PNG. Older default-only runs remain in history.

## Optional source verification

Running the tests requires no assembler. To compare the supplied sources
and listings with the disk in a temporary directory, run the following
with CiderPress II and DASM available on PATH or pass their executable
paths with `--cp2` and `--dasm`.

```sh
python3 tests/accuracy/arekkusu/vidmodes/verify.py
```

Six of the seven main programs assemble directly to their original binaries.
The supplied [IRQTEST.S](src/IRQTEST.S) assembles to 1,828 bytes. The
1,830-byte disk version has SHA-256
`e9cd590053806e50f1f09f521397492dbcc104a14592368d8cfc452c7addc396`.
[Verification](verify.py) reconstructs that exact binary in a temporary
copy by changing the branch at line 587 to `BMI fail2` and inserting
`LDA #$01` before the `JSR waitMG2` at line 662. The runner always uses
the original disk binary. The supplied assembly remains intact.
