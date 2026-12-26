# GSSquared Test Suites Status

<!-- gs2-scoreboard:start -->
## Automated test results

Development build · 2026-12-21 UTC · revision `8992366a687c` · working tree modified

**99.3% test success rate** · 820 of 826 evaluated checks passed · 6 failed · 0 unresolved · 100.0% execution coverage

These results describe the tests we have. They do not measure overall Apple II hardware accuracy.

Compared 24 of 24 test profiles with previous equivalent attempts in the published history. Found 0 regressions, 0 improvements and 0 lost observations.

| Test | Profile | Version | Passed / planned | Failed | Unresolved |
| --- | --- | --- | ---: | ---: | ---: |
| MemState | IIe Enhanced | 260731 | 3 / 3 | 0 | 0 |
| MemState | IIgs ROM 01 | 260731 | 3 / 3 | 0 | 0 |
| MemState | IIgs ROM 03 | 260731 | 3 / 3 | 0 | 0 |
| IWMTest | IIgs ROM 01 | 1.0 | 61 / 67 | 6 | 0 |
| ADB keyboard | Native | 1 | 1 / 1 | 0 | 0 |
| 65816 instructions | Native | 1 | 1 / 1 | 0 | 0 |
| 6502 and 65C02 | Native | 1 | 3 / 3 | 0 | 0 |
| Instruction cycles | Native | 1 | 602 / 602 | 0 | 0 |
| Partition maps | Native | 1 | 1 / 1 | 0 | 0 |
| Package handling | Native | 1 | 1 / 1 | 0 | 0 |
| IIe memory map | Native | 1 | 1 / 1 | 0 | 0 |
| IIgs memory map | Native | 1 | 113 / 113 | 0 | 0 |
| Mockingboard VIA | Native | 1 | 10 / 10 | 0 | 0 |
| Apple II RAM | Native | 1 | 1 / 1 | 0 | 0 |
| On-screen keyboard | Native | 1 | 2 / 2 | 0 | 0 |
| Real-time clock | Native | 1 | 1 / 1 | 0 | 0 |
| Second Sight text | Native | 1 | 1 / 1 | 0 | 0 |
| System configuration | Native | 1 | 3 / 3 | 0 | 0 |
| Serial timing | Native | 1 | 1 / 1 | 0 | 0 |
| Video signal generator | Native | 1 | 1 / 1 | 0 | 0 |
| WOZ conversion | Native | 1 | 2 / 2 | 0 | 0 |
| Trace parity | Native | 1 | 1 / 1 | 0 | 0 |
| Debug smoke | IIe Enhanced | 1 | 2 / 2 | 0 | 0 |
| Debug smoke | IIgs ROM 01 | 1 | 2 / 2 | 0 | 0 |

### Outstanding failures

| Profile | Check | Description | Expected | Observed |
| --- | --- | --- | ---: | ---: |
| IIgs ROM 01 | `iwmtest.status-08.3` | One second motor off timer measurement | 102 | 255 |
| IIgs ROM 01 | `iwmtest.status-08.4` | One second timer + latch | 29 | 53 |
| IIgs ROM 01 | `iwmtest.status-08.5` | One second timer + async handshake | 102 | 255 |
| IIgs ROM 01 | `iwmtest.status-08.6` | One second timer + 2us bit cell | 102 | 255 |
| IIgs ROM 01 | `iwmtest.status-0d.1` | Check /DRVIN | 0 | 128 |
| IIgs ROM 01 | `iwmtest.status-0f.1` | Check if a drive is installed (SWIM only) | 0 | 128 |

### Recorded history

Pass counts by test and profile, oldest first. Earlier attempts can differ in configuration.

- IWMTest (IIgs ROM 01) · 33/67 → 42/67 → 53/67 → 55/67 → 59/67 → 59/67 → 61/67 → 61/67 → 61/67

Run ID `8d263fd3-2180-45d2-beaa-643e87490306`. See the [runner guide](../tests/README.md) for prerequisites.
Run the automated suite from the checkout root with `python3 tests/run.py --all --failures-only`.
A modified checkout may differ from the recorded build.

## Historical notes and manual tests

The original observations below may describe older builds and are excluded from the automated totals.
<!-- gs2-scoreboard:end -->

In GSSquared development, I frequently utilized what is known as test-driven development. Test programs are written to exercise hardware, record behavior, and then the emulator is written to also match the recorded results.

Summary:
At this time there are no known issues with 65C02 or 65816 emulation; N6502 lacks support for the "undocumented opcodes".

IIgs needs support for PAL timing and 14/16MHz mode switching effects;

IIgs IWM needs work.

With the exception of the N6502 above, this is cosmetic and none causes software to crash. 


## Tests

See [Floppy regression tests](FloppyTests.md) for disk timing, write verification, boot benchmarks and the private image archive.

