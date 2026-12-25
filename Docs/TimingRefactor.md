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
- [ ] Validate IIe, PAL IIe and IIgs separately without lookback. Remove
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

- [Display](../src/display/display.cpp) reads VBL for $C019 on the IIe
  and IIgs, and reads counters for IIgs $C02E/F with a slow-sync adjustment.
  [VOC](../src/devices/voc/voc.cpp) also uses VBL.
- [Raster breakpoints](../src/debugger/BreakpointTable.cpp) test the
  interval `(before, after]`. Check targets at H=0, VBL entry and frame wrap.
- [Debug protocol](../src/debugger/DebugProtocolServer.cpp), the
  [OSD](../src/ui/OSD.cpp) and display diagnostics report H/V. Distinguish
  an instruction-entry stop from the later cycle that transfers data.

## Softswitch latency

Treat the per-machine delay tables as provisional. Several values were
tuned against VIDMODES and VIDSYNC under the former ordering. First run
the phase split with the tables unchanged and record every difference.

On the II and II Plus, [VideoScannerII.cpp](../src/devices/displaypp/VideoScannerII.cpp)
applies zero-delay PAGE2 and HIRES changes immediately. The next fetch
uses the new state. The sample already emitted during Φ0 low stays intact.
The IIe (including PAL) and IIgs still patch the previous sample's flags
for zero-delay changes pending separate testing.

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
