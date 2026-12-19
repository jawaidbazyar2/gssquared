# IWMTest v1.0 failure punch list

[ROM 01 baseline, 2026-12-17](Report.md) · [Measured bytes](results.csv) · [Reproduction](README.md)

**[20261218-01](Report.md) · 61 passes, 6 failures.** All three write checks pass. Only Write 2 and Write 3 changed. The four default-speed timer checks and two SWIM checks remain. [Both probes](SmartPort-ROM01.md#after-the-serializer-change) match the physical handshake samples.

**[20261217-06](Report.md) · 59 passes, 8 failures.** The new IWM divider passes all four timer checks at forced slow speed (63/67). The standard capture retains the default speed and routing. See [the timer comparison](#7-measure-controller-holdover).

**[20261217-05](Report.md) · 59 passes, 8 failures.** All nine Command 08 checks pass. Four controller timer checks, two write handshake checks and two setup-dependent drive sense checks remain.

**[20261217-04](Report.md) · 55 passes, 12 failures.** Cold and hot spindle readiness now pass. The remaining failures cover drive routing, motor selection, controller holdover and the write handshake.

**[20261217-03](Report.md) · 53 passes, 14 failures.** The nine STEP measurements, track-zero timing and disk-switched reset now pass. All 42 previous passes held. The remaining failures cover spindle readiness, drive routing, motor selection, controller holdover and the write handshake.

**[20261217-02](Report.md) · 25 failures in 67 checks.** The tachometer and FPI motor detector together cleared all eight running tachometer checks and Write 1. All 33 baseline passes held.

**Baseline · 34 failures in 67 checks.** The table groups the original failures from checkout `ede3f1ab`. The capture records final bytes only. The experiments below use those results to distinguish possible causes.

| Work item | Failing checks | Count |
|---|---|---:|
| [Reset the eject latch](#1-reset-the-eject-latch) | Status 0C.3 | 1 |
| [Generate tachometer edges](#2-generate-tachometer-edges) | Status 0E.2–9 | 8 |
| [Separate step indication from arrival](#3-separate-step-indication-from-arrival) | Status 04.1–9 and 0A.7 | 10 |
| [Model spindle readiness](#4-model-spindle-readiness) | Status 0B.1–2 | 2 |
| [Trace the selected sense line](#5-trace-the-selected-sense-line) | Status 0D.1 and 0F.1 | 2 |
| [Distinguish disable from rerouting](#6-distinguish-disable-from-rerouting) | Command 08.2, 5, 7, 9 | 4 |
| [Measure controller holdover](#7-measure-controller-holdover) | Status 08.3–6 | 4 |
| [Separate handshake bits from transfer timing](#8-separate-handshake-bits-from-transfer-timing) | Write 1–3 | 3 |

## Before tuning any timer

- [ ] Trace the first and last poll of each loop, the number of polls, CPU cycles, video ticks, C14M ticks, $C036, effective CPU speed, IWM mode and $C031. Buffer observations at existing accesses. Extra I/O reads can change the test. Use the same ROM, disk swap and build record as the baseline.
- [x] Implement [FPI motor address detection](../AppleIIgs-Memory.md#3-0-slot-7-4-disk-motor-on-detect). $C036 was $84 at the initial prompt. With the detector active, reads and writes to $C0E9 select slow execution and $C0E8 releases it. The timer loop starts after $C0E8, so revisit its polling rate independently.
- [ ] Calibrate using the actual loop instructions. ReadIWMStatus in IWMTEST.MAC reads $C0ED then $C0EE. [NClockIIgs](../../src/NClock.hpp#L501) distinguishes synchronized accesses from fast cycles. The [3.5-inch drive](../../src/devices/floppy/Floppy35_woz.hpp#L76) uses video ticks, the controller delay uses C14M, and the suite counts loop iterations. A CPU speed error could bias several counts. It cannot produce a missing tachometer edge or repair an unreachable selector.

**Why $FF is misleading.** The 21 identical failures encode three different conditions. Step timing saturates after 255 polls, tachometer timing needs two edges, and the controller timer rejects a high byte outside a narrow window. Log the full counters before treating any of them as a timeout.

ASM line numbers below refer to IWMTEST.ASM extracted from the baseline ProDOS disk. The [capture notes](README.md) give the extraction command. Use ValidTbl and the inclusive ExpectedLowTbl/ExpectedHighTbl (ASM 2499–2561) where older comments disagree.

## 1. Reset the eject latch

- [x] [Command $03](../../src/devices/floppy/Floppy35_woz.cpp#L233) now compares its four-bit selector against `0b1001`. The former `0x1001` could never match. Status 0C returned $80, $80, $00 across the reset strobe (ASM 375–393). The empty-drive check still passes.

## 2. Generate tachometer edges

- [x] Generate 60 pulses per revolution. [sample_tachometer](../../src/devices/floppy/Floppy35_woz.cpp#L135) accumulates phase in video time at the current cylinder zone's nominal RPM. It accounts for elapsed time at the old speed before changing zones. Stopping the motor holds the line low.
- [x] Resolve the CPU polling rate. With FPI detection and default settings, the [new run](history/20261217-02/complete.txt) reproduced the forced-slow tachometer counts below.

ReadTachometerPeriod (ASM 1677–1706) waits for one transition and counts to the next. Either loop wrapping returns $FF. The baseline always read a low signal, so every sample returned $FF. ASM 897–901 copies the track 4 sample over track 12 to make room for the stopped test.

### ROM 01 tachometer comparison, 2026-12-17

Before adding FPI detection, two fresh boots used working copies of `assets/floppyimages/blank-35-prodos.woz` in place of `fixed1.woz`. The second run changed $C036 from $84 to $04 through the debugger at the initial protected-disk prompt. Counts below are decimal. The stopped check returned $FF and passed in both runs.

| Test tracks | RPM | Expected polls | Default | Forced slow |
|---|---:|---:|---:|---:|
| 4 | 394 | 62–68 | 118 | 64 |
| 20, 28 | 429 | 56–62 | 108, 109 | 59, 59 |
| 36, 44 | 472 | 51–56 | 98, 98 | 54, 54 |
| 52 | 525 | 46–51 | 88 | 48 |
| 64, 76 | 590 | 40–46 | 79, 79 | 43, 43 |

At default speed only the eight running tachometer bytes changed from baseline (33/67 passing). Forced slow passed all nine tachometer checks and Write 1 (42/67 passing). The FPI run matched those nine gains while preserving the baseline motor-off timer results. The timer loop follows $C0E8, which releases the slot 6 slowdown.

## 3. Separate step indication from arrival

- [x] [STEP](../../src/devices/floppy/Floppy35_woz.cpp#L237) changes the logical track immediately and holds the stepping indication active for 32 video ticks. All nine Status 04 samples returned $02, within $01–$04. The loop at $252E takes 15 slow cycles per ordinary failed poll and saturates its X result at $FF.
- [x] [Track-zero sense](../../src/devices/floppy/Floppy35_woz.cpp#L172) asserts 6,000 video ticks after moving from track 1 to 0. Outward commands at the stop leave that deadline alone. Status 0A.7 returned $01. The loop at $24F8 crosses a page on the backward branch and records only Y, so $01 represents 256–511 failed polls. The return seek still measured $4F steps.

Both delays are estimates within IWMTest's timing windows. The [drive notes](../NeilA235Floppy.md#L405) specify 12 ms for track-zero validity. The test observes an earlier transition. READY timing remains independent and unchanged.

## 4. Model spindle readiness

- [x] Status 0B.1 returned $35 cold (accepted $32–$38) and 0B.2 returned $16 hot (accepted $13–$19). Only these two bytes changed from the previous capture.

[Motor control](../../src/devices/floppy/Floppy35_woz.cpp#L117) estimates READY at 200 ms from rest and 85 ms for an immediate restart. Residual speed decays linearly over 60 ms, giving 142.5 ms after 30 ms off. An interrupted spin-up starts coasting from partial speed. READY also waits for the head to settle. The motor status and tachometer still switch off immediately.

ASM 886–940 measures two endpoints in groups of 256 polls. The 60 ms coast is a modeling assumption based on the comment at line 887. The compiled Delay12ms routine uses 48 iterations of a 256-count loop at slow speed, about 60 ms per call. Five calls plus the stopped tachometer test leave the drive off for about 307 ms. The suite does not measure intermediate restarts.

## 5. Trace the selected sense line

**[Physical SmartPort comparison](SmartPort-ROM01.md#physical-iigs-comparison).** The inherited readings agree. The physical IIgs also returns high SENSE for $0D and $0F. Forcing 3.5-inch routing while disabled still gives high SENSE on hardware. Revisit disabled SENSE gating before relying on the emulator-only routing override below. With enable asserted, $0F alone remains high on the physical 3.5-inch path. Ian reports a SWIM revision. Keep the original v1.0 baseline until the revised test can be compared.

- [x] **Confirmed setup dependency on ROM 01.** The default run reads the 5.25-inch write-protect line for all four SWIM checks. The two failures remain in the baseline.

`SWIMTest` ($23E8–$2408) runs before `Status00Test` sets $C031 bit 6 (ASM 590–655). The four selector macros change only bit 7 of $C031. [Apple IIgs Hardware Reference, Table 7-2](https://downloads.reactivemicro.com/Apple%20II%20Items/Documentation/Manuals/IIgs/IIgs%20Hardware%20Reference.pdf#page=88) identifies bit 6 as the drive family selector.

I traced [the IWM status read](../../src/devices/iwm/IWM2.hpp#L339) on three fresh boots. All entered with $C02D = $80, $C031 = $00, unit 0 and the ENABLE switch off. The first two still had /ENBL asserted by the controller timer. The third booted a copy of PRODOS and IWMTEST.SYSTEM on an 800 KB WOZ, then swapped in the protected disk at the prompt. Its /ENBL was inactive and S6D1 was empty.

| Setup during SWIMTest | Family | $05 | $07 | $0D | $0F |
|---|---|---|---|---|---|
| Writable S6D1 boot disk | 5.25 | $00 | $00 | $80 | $80 |
| Same boot, set $C031 bit 6 | 3.5 | $00 | $00 | $00 | $00 |
| S5D1 boot, empty S6D1 | 5.25 | $80 | $80 | $80 | $80 |

CA2/CA1/CA0 was 101 for $05/$07 and 111 for $0D/$0F. [Floppy525_woz::read_sense](../../src/devices/floppy/Floppy525_woz.cpp#L87) returns high with CA1 high or an empty drive. That explains both patterns, including why the first two checks pass with writable media.

To reproduce the diagnostic on the standard build, break at $23E8, save $C031 bit 6 and set it. Break at $2408 before RTS and restore only that bit. The full run passed 57/67. Compared with [20261217-04](history/20261217-04/complete.txt), only $33F0 and $3402 changed, both from $80 to $00. Keep this override out of the normal capture.

- [ ] Compare the same boot media and switch states on a physical IIgs before changing drive behavior. Preserve the ROM 03 phase-1 presence probe.

## 6. Distinguish disable from rerouting

- [x] [Motor sense](../../src/devices/floppy/Floppy35_woz.cpp#L191) reports off while the drive is disabled. The motor command survives until the existing half-second stop expires. Re-enabling in that interval cancels the stop and preserves READY. This change alone fixed checks 2 and 7.
- [x] When an asserted /ENBL moves to another unit or family, [the IWM](../../src/devices/iwm/IWM2.hpp#L203) tells the previously enabled drive it lost selection. The [3.5-inch drive](../../src/devices/floppy/Floppy35_woz.hpp#L135) drops the motor command and begins coasting. Changing routing with /ENBL inactive leaves the command alone. This fixed checks 5 and 9.

| Command 08 transition (ASM 1196–1285) | Before | Disabled sense only | Both changes |
|---|---|---|---|
| 2 · Disable | $00 | $80 | $80 |
| 5 · Select drive 2 then return to drive 1 | $20 | $20 | $A0 |
| 7 · Restore EN35 while disabled | $00 | $80 | $80 |
| 9 · Restore EN35 after routing away while enabled | $20 | $20 | $A0 |

Only those four bytes changed from 20261217-04. Bit 5 stayed correct. Checks 3 and 8 verify recovery after a brief disable. The [daisy-chain circuit analysis](https://www.bigmessowires.com/2015/03/25/apple-ii-emulation-forever/) describes a delayed disable and separate inputs for drive 2 and 3.5-inch selection. The model follows IWMTest for the disabled EN35 round trip. These checks do not measure the duration of the delayed stop.

## 7. Measure controller holdover

- [x] [IWM /ENBL holdover](../../src/devices/iwm/IWM2.hpp#L222) now uses the [Rev B divider measurements](https://www.applefritter.com/comment/111125). MODE.M bypasses the timer. Otherwise LATCH selects 4,063 FCLKs instead of 8,322,815. Each FCLK is two C14M ticks. Reasserting ENABLE cancels the deadline. This timer is independent of the Sony motor stop.
- [x] Compare fast and slow polling on a [physical IIgs](SmartPort-ROM01.md#physical-iigs-comparison). All four standard counters match at each speed. Keep the fast v1.0 failures in the historical score. They reproduce on hardware.
- [ ] Investigate the roughly 0.9% fast extended-count discrepancy separately. The probe measures loop throughput and elapsed frames, not the precise speed transition at $C0E8.

### ROM 01 timer comparison

The diagnostic build logged the C14M clock at the $C0E8 write and at existing $C0EE status reads, along with the 16-bit counter at $0D–$0E. Each interval below gives elapsed ticks at the last bit-5-high read and first bit-5-low read. Both speeds bracket the same deadlines. The default build reproduced the instrumented default results byte for byte.

| Mode | Deadline | $84 interval | $84 counter | $04 interval | $04 counter |
|---|---:|---:|---|---:|---|
| $00 | 16,645,630 | 16,645,504–16,645,644 | wrap | 16,645,612–16,645,894 | $E766 |
| $01 | 8,126 | 8,102–8,256 | $0035 | 7,970–8,250 | $001D |
| $02 | 16,645,630 | 16,645,602–16,645,728 | wrap | 16,645,614–16,645,894 | $E766 |
| $08 | 16,645,630 | 16,645,574–16,645,700 | wrap | 16,645,614–16,645,894 | $E766 |

At default speed ($C036 = $84), $C0E8 releases the slot 6 slowdown. The three long loops still see bit 5 high at counter $FFFF around tick 10,121,804. They wrap to $0000 and return $FF. Subsequent reads come from the next mode-setting loop, which waits for /ENBL to drop. LATCH mode completes without wrapping.

For the diagnostic repeat, clear bit 7 of $C036 at the protected-disk prompt. The slow loop at $27A4 uses 20 cycles per ordinary iteration plus seven on each low-byte wrap. All four counters match exactly. Write 1 changes from $01 to $02, both passing. The other 62 results stay unchanged.

## 8. Separate handshake bits from transfer timing

**[Physical Probe 2](SmartPort-ROM01.md#probe-2--physical-iigs).** The delay-only control stayed at $3F. A VBL read in place of PRE3 reproduced $BF. The third-store timing relative to the serializer matters. A handshake read side effect is unnecessary to explain the result.

- [x] Compare recovery sequences. Three additional stores and a short ENABLE pulse left underrun asserted. The Q7 restart sequence restored normal status.
- [x] **Write 1, buffer timing.** FPI detection brought the second-byte ready sample from poll 3 to poll 1. The new serializer preserves this result.
- [x] **Write 2, register layout.** [Handshake readback](../../src/devices/iwm/IWMWriteShift.hpp) now derives bit 7 from buffer availability, bit 6 from the underrun latch and returns ones for bits 0–5. READY changed from $C0 to $FF.
- [x] **Write 3, underrun persistence.** POST3 changed from $C0 to $3F. Empty byte slots continue at the controller rate. No data is written during an empty slot. Q7 rising starts a fresh session. The exact clearing edge is a modeling choice since the probe observes the complete restart sequence.
- [ ] Physical write gating remains unresolved. Neither control pattern increased in the hardware readback. Avoid inferring disk writes from ready or the number of stores alone.

## Regression gate

- [ ] Capture each isolated change with the [history harness](README.md). Compare all 67 bytes, including the 33 original passes, and verify the screen. Repeat timing-sensitive cases from a fresh boot.
- [ ] Before accepting clock, motor or handshake changes, repeat ROM 01 and ROM 03 boot, ROM 03 disk self-test, an 800K write with independent readback and reboot, and the 5.25-inch synchronous copy and speed checks in `~/src/gs2_floppy_test_suite`. The [September development log](../DevelopLog.md#L12670) records an earlier all-pass result that broke real 3.5-inch writes.
