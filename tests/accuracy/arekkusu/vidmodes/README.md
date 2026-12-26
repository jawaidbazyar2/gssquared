# Arekkusu VidModes 260421

The runner boots a private read-only copy of the [original 140 KiB ProDOS
disk](disks/VidModes_260421.po) in slot 6 drive 1. Arekkusu permits
redistribution with the original image intact. Its SHA-256 is
`c71c5e0cff2708c804580404ab6b1b981b90f91c4b0d107f54544a138a844bba`.
The [author's notes](Read_me.txt) describe hardware configurations and
the interactive controls.

Run from the checkout root with a desktop build. The disk has several
programs that switch graphics modes rapidly. Visual sweeps run offscreen.

```sh
python3 tests/run.py --tag vidmodes
python3 tests/run.py --tag vidmodes --tag accuracy
python3 tests/run.py --tag beampos
python3 tests/run.py irqtest --platform 5
python3 tests/run.py --tag vidmodes --tag informational
```

The `vidmodes` test ID selects menu item 2 alone. The tag selects all seven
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

Each runs on all three machines. The [visual collector](visual.py) uses
SDL dummy video and software rendering. It records nine successive visits
to the assembly `frame` label per measured pattern, including raster
positions and 14 MHz timing. All screenshots are static and unscored.

- VIDMODES changes softswitches within each frame. Its arrow controls
  require a debug flag disabled on the original disk. The first two
  captures show startup and the last follows nine measured visits.
- FLASHHZ records the warning before continuing. At 60 Hz and also at
  50 Hz on IIgs, the collector sends D, detects the patched delay
  instruction in FLASHHZ.S and saves the 35 column counters before
  and after the delayed frame. This does not score visible blink rates.
- LANGSEL on IIgs reads the starting settings from the guest and uses
  L, P and H to visit every available combination. The last capture
  returns to the starting settings. IIe lacks these controls.

The intentional hang demonstrations, CALIBRATE and EXAMPLES remain manual.
Their Applesoft listings are available in [src](src/).

## VIDSYNC timing

Run `python3 tests/run.py vidsync` for all three machines or add
`--platform 3`, `--platform 5` or `--platform 6`. Each profile runs in a
fresh offscreen session with a ten-minute limit. Use `--repeat 2` for
independent attempts.

| Profile | Display modes | Sync methods | Refresh | Captures |
| --- | ---: | --- | --- | ---: |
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
Spread is the longest interval minus the shortest. Each PNG comes from
the ninth stop. This measures emulated timing within the running loop.
It does not measure host latency or how consistently the guest acquires
sync across independent starts. Hardware alignment remains unscored.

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
