# System timing refactor for 1.3

Start with the NTSC Apple ][+ at stock speed. The first goal is to make the
video fetch, floating bus, CPU access and clock readings agree about which
cycle is in progress. Establish the behavior of one machine and one test at
a time before extending the model to the IIe and IIgs.

**Status.** Commit `3baad358` is the baseline before reordering. The first
experiment moved the whole clock update ahead of the CPU access on the
Apple II, II Plus and IIe. The first phase split now runs at the stock
1 MHz setting on those machines, including PAL IIe. Accelerated clocks
and the IIgs retain the batched clock path. The 8-bit scanners use the
new slot convention at all speeds. Mockingboard timing and softswitch
latency adjustments are covered below.

## Temporary timing code

Run `rg -n -F 'TODO(timing)' src` to find the remaining migration work.
Remove each marker with the code it describes.

- [ ] Once accelerated clocks and IIgs support phase timing, replace
  `before_access()` and `after_access()` with phase calls. Retire the
  `Batch<Split>` selector, `split_phase0`, `uses_phase0()` and the matching
  branch in `NClock::incr_cycles()` together. Keep fast-cycle batching
  where needed. Recheck speed changes and benchmark `$0800: JMP $0800`.
- [ ] Validate PAL IIe and IIgs separately without lookback. Remove
  each override as its machine passes. Then delete the virtual hook,
  the zero-delay flag patch and `ScanBuffer::update_last_flags()`.
  Keep the immediate scanner state update and test emitted flags.
- [ ] When moving IIgs slot advancement to fetch entry, reconcile the reset
  index, constructor reset, preset and frame wrap. Verify both frame lengths
  and preserve the IIgs-specific LUT offset and frame length handling.

## Stock 8-bit cycle

Counters measure **completed** intervals and start at zero. During CPU
cycle N, both the video fetch and the CPU access observe CPU cycle N.
At stock speed the video cycle counter also reads N throughout that cycle.
An ordinary cycle occupies 14 ticks. The initial slot is provisionally
the long cycle, so cycle zero spans ticks 0 through 15.

| Interval | Φ0 | Shared memory activity | CPU and video counters | 14M at entry |
| --- | --- | --- | --- | --- |
| First 7 ticks | Low | Scanner reads RAM and drives the floating bus | N | T |
| Next 7 ticks, or 9 on the long cycle | High | CPU transfers data or performs an internal cycle | N | T + 7 |
| Falling edge | End of cycle | Complete accounting and service due events | N + 1 | T + 14 or T + 16 |

The CPU can establish its address and R/W during Φ0 low. The table places
the observable data transfer in Φ0 high. It does not assign an exact 14M
tick to every latch or signal transition.

```cpp
// Pseudocode for one stock 8-bit cycle.
void phase0_low() {
    video_scanner->video_cycle();  // advance to this slot, fetch, latch bus byte
    c14m.add(7);
}

void phase0_high() {
    c14m.add(long_cycle ? 9 : 7);
    vid.tick();
    cpu.tick();
    for (auto &handler : cycle_handlers) handler();
    process_due();
}

phase0_low();
cpu_bus_access();                 // omit only this operation for an internal cycle
phase0_high();
```

In [base_6502.cpp](../src/cpus/base_6502.cpp), `execute_batch_core()`
checks `uses_phase0()` once per batch, including single steps. The clock
selects the specialization because a 65816 can run in a IIe or a IIgs.
Speed changes take effect at the next batch boundary.

`before_access()` and `after_access()` surround opcode and operand fetches,
cache hits, vector reads, ordinary reads and writes, and phantom accesses.
Internal cycles call both helpers with no intervening access. With
`Batch<false>`, the compiler removes the first helper and keeps only
the fast-cycle countdown and reload in the second. Keep the actual access
inline. Clang emitted separate calls for fetch and read lambdas in Release.

**Scheduled events** run at cycle completion, after the counters advance.
A deadline crossed during Φ0 low waits until the end of the cycle. Keep
peripheral cycle callbacks separate from scheduled events. Their precise
edge relative to CPU writes and interrupt sampling is still open.

[NClock](../src/NClock.hpp) checks deadlines at every stock cycle end,
including inside an instruction. [gs2.cpp](../src/gs2.cpp) retains its
instruction and batch boundary checks. The stock path advances the CPU
rail directly and leaves the local fast-cycle remainder unchanged.

## Accelerated 8-bit timing target

At every CPU speed, including Ludicrous, run the video scanner on the
same Φ0 schedule as at stock speed. The scanner fetches during the first
seven 14M ticks and is idle for the next seven. The long cycle extends
that idle interval by two ticks. CPU speed changes must preserve the
scanner's phase and fetch position.

Assume RAM and any devices clocked directly by the CPU can keep up at
any CPU speed. They impose no wait states or contention with video.
Check which devices, if any, still use the CPU clock, particularly the
Disk II controller. Devices with independent clocks keep their own timing.

The accelerated path already uses accumulated master ticks to pace video.
The remaining work is to match stock fetch timing within each slot,
including the stretch and the order of coincident CPU accesses.

## The long cycle

Sather describes the horizontal sequence and HPE′ in chapter 3 and the
extension of 6502 Φ2 by 140 ns on page 4-6 of
[Understanding the Apple II](https://archive.org/details/Understanding_the_Apple_II_1983_Quality_Software).
Both extra 14M ticks belong to the high phase.

- One NTSC line contains 64 ordinary cycles and one long cycle, totaling
  `64 × 14 + 16 = 912` master ticks.
- One frame contains `65 × 262 = 17,030` video cycles and
  `912 × 262 = 238,944` master ticks.

**Provisional placement.** HPE′ is low at hardware horizontal state
$00. Our counter mapping is $00, $40 through $7F for slots 0 through 64.
The stock path charges the extra ticks in slot 0. The baseline charged
them after slot 64.
Check the relationship between HPE′, LDPS′ and the fetch at the line
boundary. Frame totals alone cannot distinguish adjacent placements.

## Scanner position and elapsed video time

Use a preset and pre-increment so that the scanner reports the position
of the byte fetched during Φ0 low throughout the CPU access. Sather
describes the hardware counter advancing on the rising edge of LDPS′
toward the end of Φ0 on page 3-11. Pre-increment models the resulting
sequence of fetch addresses at cycle granularity.

```cpp
// Reset after establishing the frame length.
scan_index = cycles_per_frame - 1;

// At the start of video_cycle(), before looking up the address.
if (++scan_index == cycles_per_frame)
    scan_index = 0;
apply_due_mode_changes();
// Fetch from video_addresses[scan_index] and update the floating bus.
```

The first fetch uses slot 0. The IIe PAL blank-line return path also
advances exactly once. The IIgs still starts at 0 and increments after
the fetch. On 8-bit machines the preset represents the previous slot
until the first fetch. At an instruction boundary the last fetched
slot and the next instruction's first slot differ by one.

| Value | Meaning | Consumers to check |
| --- | --- | --- |
| `scan_index` | Current slot within the frame, wraps at frame length | Address lookup, mode queue, blanking, H/V counters |
| `vid.now()` | Total completed video cycles, continues across frames | Disk II, IWM, floppy timing, audio, video deadlines |
| `cpu.now()` | Total completed CPU cycles, including internal cycles | CPU timing, interrupt timestamps, CPU deadlines |
| `c14m.now()` | Elapsed master ticks, including stretch | Phase timing, frame limits, master-clock deadlines |

`vid.tick()` increments the [video clock](../src/util/ClockRail.hpp).
It neither advances the scanner nor dispatches events. Ticking it after
the fetch but before the CPU access would make an I/O handler see one
completed video cycle during CPU cycle zero.

External readers use scanner accessors. Check their semantics individually.

- [Display](../src/display/display.cpp) samples `vbl_at_cpu_access()` for
  $C019 and reads IIgs $C02E/F with a slow-sync adjustment.
  [VOC](../src/devices/voc/voc.cpp) and diagnostics use `is_vbl()` for the
  scanner's position.
- [Raster breakpoints](../src/debugger/BreakpointTable.cpp) test the
  interval `(before, after]`. Check targets at H=0, VBL entry and frame wrap.
- [Debug protocol](../src/debugger/DebugProtocolServer.cpp), the
  [OSD](../src/ui/OSD.cpp) and display diagnostics report H/V. Distinguish
  an instruction-entry stop from the later cycle that transfers data.

## Softswitch latency

Treat the per-machine delay tables as provisional. Several values were
tuned against VIDMODES and VIDSYNC under the former ordering. First run
the phase split with the tables unchanged and record every difference.

On the II, II Plus and NTSC IIe, [VideoScannerII.cpp](../src/devices/displaypp/VideoScannerII.cpp)
applies zero-delay changes immediately. These include PAGE2 and HIRES
on all three machines and 80STORE, 80COL and ALTCHAR on the NTSC IIe.
The next fetch uses the new state. On NTSC IIe the main character
selection can also change for the byte still in the video pipeline.
All samples already in the scan buffer stay intact. PAL IIe and IIgs still patch the previous sample's
flags for zero-delay changes pending separate testing.

The scanner schedules delayed changes at `scan_index + delay`.
In the clock-first experiment, a write
during slot N sees the post-incremented index N+1. A delay of one therefore
targets N+2. Pre-increment makes that same calculation target N+1.

For each switch, distinguish selection of the RAM address from interpretation
of the fetched byte. A write during Φ0 high cannot replace the byte already
read during Φ0 low. It may still affect the output circuitry for that byte.
Determine which stage actually changes before adjusting a delay or removing
lookback on the remaining machines. Check adjacent writes,
queue ordering and wraparound. Record the evidence for each decision.

## Mockingboard timer timing

Keep the VIAs on the video clock at every CPU speed. Music paced by their
interrupts should retain its stock tempo. The active card in
[mb2.cpp](../src/devices/mockingboard/mb2.cpp) registers both instances of
`N6522` from [W6522.hpp](../src/devices/mockingboard/W6522.hpp) as a single
video-cycle callback. The similarly named `N6522.hpp` uses a separate
implementation. The running card does not schedule T1 or T2 deadlines.

At stock speed the register access occurs after the video fetch. At the
end of Φ0 high the clock advances the CPU and video counters, then ticks
the VIAs, then dispatches scheduled events. A timer high-byte write loads
the counter. The VIA callback for that slot must leave the load intact.
Counting begins on the following video tick. Underflow sets the timer
flag on the transition from zero to $FFFF. An explicit T1 load replaces
any pending automatic reload, even when the new value is also $FFFF.

The native `cpu_via_irq` test models the [audit detection sequence](IRQTiming.md#mb-audit)
with T1 set to six. The table uses completed cycles since the initial STA began.

| Cycles | Observation |
| --- | --- |
| 4 | STA $C405 has loaded T1 with six. |
| 10 | LDA, LDX and CLI have completed. IRQ is still clear. |
| 11 | T1 underflows during the first cycle of STA zero page. IRQ rises. |
| 13 | STA has stored two. IFR reads $C0. |
| 20 | IRQ entry has completed before STX can overwrite the two. |

`via_reload` checks the explicit $FFFF load. `via_clock` checks a four-slot
continuous T1 period at stock, 7 MHz and Ludicrous speeds. To repeat the
guest tests with a visible window, run
`GS2_COMPAT_VISIBLE=1 python3 tests/compatibility/run.py mb-audit 6502irq --platform 3`.
Both passed on the split-cycle baseline before changing the VIA
(run `3244eea5-10af-465c-80aa-09ab3ccb3baa`). The earlier audit failure
was specific to the clock-first experiment.

## IIgs boundary

Keep the fast processor PH2 and Mega II PH0 clocks separate. A slow or SYNC
access aligns the processor with the Mega II bus. A fast CPU cycle need not
contain a video fetch. The proposed 2-low/3-high split for an ordinary fast
cycle needs confirmation. Preserve the existing IIgs path while validating
the 8-bit model, including MMU cycle classification, refresh, slow-bus waits
and PAL/NTSC presets. See the [IIgs Hardware Reference, chapter 3](https://goldstarsoftware.com/applesite/Documentation/AppleIIgsHardwareReferenceManual.PDF#page=92).

## Evidence from the first experiment

The original order was CPU access followed by the whole clock update.
The experiment moved the CPU tick, master-clock advance, video fetch,
video tick and peripheral callbacks ahead of the access. It demonstrated
the fetch ordering but also moved the timestamps seen by I/O handlers.

A direct 6502 probe stored $5A at $0400 on the cycle that fetched the
original $A5. The original core fetched $5A. The experimental core fetched
$A5 and RAM then held $5A. A following floating-bus read changed from
$33 to $44 with the same total CPU cycle count.

| Apple ][+ instruction entry | Baseline H,V | Clock-first experiment H,V |
| --- | --- | --- |
| VPR frame $6010 | 40,158 | 39,158 |
| VPR PAGE2 $6012 | 43,158 | 42,158 |
| VPR PAGE1 $601E | 43,159 | 42,159 |
| VIDMODES $6014 | 60,192 | 59,192 |
| VIDSYNC $6022 HGR phase −1 | 64,5 | 63,5 |
| VIDSYNC HGR phase 0, GR, MIX and final HGR | 0,6 | 64,5 |
| VIDSYNC HGR phase +1, RES and PAG | 1,6 | 0,6 |

All 96 measured intervals were 238,944 master ticks. VPR PAGE2 to PAGE1
remained 912 ticks. The live VPR, VIDMODES and VIDSYNC images and raw
SWITCHES page matched the immediately preceding run. Small differences
appeared at the partial scanner line in VPR and VIDSYNC MIX. These are
regression observations. Hardware alignment is still unverified.

FloatBus passed 10/10. All 18 native checks passed. The Enhanced IIe
passed BEAMPOS C019 alignment and the CLI/SEI single-IRQ test. The
Mockingboard v1.58 quick audit passed with the original 65C02 and failed
twice with the changed core. Both VIAs returned $E0 where the audit
expected $60 (50:06:00 and 60:02:00). Revisit the timer IRQ used by
[card detection](IRQTiming.md#mb-audit) separately.

Local archive IDs for comparison during the refactor

| Run | ID |
| --- | --- |
| II Plus before, second visible boot | `219c3a35-63bd-477d-9811-bba6027059ee` |
| II Plus after, including FloatBus | `fa2c083c-b314-448e-8963-9d015dd8ca62` |
| Mockingboard original core | `57100564-13eb-4336-bd13-a24672389ea7` |
| Mockingboard changed core | `010a412d-da92-4e3a-8078-d07b60610335` |

## Native checks for the phase split

Run `ctest --test-dir build -R 'cpu_phase0|vsgtest' --output-on-failure`.
The CPU check stores into $0400 during its video fetch, then reads the
floating bus through $C050. It checks an event inside the LDA and all
three counters during the data read. The scanner checks exercise the
first slot, VBL, full NTSC and PAL frames, reset, wrap, callbacks and
events. The 8-bit harness issues softswitch writes after the fetch.

## Validation after the phase split

1. Repeat the same-address store and floating-bus probe. Check the counters
   at both phases, including cycle zero, the long cycle and frame wrap.
2. Run the existing II Plus tests in visible windows. Preserve failures
   before making any compensating changes.

   ```sh
   GS2_FLOATBUS_VISIBLE=1 python3 tests/run.py floatbus-iiplus
   GS2_VIDMODES_VISIBLE=1 GS2_VIDSYNC_VISIBLE=1 python3 tests/run.py --tag vidmodes --platform 1 --repeat 2
   ```

3. Compare [FloatBus](../tests/accuracy/floatbus/README.md) guest verdicts
   and [VidModes](../tests/accuracy/arekkusu/vidmodes/README.md) timing
   separately from pixels. Capture undimmed Scanner PNGs at stops and live
   frames after resuming. An ordinary paused redraw can hide mid-frame
   switches. Account for flashing borders, the BASIC cursor and game-button
   state when comparing runs.
4. Document each test's intended behavior, expected result and source.
   Ask II Plus owners for captures with the disk version, machine, video
   standard, settings and exact test steps recorded. Use the Enhanced IIe
   and IIgs for shared behavior, identifying machine-specific differences.
5. Revisit softswitches one at a time, then repeat the affected checks.
   Keep hardware-confirmed results distinct from repeatable emulator output.

## First phase-split results

Apple II Plus run `4ad37273-0886-4484-ab6a-70651af2c236` used the original
latency tables. FloatBus passed all ten checks. The raw SWITCHES page and
live VPR image matched the pre-refactor run. PAGE2 and PAGE1 were 912
ticks apart. All 96 frame intervals were 238,944 ticks.

| Instruction entry | Baseline H,V | Clock-first H,V | Split H,V |
| --- | --- | --- | --- |
| VPR frame | 40,158 | 39,158 | 38,158 |
| VPR PAGE2 | 43,158 | 42,158 | 41,158 |
| VPR PAGE1 | 43,159 | 42,159 | 41,159 |
| VIDMODES | 60,192 | 59,192 | 58,192 |
| VIDSYNC HGR phase −1 | 64,5 | 63,5 | 62,5 |
| VIDSYNC HGR phase 0, GR, MIX and final HGR | 0,6 | 64,5 | 63,5 |
| VIDSYNC HGR phase +1, RES and PAG | 1,6 | 0,6 | 64,5 |

The debugger now reports the last fetched slot at an instruction boundary.
That accounts for one slot of the difference in reported positions. It
does not imply that the rendered picture moved by two cells.

- VIDMODES changed on the TXT, HIRES and MIX rows. PAGE2 stayed aligned
  with the baseline. Compare the two side patterns and the stray cell
  just left of the HIRES label.
- In VIDSYNC phase-zero HGR the stripes extend one cell into the left
  border and text appears at the right edge of the stripe area. RES and
  PAG matched the baseline. Investigate TEXT/GRAF latency separately.
- Enhanced IIe BEAMPOS run `254a1baa-2f5d-4b9b-b023-8a3119aa915f` failed
  the $C019 alignment check with `F-BUS ERR 1`. The samples were 38 and
  39. [BEAMPOS.S](../tests/accuracy/arekkusu/vidmodes/src/BEAMPOS.S#L289)
  documents 37 and 38 on a IIe. Investigate when the IIe exposes the VBL
  transition to a CPU read relative to the fetched byte. Keep the
  current-slot debugger position and IIgs behavior separate.

## II Plus two-cycle latency experiment

With the phase split in place, change only TEXT/GRAF and MIXED from 1
to 2 in the Apple II/II Plus table. A CPU write in slot N now affects the
fetch at N+2. PAGE2 and HIRES remain at zero. The IIe and IIgs retain
their own tables.

| Visible II Plus run | Archive ID |
| --- | --- |
| Two cycles, existing flag patch | `5a8b4a44-e71d-40cd-aeb1-eab407d77b5f` |
| Two cycles, control build omitting `update_last_flags()` | `b44670a9-4f32-4bde-89d6-154c97232575` |

All 29 PNGs matched byte for byte between the two builds. VIDMODES
scanner and live results matched the original baseline. Each of the
eight live VIDSYNC captures matched an archived pre-split image at the
same setting, allowing for different blink states across runs. In
particular, the +1 HGR live image matched run `58c276e3`. The measured
instruction positions stayed at the split values and all 72 frame
intervals per run were 238,944 ticks.

The control establishes that these two II Plus programs produced the
same images without rewriting sample flags. It does not cover every
switch sequence or the other machines. The II and II Plus now omit the
patch. A native `vsgtest` regression toggles PAGE2 and HIRES at H=13–16
and verifies that the emitted samples retain their burst window and
colorburst flags. The old patch cleared those flags. The two-cycle setting is
an emulator regression result awaiting comparison with physical hardware.

## Enhanced IIe baseline before changing $C019

Run `526f78f0-ef45-4f6b-a9e9-ca2765147c56` on `94367065` recorded the
VidModes 260421 programs. FloatBus timed out before its first dispatch
in this run. Its checks were unresolved. The emulator was unchanged
throughout. The IIe VIDMODES and VIDSYNC collectors started using sweep 2
during this run, saving paused, undimmed scanner and running frames.

The FloatBus 260630 retry `693582c4-3191-4aa5-bc81-6e9d1520fa68`
passed all ten guest checks after waiting for the Enhanced IIe STARTUP
banner before setting the $0C03 breakpoint. The earlier timeout remains
in the archive. Its cause is unconfirmed.

All 240 measured intervals were 238,944 master ticks. VIDMODES returned
to H=58, V=192 for eight intervals. FLASHHZ returned to H=13, V=0 for
eight intervals each before and after D. Its 35 counters stayed unchanged
over the delayed frame. This checks the guest delay, not the visible blink
rate. The SWITCHES table matched the archived raw text in `1070b17a`.
Only the cursor cell after the BASIC prompt differed.

Use the Enhanced IIe for the full NTSC timing sweep. Both stock IIe
profiles select the same scanner and MMU. Check the original IIe separately
for IRQ entry, read-modify-write accesses to softswitches and indexed
stores whose dummy accesses can reach I/O. The NMOS and CMOS paths in
[base_6502.cpp](../src/cpus/base_6502.cpp) differ on those bus cycles.
For cross-model image comparisons account for the character ROM.
[VIDSYNC BASIC](../tests/accuracy/arekkusu/vidmodes/src/VIDSYNC.txt)
lines 25 and 52 skip ALT on the original IIe ($FBC0 = $EA).

BEAMPOS reported `F-BUS ERR 1` with samples 38 and 39. The
[IIe reference](../tests/accuracy/arekkusu/vidmodes/src/BEAMPOS.S#L289)
is 37 and 38. This measures the relationship between $C019 and the
floating bus. It does not identify which signal should move.

VIDSYNC supplied an independent comparison on the same build. At $6022
every VBL-synchronized setting landed one slot later than the matching
vapor-lock setting, including both HGR phase offsets. The two sync
methods agreed in the earlier archive `5c854e15`. Comparing methods on
one build cancels the change in how the debugger reports scan_index.

| Setting | VAPOR H,V | VBL H,V |
| --- | --- | --- |
| HGR −1 | 62,5 | 63,5 |
| HGR 0, GR, MIX | 63,5 | 64,5 |
| HGR +1, RES, PAG, 80P, 80S | 64,5 | 0,6 |
| ALT, 80, AN3, DGR | 0,6 | 1,6 |

Compare the live HGR VAPOR +1 and VBL 0 captures at the same position.
The 70 × 64 stripe interiors at pixel (266,198) matched exactly in both
the live images and the undimmed scanner captures. The flashing border
can change independently. The paused redraw alone misses this comparison.
Keep this evidence separate from the later softswitch latency work.

## NTSC IIe RDVBL

Model the CPU read of $C019 bit 7 using the vertical counter after its
line transition. The fetched byte, H/V, blanking of the emitted sample
and floating bus still belong to the slot selected during Φ0 low.
Only [VideoScannerIIe](../src/devices/displaypp/VideoScannerIIe.hpp)
overrides the CPU read. The PAL and IIgs scanners retain their previous
timing. No switch delays changed.

| Fetched H,V | Scanner in VBL | $C019 bit 7 | HGR page 1 fetch |
| --- | --- | --- | --- |
| 63,191 | No | 1 | $3FF6, column 38 |
| 64,191 | No | 0 | $3FF7, column 39 |
| 0,192 | Yes | 0 | Horizontal blank |
| 64,261 | Yes | 1 | Last slot of vertical blank |
| 0,0 | No | 1 | Horizontal blank |

The native `check_iie_rdvbl` test verifies all 40 columns on line 191
and both signal transitions. BEAMPOS checks the entry edge relative to
the floating bus. The exit at H=64, V=261 follows the same counter model
and remains a prediction pending an independent measurement.

Enhanced IIe run `09fa1f58-c68a-4c14-9e07-99483afa0e2d` passed BEAMPOS.
All 13 VIDSYNC pairs now agree at every measured instruction entry.
VAPOR stayed at the baseline positions above and VBL moved one slot
earlier. All 216 VIDSYNC and eight VIDMODES intervals were 238,944 ticks.
The live VIDMODES PNG matched the baseline byte for byte. Only the BASIC
cursor cell changed on the raw SWITCHES page.

Timing agreement does not establish correct mode latency. Comparing the
70 × 64 interiors between methods showed black/white pixel inversions in
HGR −1 (live), 80 (live and scanner) and 80S (scanner). Account for the
guest's flashing text when examining these captures.

## NTSC IIe without lookback

Enhanced IIe run `cde12982-395e-42e0-90fa-68d134706467` removed the
NTSC IIe flag patch with the delay table unchanged. Compare against
`09fa1f58-c68a-4c14-9e07-99483afa0e2d` above. The native
`check_iie_text_flags` regression toggles 80COL and ALTCHAR on adjacent
visible slots. It failed with the patch and passed without it.

BEAMPOS still passed. All VIDMODES and VIDSYNC stop positions matched
the baseline and all 224 intervals were 238,944 ticks. The image changes
isolate ALTCHAR.

- VIDMODES changed only on the $C00F row (PNG y=214–229), in both the
  live and scanner captures. The paused frame 18 redraw was unchanged.
- VIDSYNC ALT at phase zero now shows an A at the left of the logo
  pattern and changes the right border. Both VAPOR and VBL show the
  same shift. Other modes showed no change in the box interior beyond
  black/white inversions consistent with flashing text.

The new ALTCHAR selection starts one 40-column cell later. The old patch
changed the character ROM selection for the already fetched byte.
Check $C00E/$C00F against the physical Enhanced IIe using ALT phase zero
and the VIDMODES 40/80-column row. If the hardware selects the glyph
after the RAM fetch, model that stage before emitting the sample.

## NTSC IIe TEXT/GRAF and MIXED latency

Enhanced IIe run `d4ffb75b-9d1d-4e64-a112-427fd5a9542e` changed both
delays from 1 to 2. A CPU switch access at H first affects the fetch at
H+2. Compare the right-hand VIDMODES pattern with the
[Enhanced IIe hardware photo](https://github.com/user-attachments/assets/bc7773d6-567d-40ec-bcab-89997d463eaf).
The lower TXT and MIX rows now preserve both `40>` and `<40`. PAGE2
was pixel-identical to the previous live and scanner captures. The
80ST, upper TXT, DHIRES and HIRES rows also changed. Transition artifacts
still need hardware comparisons.

BEAMPOS passed. All 224 measured intervals remained 238,944 master ticks
and all 13 VAPOR/VBL pairs agreed on H,V. At HGR phase zero, the last
fetch before VIDSYNC's frame instruction is H=63. Counting through
backY and the two HBL stores puts the writes at H=3 and H=13, so the
graphics pulse covers H=5 through H=14. The native partial burst test
now shifts both stores with phase and retains the AppleColor expectations.
The live phase-zero box stayed monochrome and phase +1 showed partial color.

Use physical hardware as the reference for 80-column work. GSSquared
already starts 80-column output seven 14 MHz ticks earlier than 40-column
output. Check for a repeated byte on 80-to-40 transitions that must
realign to a 40-column boundary before adjusting individual switch delays.

## IIe mid-line column changes

The composite generator previously chose the shift from the first cell
of each line. It now positions each fetched pattern independently. With
the IIe shift enabled, slot h starts double-resolution output at dot 14h
and single-resolution output at 14h + 7. The shifter holds seven dots
across slots. On 80→40 it repeats the previous main dots before starting
the 40-column pattern. On 40→80 auxiliary dots replace the pending tail.
These are output rules. Scanner fetches and softswitch delays are unchanged.

Enhanced IIe VIDMODES run `828364a4-f0b3-4456-9552-622092144007` aligns
the 80ST and upper TXT center labels with the other three. Both the live
and scanner captures preserve the upper TXT right-hand pattern pixel for
pixel against `d4ffb75b-9d1d-4e64-a112-427fd5a9542e`. The 80VID and
ALTCHAR patterns also change. The exact dots repeated or lost at a
transition remain a model pending close-up hardware measurements.
The NTSC color decoder still uses a 560-dot window based on the first
cell. Check the right edge separately for lines starting in 80 columns
and ending in 40 columns.

## IIe ALTCHAR timing before the pipeline

In run `828364a4-f0b3-4456-9552-622092144007`, VIDSYNC ALT phase zero
still shows an A before the Apple logos and loses the right marker.
Both edges appear one 40-column cell late compared with
[the IIe hardware pattern](https://github.com/user-attachments/assets/c40ee0af-b0e2-4a52-af64-9c8a1f3a9b29).
VAPOR and VBL agree on beam position, so that check alone misses this error.

This run recorded ALTCHAR at RAM fetch. The old native flag test
checked that convention, which left the main character one cell late.

## NTSC IIe video pipeline

[Sather, *Understanding the Apple IIe*, pp. 8-26–27](https://www.dmcmillan.co.uk/blog/apple-iie-without-a-keyboard/Understanding_the_Apple_IIe.pdf#page=236)
describes the auxiliary and motherboard pattern loads in Figure 8.7.
Table 8.3 connects ALTCHRSET to the video ROM address. The discussion
of mixed mode on pp. 8-37–39 distinguishes GR+1 and GR+2.

| Time | NTSC IIe scanner action |
| --- | --- |
| Φ0 low, slot N | Finish the prior visible pair. Fetch main and auxiliary RAM for N. The main byte drives the floating bus immediately. |
| Before the CPU switch access | Retain the auxiliary character selection with the RAM data. |
| Φ0 high, slot N | The CPU can write RAM or switch ALTCHAR. Neither action changes the fetched bytes. |
| Start of slot N+1 | Sample the main character selection and publish the pair before any following blank or sync. |

The scanner records the ROM selections. The generator resolves the glyphs
when it drains the buffer. The auxiliary lookup uses the earlier selection
when `VS_FL_AUX_ALT_DIFF` is set. Treat the exact position of the auxiliary
load relative to the IOU switch window as a hypothesis. The model resolves
two half-cell selections without simulating individual ROM propagation
delays. It adds no CPU clock callbacks.

TEXT and MIXED now enter a graphics latch instead of the delay queue.
A CPU write in N reaches GR+1 after the N+1 address selection. Fetch N+2
uses it and carries that mode with the bytes to the ROM stage. Two writes
on adjacent cycles can therefore produce a single-slot pulse. The fetch
position, RDVBL, burst window and sync positions retain their previous
timing. During visible output the debugger sees one pair in flight. H=0
emits the last pair before blanking. Reset discards unfinished data.

`check_iie_pipeline` exercises write-after-fetch, both ALTCHAR edges,
separate 80-column glyphs, a one-slot graphics pulse, H=64 and reset.
The PAL IIe and IIgs retain their existing timing.

Enhanced IIe run `4d23f032-a332-45b7-aba9-a2fee4489c2c` passed BEAMPOS
and all ten FloatBus 260630 checks. Against `828364a4`, all 224 intervals
remained 238,944 ticks and all 13 VAPOR/VBL pairs agreed on H,V.

- VIDMODES changed only on the $C00F row. Its left 40-column pattern
  matches the earlier aligned capture in `09fa1f58`. The hardware photo
  leaves the exact right-hand 80-column edge glyphs uncertain.
- VIDSYNC ALT phase zero shows logos between the two markers under both
  sync methods. Both live and scanner images match `09fa1f58`. All other
  live captures matched `828364a4`. The paused scanner MIX captures
  also changed at the beam (x=568–587, y=48–49), consistent with holding
  the most recent fetch for the main ROM load.