| Test | Platforms | Pass/Fail | Notes |
|-|-|-|-|
| [6502IRQ](https://github.com/jawaidbazyar2/apple2validation/blob/main/Test_6502IRQ/Test_6502IRQ.md) | IIe | ✅ | Tests exact 6502 IRQ timing inside instruction execution |
| Textfunk | IIgs | ✅ | There is still a minor timing discrepancy that affects the border coloring but not display of the pictures |
| [mb-audit](https://github.com/tomcw/mb-audit) | IIe | ✅ | Tom Charlesworth amazing Mockingboard Test |
| Built-in Diag | IIe | ✅ | Passes |
| ROM 01 Built-in Diag | IIgs | ✅ | Passes |
| ROM 03 Built-in Diag | IIgs | ❌ | Fails due to missing ADB Sticky Keys |
| 6502_65C02_functional_tests | II+, IIe, IIe Enh | ✅ | 100% pass |
| [snes-tests](https://github.com/gilyon/snes-tests) | IIgs | ✅ | A pretty good SNES emulation community 65816 test |
| cycletest | IIe, IIgs | ✅ | I wrote this test, it passes 100% but it missed a few instructions, needs an update |
| IWMtest | IIgs | ✅❌ | Ian Brumby test suite for IWM - we pass about half |
| [Zellyn Audit](https://zellyn.com/a2audit/) | ✅ | IIe MMU / lang card / aux bank tests |
| Apple II+ Diagnostic Disk | II+ | ✅ | Apple tool for II+ era, disks, language card, RAM test, joystick |
| Apple IIgs Diagnostic 3.1 | IIgs | ✅❌ | Fails SCC; System Speed/Interrupts; |
| truegs | IIgs | ✅ | Tests SHR Linearization and Tech Note #201 |
| Sather 3.10B | II+ IIe IIgs | ✅ | The first cycle-counting screen demo |
| Locksmith | IIe | ✅ | Can bit-copy copy protected WOZ disks; speed test returns correct 300RPM |
| Crazy Cycles & CCII | IIe IIgs | ✅ | Correct except colorburst handling |
| XMAS Demo | IIgs | We don't handle display pixel clock shift between 14MHz/16MHz correctly |
| Woz Test Disks | IIe, IIgs | ✅ | All copy-protected woz disk images boot and run correctly |
| Alien Mind | IIgs | ✅ | Copy-protected 3.5" disk title, runs correctly |
| [MMUProbe](https://github.com/hasseily/apple2gs-tests) | IIgs | ✅ | Rikkles (Hasseily) Test of various IIgs MMU behaviors |

## Arekkusu

This series of tests deserves its own section because they are so intricate and thorough.

### Switches

[Vidmodes/Switches](https://github.com/mamedev/mame/pull/15247)

| Platforms | Pass/Fail | Notes |
|-|-|-|
| II+ | ✅❌ | |
| IIe | ✅❌ | |
| IIgs | ✅❌ | |

### Vidmodes

| Platforms | Pass/Fail | Notes |
|-|-|-|
| II+ | ✅❌ | |
| IIe | ✅❌ | |
| IIgs | ✅❌ | |

Generally speaking, GS2 is:

[ ] Doing it about half right

[x] AppleColor composite monitor colorburst latency (issues #217, #223). The IIe emits burst on horz 13-16 (Sather clocks 53-56) when graphics is selected. The monitor's burst gate only sees the last two of those cycles (horz 15-16). It integrates burst energy: each line adds the number of gated cycles (0-2), and lines without burst bleed it off. Full burst: color on the 13th line, held 131 lines after burst stops (through VBL). VIDSYNC phase 0 (graphics through horz 14) never shows color. Phase 1 (one gated cycle on a 32-line box) turns color on at box line ~25 and off ~14 lines after the box. Phases 2-4 (two gated cycles) turn color on at box line ~13 and off ~40 lines after the box. Hardware shows unstable color near the switch points; we switch cleanly. Known gaps: on hardware #217 turns color on at line 7, not 13, and phase 3 turns color off later than phase 2.

not switching character widths quite right (e.g. when switching from 40 to 80, latency in the switch interacting with the video shift registers).

On IIe, the issue is that 80 col output is shifted to the left 7 pixels compared to 40 col, and we are only adjusting for this at start of scanline; we need to adjust any time there is a switch from 80 to 40 or vice-versa.


### MemState

Latest version of this is at :

[Memstate](https://github.com/mamedev/mame/pull/15803)

| Platforms | Pass/Fail | Notes |
|-|-|-|
| IIe | ✅ | |
| IIgs | ✅ | |

### CPU

| Platforms | Pass/Fail | Notes |
|-|-|-|
| IIgs | ✅ | Completely accurate |

One of the few Arekkusu tests GS2 gets completely right.

### IRQ

| Platforms | Pass/Fail | Notes |
|-|-|-|
| IIgs | ✅❌ | We partially SEC IRQ test due to sync issue |
