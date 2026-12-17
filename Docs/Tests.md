# GSSquared Test Suites Status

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
