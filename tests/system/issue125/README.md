# Issue 125 · Finder polling after ProDOS 8

The ADB SendInfo fix in `c5249da6` resolved the polling loop. Run
`python3 tests/compatibility/run.py issue125` for the regression check
and its ReadOnly-disabled control. Both must return to normal disk
activity after BYE. A quiet verdict requires a visible desktop icon and
seven consecutive sampling intervals with 1–999 additional accesses each
after collecting at least 14 samples. A frozen counter cannot pass.

## Original investigation

This harness exercises [the reported sequence](https://github.com/jawaidbazyar2/gssquared/issues/125) on the Bellina GSHD1 volume. It uses the local Release executable, the repo's Python debug client, and CiderPress II. Run from the repository root on macOS with the GUI available.

```sh
python3 tests/system/issue125/poll.py --list
python3 tests/system/issue125/poll.py baseline System:FinderExtras:ReadOnly baseline
python3 tests/system/issue125/poll.py --observe 50 System:FinderExtras:ReadOnly
```

Each argument names the files to disable for **one fresh boot**. No changes accumulate. Defaults are `~/src/IIgsDisks/iss125hd/GGSHD1.hdv`, `~/src/cp2_1.0.5_osx-x64_sc/cp2` and `build/GSSquared`. Override with `--disk`, `--cp2` and `--exe`. The Finder screen checks are specific to this image, with only GSHD1 mounted in slot 7 and the 5.25-inch drives empty.

Each run copies the image into a unique directory under `build/issue125/`. On the copy, CiderPress sets bit 15 of each selected auxiliary type and verifies it. The file stays in place and retains the other bits. The harness starts ROM 01, holds Insert for the 14.3 MHz setting, accepts the BRAM checker prompt if present, opens GSHD1, selects BASIC.System and launches it. It waits for Startup II, sends X and Y, checks for the Applesoft prompt and enters BYE. Leave the emulator window alone during the run. It quits over the debug protocol before the temporary image is removed.

## Narrowing a group

```sh
python3 tests/system/issue125/poll.py init finder
python3 tests/system/issue125/poll.py --bisect finder
python3 tests/system/issue125/poll.py finder:12:18
python3 tests/system/issue125/poll.py System:FinderExtras:ReadOnly+System:System.Setup:WakeUp
```

- `--list` shows candidates in catalog order. The groups are active optional System.Setup files, FinderExtras, control panels and desk accessories. Exclusions in `catalog()` are specific to this disk. Index ranges are zero-based with an exclusive end. Prefer full paths for repeatable comparisons across different images.
- `--bisect` checks baseline and whole group, then tests subsets against the full image. It stops if neither half alone quiets the drive. A single-file result gets a repeat and a restored baseline. This can find a workaround without proving that only one file is involved.
- `run.json` records source and emulator hashes, disabled paths and outcome. `samples.csv` records elapsed wall time from BYE, cumulative IWM data accesses, sampled PC and Finder icon detection. The emulator log is in `emu.log`. A screen timeout aborts the trial and saves the text and raw SHR pixels for diagnosis.
- The ignored I/O breakpoint counts accesses to $C0EC across IIgs I/O banks. After a Finder icon appears the harness allows four seconds to settle, then samples about once per second. Eight intervals above 10,000 accesses indicate sustained polling. Seven consecutive intervals with 1–999 accesses and a visible icon indicate normal activity. A stopped counter alone cannot pass. The default observation minimum is 14 samples. Use `--observe` to lengthen it.

## ROM 01 results, 2026-12-18

Both copies with only **System:FinderExtras:ReadOnly** disabled returned to normal Finder activity. This is Bryan Pietrzak's Read Only 1.0.1 from Softdisk G-S #58. The separate ReadOnly.data file stayed in place. QuietDisk.INIT already had aux $8000 on the source image.

| Trial | Change from source | Seconds after BYE | Cumulative $C0EC accesses |
|---|---|---:|---:|
| bpkpe36r | None | 38.69 | 1,271,491 |
| 59dydfv7 | ReadOnly disabled | 38.03 | 173 |
| fcm32nwx | ReadOnly disabled | 38.11 | 173 |
| 6rrb3lx3 | None | 38.12 | 1,211,728 |

The longer fcm32nwx run reached 437 accesses at 75.94 seconds. The prepared disk differed from the source in one byte at file offset $B0D872 ($00 to $80, changing the auxiliary type from $0000 to $8000). This offset is specific to this image. Use CiderPress for changes.

- Source SHA-256 `c175001e0588d01c878ea754d8af9d73171323e601e7414fb0e1adb8b4afbdd4`
- Local GSSquared SHA-256 `8f62642490b39da264fb26f76aa75ed3b6b32264c849c31abb1239ccb26f69e9`

The busy PC often lands at $02:C91B or $02:C91E. These match the indexed load and branch at data-fork offset $11F3 in System:Drivers:AppleDisk5.25. With X = $60 the driver repeatedly reads $C08C,X ($C0EC), waiting for bit 7, then compares against $D5, $AA and $96. This locates the sector address search. It does not establish who requested it.

Disabling the last seven startup candidates together (`init:23:30`) also quieted the drive while ReadOnly was active. Treat the single-file change as a workaround on this configuration. The real ROM 01 and Crossrunner comparisons are user reports.

## Second workaround and diagnostic controls

Disabling only **System:System.Setup:WakeUp** (aux $0100 to $8100) while keeping ReadOnly enabled also worked. Trial kx2b7r6q reached 203 accesses after 38.02 seconds. Trial 7dsii7h4 reached 395 after 65.37 seconds. Each workaround changes one byte in a fresh copy. There is no need to disable both.

The accompanying WakeUp.doc explains that WakeUp simulates Shift to wake older screen blankers. The handler at file offset $181 checks request $000D. The helper at $1A7 sends ADB command $11 with $38 and $B8, with a delay in between. To test the helper independently of extension loading, a disposable diagnostic copy replaced just its first opcode with RTS. Both extensions still loaded. Trial kf9rl3mb returned normally with 203 accesses after 37.98 seconds. The normal harness never patches guest code.

To log the running programs on this disk version, use the optional trace mode.

```sh
python3 tests/system/issue125/poll.py --trace baseline System:System.Setup:WakeUp
```

The harness searches ordinary RAM for the extension names, checks their callback entry points, and counts execution using ignored breakpoints. The extra scan affects sampling time. The first part of the Finder relaunch is outside this trace. In `trace.jsonl` missing fields mean the matching code was not found. The pathname comes from the most recent GetFileInfo parameter block and may be stale between calls.

### What triggers the reads

The Finder request handler in ReadOnly (file offset $107E) dispatches request $0101 to segment offset $0D92 (file offset $0E6A). That routine gets a list and loops over length-prefixed names. For each entry it sets the pathname pointer and calls GS/OS GetFileInfo ($2006) at file offset $0ED1. The live parameter block identifies the device.

| Trace | Last sample after BYE | $C0EC | ReadOnly callbacks | Calls at $0ED1 | Path in parameter block |
|---|---:|---:|---:|---:|---|
| ya_s4wuj, both active | 39.69 s | 1,369,130 | 9 | 3 | `.APPLEDISK5.25A` |
| h0xfbz9z, WakeUp disabled | 38.60 s | 209 | 1,129 | 0 | `:GSHD1` (unchanged) |

During the active polling trace the WakeUp callback ran six times and the key helper count stayed at zero. The repeated disk lookups happen in ReadOnly. WakeUp can affect the selection earlier, before the trace starts. The traces do not show a Shift event for every lookup.

Before the fix in [ADB_Micro.hpp](../../../src/devices/adb/ADB_Micro.hpp), SEND FDB KEYCODE ($11) called map_key and store_key_to_buffer with zero modifiers. The normal keyboard path separates modifier handling and decodes the release bit. In the US mapping the injected $38 and $B8 both map to zero. A plausible explanation is that a synthetic key reaches Finder as an input character and changes its selection. The trace does not identify the exact Finder selection mechanism. The physical probe below tests command $11 directly.

### Emulator-side control

Trial vokvxq_g used the original Bellina image with both programs active. A separate diagnostic executable logged command $11 and skipped only its call to store_key_to_buffer for codes $38 and $B8. It saw 36 of each and recorded 293 accesses to $C0EC after 50.58 seconds. This points to the handling of synthetic modifier keys as the first place to investigate. The diagnostic filter is only an isolation test. A fix should preserve the modifier behavior expected by other ADB clients. No production emulator changes were made for this investigation.

## Physical IIgs probe

Boot `tests/system/issue125/adbshift800.hdv` as an 800K SmartPort hard disk on the CFFA3000. Leave Caps Lock off, release all keys and photograph the single screen. Reset to finish. No floppy or Bellina disk is needed. To rebuild, run `python3 tests/system/issue125/build_shift.py` with Merlin32 and CiderPress II. Set `SYSTEM` to a disk containing PRODOS if the local adbtest.po is absent.

[shift.s](shift.s) runs under ProDOS 8 with normal keyboard autopoll. WAKE uses WakeUp's SendInfo $11 sequence, including the $1111 countdown, without intervening reads. The 50 code bytes and eight bytes of associated state matched the original after address relocation. This exercises the helper directly, outside its GS/OS request handler.

The remaining rows measure single sends. Plus means down and minus means up. Shift remains down through both A events in the shifted group. The final slash group controls for Caps Lock on a US layout.

- Each pair is $C000/$C025 in hex. Bit 7 of $C000 marks a fresh key. When clear, the remaining bits may be stale. Bit 0 of $C025 indicates Shift.
- NOW is the first sample after return. WAIT follows an $2000-iteration DEY/BNE loop. NEXT follows one $C010 acknowledgement if a key was pending and another delay. ERR gives the SendInfo error code. WAKE does not capture errors to preserve the original sequence.
- The 13 rows occupy $6000–$6067, eight bytes per row (three pairs followed by the error word high byte first, $FFFF for WAKE). $6068–$606A contain initial $C036/$C000/$C025.

### GSSquared baseline, 2026-12-18

Local ROM 01 and ROM 03 agreed on all 13 rows. All individual sends returned $0000. With Caps Lock off and US mapping, check lowercase A ($E1) versus uppercase A ($C1), plus slash ($AF) versus question mark ($BF). Check whether Shift itself or a release creates any strobe.

~~~text
ADB SENDINFO $11   KEY/MOD   HEX

TEST    CODE NOW    WAIT   NEXT   ERR
WAKE   38 B8 80/00  80/00  00/00  ----

SHIFT +   38 80/00  80/00  00/00  0000
SHIFT -   B8 80/00  80/00  00/00  0000

A     +   00 E1/00  E1/00  61/00  0000
A     -   80 80/00  80/00  00/00  0000

SHIFT +   38 80/00  80/00  00/00  0000
A     +   00 E1/00  E1/00  61/00  0000
A     -   80 80/00  80/00  00/00  0000
SHIFT -   B8 80/00  80/00  00/00  0000

SHIFT +   38 80/00  80/00  00/00  0000
/     +   2C AF/00  AF/00  2F/00  0000
/     -   AC 80/00  80/00  00/00  0000
SHIFT -   B8 80/00  80/00  00/00  0000

START 84/00/00  SPEED/KEY/MOD
PHOTO NOW. RESET TO FINISH.
~~~

### Physical IIgs results, 2026-12-18

Transcribed from the hardware photo. The screen reports speed $84 and does not identify the ROM revision.

~~~text
ADB SENDINFO $11   KEY/MOD   HEX

TEST    CODE NOW    WAIT   NEXT   ERR
WAKE   38 B8 0D/21  0D/20  0D/20  ----

SHIFT +   38 0D/20  0D/21  0D/21  0000
SHIFT -   B8 0D/21  0D/20  0D/20  0000

A     +   00 0D/20  E1/00  61/00  0000
A     -   80 61/00  61/00  61/20  0000

SHIFT +   38 61/20  61/21  61/21  0000
A     +   00 61/21  C1/01  41/01  0000
A     -   80 41/01  41/21  41/21  0000
SHIFT -   B8 41/21  41/20  41/20  0000

SHIFT +   38 41/20  41/20  41/21  0000
/     +   2C 41/21  BF/01  3F/01  0000
/     -   AC 3F/01  3F/21  3F/21  0000
SHIFT -   B8 3F/21  3F/20  3F/20  0000

START 84/0D/20  SPEED/KEY/MOD
PHOTO NOW. RESET TO FINISH.
~~~

The WAKE pair leaves the original $0D latch intact. The immediate read still shows Shift held ($21). It clears to $20 without a fresh character. The original GSSquared build reported $80/00, a strobed NUL. The initial low seven bits depend on prior input. Compare them against START rather than requiring $0D on every machine.

Only three of the 13 physical WAIT samples have a strobe, compared with all 13 on the original build. They are lowercase a ($E1/00), uppercase A ($C1/01) and question mark ($BF/01). Clearing the strobe leaves each translated character in the latch. The releases preserve those low seven bits. In this sequence $C025 bit 5 clears while a character key is down and returns on release, even with Shift held.

For command $11, track Shift across sends, translate character presses with the current modifiers, and preserve the character latch on modifier changes and releases. Treat completion as asynchronous. In particular, the last Shift press is visible only at NEXT, and there was no $C010 write on that row. The photo does not establish a fixed delay. These results explain why filtering Shift prevented issue 125 while also showing why dropping it entirely would break shifted characters.

### Fix and regression check, 2026-12-18

SendInfo $11 now queues raw ADB transitions in order. The keyboard autopoll and injection paths share modifier handling and character translation. Modifier changes and key releases preserve the latch. When the strobe is clear, $C025 reflects the live modifiers with bit 5 set if no character key is down.

After building GSSquared and the probe image, run these checks from the repository root.

```sh
python3 tests/system/issue125/check_shift.py
python3 tests/system/issue125/poll.py --trace baseline
```

[check_shift.py](check_shift.py) boots a private SmartPort copy on each ROM and checks the $6000 results against the photo. Both ROM 01 and ROM 03 passed all 13 rows. WAKE preserved the starting latch ($00 here). Only the three character presses strobed, with WAIT values $E1/00, $C1/01 and $BF/01.

Delivery uses an estimated 0.5 ms per transition on the peripheral clock. The unshifted A release and the final Shift press were visible at WAIT in GSSquared and only at NEXT in the photo. The check allows either timing for modifier changes and releases, requires the previous state at NOW and checks every settled NEXT value.

The Bellina trial `tkw3wyxk` returned to Finder and classified as **quiet** with WakeUp and ReadOnly both enabled. At 39.62 seconds after BYE it recorded 215 accesses to $C0EC, compared with 1,369,130 at 39.69 seconds before the fix. The trace counted 1,159 WakeUp callbacks and 1,137 ReadOnly callbacks, with zero GetFileInfo calls at $0ED1. The parameter block still named `:GSHD1`. No Finder, extension or IWM changes were needed.

### ADB microcontroller disassembly

The two firmware dumps under `assets/roms/cards/keyglu` give the same answer to the timing question. **Command $11 decodes the event as soon as it gets the payload. A periodic keyboard routine publishes the result to the host.** The 500 µs delay in the initial emulator fix is a placeholder. There is no corresponding per-event delay in either handler.

To reproduce with MAME's M740 disassembler on this Mac, run from the repository root. The reset vectors give the load addresses. The M740 special-page calls displayed as `jsr \$3a` target $FF3A, which maps to $1F3A on the smaller part. Follow branches across data tables because a linear disassembly also treats the tables as instructions.

```sh
export DYLD_FRAMEWORK_PATH="$HOME/src/MAME/Frameworks"
"$HOME/src/MAME/unidasm" assets/roms/cards/keyglu/rom01-adb-341s0345.bin -arch m740 -basepc 1400
"$HOME/src/MAME/unidasm" assets/roms/cards/keyglu/rom03-adb-341s0632-2.bin -arch m740 -basepc f000
```

| Operation | ROM 01 | ROM 03 |
|---|---|---|
| Compare command with $11, fetch payload, jump on success | $160C–1614 | $F2C8–F2D0 |
| Wait for command-full, read payload, return carry clear on timeout | $1F3A | $FF3A |
| Autopoll calls the same decoder for both bytes | $1542, $1547 | $F1B0, $F1B5 |
| Raw key decoder | $1AAA | $FA6F |
| Shift down / up handling | $1A7F / $1ADE | $FA30 / $FAC4 |
| Enqueue translated key and modifier pair | $1AFC | $FAEE |
| Timer test and reload | $148E–14A0 | $F0A3–F0B5 |
| Write queued modifiers then character to GLU registers 6 and 0 | $195F–1979 | $F649–F663 |
| Publish idle modifiers with bit 5 set to GLU register 6 | $1990–19A5 | $F715–F771 |

**Shift.** The decoder saves the raw byte, strips bit 7 for lookup, discards $7F/$FF and uses the original sign to distinguish press from release. For $38 and $B8, both tables return $C2 (index 2). ROM 01 adds or subtracts $04 in $0B, guarded by the $0C mask. The modifier builder at $1FC5 maps that field to Shift bit 0. ROM 03 sets or clears bit 0 of $0C directly. Neither path enqueues a character. An ordinary key release marks the repeat key up only if the code matches the saved key ($3B or $38). These details differ from a general key count.

**Timing.** Both ROMs initialize $F9 to $33 and $FA/$FB to $24. The main loop enters keyboard service if $FB is below $80, or if $FB is $80–89 and $FA is below $0C. It writes $A3 to $FB on entry. The counters run independently of SendInfo. The loop can be busy with other work when a threshold is crossed.

Using the [Mitsubishi timer description](https://bitsavers.trailing-edge.com/components/mitsubishi/_dataBooks/1984_Mitsubishi_Single_Chip_Microcontroller.pdf#page=46) and [MAME's IIgs clock and GLU mapping](https://github.com/mamedev/mame/blob/master/src/mame/apple/apple2gs.cpp), one timer count takes approximately 16 × (51 + 2) / (28.636363 MHz / 8) = 237 µs. With [MAME's timer reload model](https://github.com/mamedev/mame/blob/master/src/devices/cpu/m6502/m5074x.cpp), $FA repeats every 36 counts, about 8.53 ms. After 26 counts $FB first falls below $8A. After 36 it falls below $80. This suggests roughly 8 ms between service opportunities in steady operation. It does not establish a fixed command latency.

**What the host sees.** A queued character carries its modifier snapshot. The idle path can defer updates when a character has just been delivered, the queue is nonempty or the GLU still holds an unread key. The firmware explicitly sets bit 5 when publishing idle modifiers. A $C025 sample therefore need not reflect the current internal modifier byte. The photo alone cannot tell us why two changes missed WAIT, or prove a 60 Hz poll. A closer model would decode on command receipt, queue translated characters and publish from a free-running keyboard service with these gates. A useful hardware check would time the first $C025 change across many trials with varied start phase, including one series with an unread character.
