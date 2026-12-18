# IWMTest v1.0 failure punch list

[ROM 01 baseline, 2026-12-17](Report.md) · [Measured bytes](results.csv) · [Reproduction](README.md)

**34 failures in 67 checks.** The best first targets are the unreachable disk-switch reset and the missing tachometer. Together they explain nine failures directly. The largest design issue is that several signals have different observable times even though they describe the same mechanical operation.


This is a source review of checkout `ede3f1ab` against the captured run. The baseline records final bytes. It does not record intermediate pin states, CPU speed or elapsed ticks. The proposed experiments below distinguish likely causes before changing behavior.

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
- [ ] Check the IIgs slot-speed path. [MMU speed selection](../../src/mmus/mmu_iigs.hpp#L294) uses bit 7. The [slot masks](../../src/mmus/iigs_shadow_flags.hpp#L16) appear unused. [Project notes](../AppleIIgs-Memory.md#L105) describe $C0x9/$C0x8 motor detection. Check whether $C036 bit 2 is actually set for slot 6 during this run. If clear, this mechanism cannot explain those measurements. If set, compare the effective speed with the raw ENABLE switch and the delayed bit 5 separately. Brumby’s Delay12ms saves and forces slow speed, then restores it (ASM 1914–1932). The polling loops run outside that override.
- [ ] Calibrate using the actual loop instructions. ReadIWMStatus in IWMTEST.MAC reads $C0ED then $C0EE. [NClockIIgs](../../src/NClock.hpp#L501) distinguishes synchronized accesses from fast cycles. The [3.5-inch drive](../../src/devices/floppy/Floppy35_woz.hpp#L76) uses video ticks, the controller delay uses C14M, and the suite counts loop iterations. A CPU speed error could bias several counts. It cannot produce a missing tachometer edge or repair an unreachable selector.

**Why $FF is misleading.** The 21 identical failures encode three different conditions. Step timing saturates after 255 polls, tachometer timing needs two edges, and the controller timer rejects a high byte outside a narrow window. Log the full counters before treating any of them as a timeout.

ASM line numbers below refer to IWMTEST.ASM extracted from the baseline ProDOS disk. The [capture notes](README.md) give the extraction command. Use ValidTbl and the inclusive ExpectedLowTbl/ExpectedHighTbl (ASM 2499–2561) where older comments disagree.

## 1. Reset the eject latch

- [ ] **Direct code defect.** Status 0C.3 expects $00 and reads $80. ASM 375–393 sees the eject flag twice, strobes command $03 and expects it to clear. Both pre-reset checks and the empty-drive check pass.

The SEL_03 macro drives CA2, CA1, CA0, SEL as 1001. [select_index](../../src/devices/floppy/Floppy35_woz.hpp#L80) packs those four bits into 9. [trigger_control](../../src/devices/floppy/Floppy35_woz.cpp#L221) compares against hexadecimal `0x1001` (4097). That branch is unreachable.

Use `0b1001` or a named physical selector. Verify both reset strobes, including the one before the user ejects. Expect $80, $80, $00 without reinsertion. Retain the existing sense polarity and verify the disk still reports empty.

## 2. Generate tachometer edges

- [ ] **Confirmed missing behavior.** Status 0E.2–9 all read $FF. Expected half-period counts are $3E–$44 at track 4, $38–$3E at 20/28, $33–$38 at 36/44, $2E–$33 at 52 and $28–$2E at 64/76.

[refresh_sense](../../src/devices/floppy/Floppy35_woz.cpp#L167) hardwires selector 0111 low. ReadTachometerPeriod (ASM 1677–1706) waits for one transition and counts to the next. Either loop wrapping returns $FF. The stopped-motor pass is therefore expected even with the stub. ASM 897–901 moves the track 4 sample over the track 12 sample to make room for the stopped test.

Derive a square wave from accumulated spindle phase, using [60 pulses per revolution](../NeilA235Floppy.md#L415) and the current speed zone. A full revolution has 120 half-periods. Preserve fractional phase between polls and across head changes. Check [media advancement](../../src/devices/floppy/Floppy_woz.cpp#L235) before reusing head position, especially for blank tracks and disabled drives. Avoid advancing the disk twice. Verify the two edge timestamps, the decreasing periods by zone and a steady signal when stopped.

## 3. Separate step indication from arrival

- [ ] **Strong common cause.** Status 04.1–9 return $FF instead of $01–$04. Status 0A.7 returns $00 instead of $01. The stepping signal lasts too long while the track-zero sensor responds too early.

[STEP](../../src/devices/floppy/Floppy35_woz.cpp#L225) sets a 5,000-video-tick stepping deadline and immediately commits track_num. [Sense decoding](../../src/devices/floppy/Floppy35_woz.cpp#L149) exposes the flag and the new track independently. [update_timers](../../src/devices/floppy/Floppy35_woz.hpp#L141) clears the flag on a later refresh. The comment about always returning done is stale.

ASM 742–790 records **X** and clamps to $FF if **Y** advanced at all. ASM 720–735 records **Y** alone for track zero, so $01 means 256–511 failed polls. A single shared delay cannot satisfy both observations. Measure the interval to the first done indication and the interval to valid track zero separately. Verify the loop actually exits before assuming it hangs.

Model the short step response separately from sensor validity and data readiness. Keep a pending target or sensor deadline if needed. Check the actual strobe count and physical track at each sample since ASM 795–801 issues another step between timed samples. Preserve the track 79 limit, the passing return seek of $4F, direction persistence, and the unbounded step polls before writing (ASM 1100–1115). Compare with the [drive notes](../NeilA235Floppy.md#L405) before interpreting the test as a mechanical travel time.

## 4. Model spindle readiness

- [ ] **Strong common cause.** Status 0B.1 cold expects $32–$38 and 0B.2 hot expects $13–$19. Both read $02.

ASM 886–940 waits before the first start, then immediately cycles the motor for the second. Both results are **Y** counts of 256 polls. [Motor control](../../src/devices/floppy/Floppy35_woz.cpp#L243) applies the same 5,000 ticks on every start. OFF discards ready state. STEP also overwrites ready_cycles_end with 1,000 or 5,000 ticks. A seek could therefore shorten a pending spin-up.

Track elapsed time since shutoff or residual spindle speed. Combine spindle and head-settle deadlines so both must be satisfied. Verify an immediate restart, a delayed restart, and a seek during spin-up. Keep the passing immediate motor indication (08.1–2) independent of READY. Check for stale [scheduled motor-off events](../../src/devices/floppy/Floppy35_woz.cpp#L116) during rapid toggles.

## 5. Trace the selected sense line

- [ ] **Likely routing or boot-state dependency.** Status 0D.1 and 0F.1 expect $00 and read $80. Capture the active family before editing the Sony status table.

SWIMTest runs **before** Status00Test forces internal slot 6 and enables 3.5-inch routing (ASM 590–655). The [Sony decoder](../../src/devices/floppy/Floppy35_woz.cpp#L194) already returns zero for physical selectors 1110 and 1111. [IWM status](../../src/devices/iwm/IWM2.hpp#L339) samples the routed drive. If the 5.25-inch boot path is still selected, [its write-protect circuit](../../src/devices/floppy/Floppy525_woz.cpp#L87) forces high when phase 1 is high. SEL_0D and SEL_0F set CA1 high. Passing SEL_05 and SEL_07 set it low. That predicts the exact split on a writable boot disk.

Record $C02D, $C031, unit, CA lines and which read_sense runs for all four checks. In a diagnostic repeat, explicitly select 3.5-inch routing before SWIMTest. If the failures disappear, compare boot state with a hardware run using the same media. Correct initialization or document a suite setup dependency as warranted. Preserve the ROM 03 phase-1 presence probe.

## 6. Distinguish disable from rerouting

- [ ] **Strong shared cause.** Command 08 masks $A0. Bit 5 agrees in every failure. Bit 7 alone is low.

| Check | Transition in ASM 1196–1285 | Expected | Read |
|---|---|---|---|
| 2 | ENABLE off | $80 | $00 |
| 5 | Select drive 2 then return to drive 1 | $A0 | $20 |
| 7 | Restore EN35 while disabled | $80 | $00 |
| 9 | Restore EN35 after routing away while enabled | $A0 | $20 |

[sync_drive_enables](../../src/devices/iwm/IWM2.hpp#L203) sends one boolean for all causes. [set_enable](../../src/devices/floppy/Floppy35_woz.hpp#L127) schedules a half-second stop on loss and cancels it on return. [Motor sense](../../src/devices/floppy/Floppy35_woz.cpp#L157) reports the retained motor_on latch alone. A quick round trip leaves it set.

First test whether disabled motor sense should report off while preserving the command latch. That predicts fixes for 2 and 7. Passing 3 and the first half of 8 require re-enabling to recover the prior state. For 5 and 9 separately trace SELECT and EN35 changes while enabled. Test whether active rerouting should clear the prior drive’s motor command even while the rotor coasts. Preserve 4, 6 and both halves of 8. Avoid globally forcing all disabled status reads high.

## 7. Measure controller holdover

- [ ] **Two distinct timing questions.** Status 08.3, 5, 6 in modes $00, $02, $08 expect $66. Status 08.4 in mode $01 expects $1D. All read $FF.

ASM 1006–1072 pulses ENABLE and polls **bit 5**. The ordinary modes require a full count of $E766. A high byte above $E7 or counter overflow yields $FF. Latch mode requires $001D and rejects any nonzero high byte. [enable_switch_changed](../../src/devices/iwm/IWM2.hpp#L221) schedules one C14M second for all four modes because MODE.M is clear. [enbl_asserted](../../src/devices/iwm/IWM2.hpp#L192) checks the live deadline, so frame-level drive cleanup is unlikely to explain the result.

Measure elapsed C14M ticks and the full counter at expiry or wrap. For the three long cases distinguish a fast polling loop from an incorrect divider period. For $01 verify mode readback, then investigate latch-dependent timer behavior against hardware. The current path has no such distinction. Keep this separate from the Sony half-second callback and verify mode writes still wait for holdover to end (ASM 1307–1319). Do not encode the suite’s loop counts as clock durations.

## 8. Separate handshake bits from transfer timing

- [ ] **Write 2, register layout.** First ready sample expects $FF and reads $C0 (ASM 1123–1129). The two meaningful high bits agree. [Handshake state](../../src/devices/iwm/IWM2.hpp#L140) reserves six low bits and [read](../../src/devices/iwm/IWM2.hpp#L580) returns the raw byte. Explicitly define low-bit readback and verify whether they are pulled high or bus-dependent. Initialize the entire register deterministically. Returning ones there would fix this sample alone.
- [ ] **Write 3, underrun persistence.** After starving the writer, the test writes a third byte then immediately reads Q6 (ASM 1168–1174). It expects $3F and reads $C0. Both high bits disagree. [Queueing](../../src/devices/iwm/IWM2.hpp#L620) unconditionally restores no-underrun. [Serializer advancement](../../src/devices/iwm/IWM2.hpp#L448) can immediately consume the new byte and restore ready. Trace the first empty transfer, write-request state, third store and next read. Test a latched underrun and explicit write restart condition against the [device notes](../IWM.md#L207). A low-bit mask alone would produce $FF.
- [ ] **Write 1, buffer timing.** Second-byte ready arrives on poll 3 instead of 1–2 (ASM 1130–1166). Trace each Q6 access, buffer transfer, remaining shift bits and fractional bit phase. Compare CPU timing with the 3.5-inch WOZ bit clock. IWM advances before decoding each access. Check the relative time of the first transfer and the next eight bit cells before adjusting scheduling. Preserve the one-byte queue and actual encoded data.

## Regression gate

- [ ] Capture each isolated change with the [history harness](README.md). Compare all 67 bytes, including the 33 original passes, and verify the screen. Repeat timing-sensitive cases from a fresh boot.
- [ ] Before accepting clock, motor or handshake changes, repeat ROM 01 and ROM 03 boot, ROM 03 disk self-test, an 800K write with independent readback and reboot, and the 5.25-inch synchronous copy and speed checks in `~/src/gs2_floppy_test_suite`. The [September development log](../DevelopLog.md#L12670) records an earlier all-pass result that broke real 3.5-inch writes.
