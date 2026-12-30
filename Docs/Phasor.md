# Phasor emulation for GSSquared 1.3

For setup and sound controls, see the [Phasor card guide](Cards_Phasor.md).

Emulate the Applied Engineering Phasor as a selectable slot card. Share
the current Mockingboard's VIA and fixed-point AY code. Use the board logic,
timing and dual SSI-263AP speech implementation from [PR #258](https://github.com/jawaidbazyar2/gssquared/pull/258)
at [90bd2b61](https://github.com/jawaidbazyar2/gssquared/tree/90bd2b6148e2b424190bf09ef34ec97edd7f7b7b/src/devices/mockingboard).
Run both cards at the playback rate selected by GSSquared for the host.

To try both cards, run `build/GSSquared assets/gs2/DualPhasor.gs2`. The
profile places Phasors in slots 4 and 7. Select the corresponding slot in
the debugger to inspect its two VIAs and speech status. Mixer settings
are editable in the [machine profile](SystemConfigTOML.md#phasor-mixer).

Phasor retains the PR's single-edge speech model as a test reference.
The production renderer batches clocks between events. [Mockingboard](Cards_Mockingboard.md)
uses one instance of the same engine. Its active-low request drives CA1 on
the high-address VIA, and its speech output feeds both stereo channels.

## Hardware and shared code

The [Phasor hardware description](https://mirrors.apple2.org.za/ftp.apple.asimov.net/documentation/hardware/ae/ae_phasor_mini_manual.pdf)
identifies four General Instrument AY-3-8913s. The [GI data sheet](https://amigan.yatho.com/AY-3-8910.pdf)
specifies a four-bit envelope counter. Use the current 16-level AY envelope.
The PR's 32-level YM2149 implementation targets the Appletini FPGA.
Its exact DAC and envelope output are unsuitable as AY acceptance criteria.

| Responsibility | Implementation |
|---|---|
| VIA timers, registers, edge detection and interrupts | Two instances of the current `N6522` in `W6522.hpp` per card |
| AY register bus, tone, noise, envelope and waveform selection | Shared chip code in `AY8910-2.hpp` using `AyPhase.hpp` |
| Slot decoding, mode latch, chip selection and IRQ routing | Phasor-specific adapter based on the PR's `PhasorLogic.hpp` |
| Speech | Two independent PR `SSI263` engines with their original control, source, tract and parameter ROM |
| Sample scheduling and playback | Shared host-rate scheduling and bounded stereo output via `AudioSystem` |
| Mixing | Preserve Mockingboard routing. Phasor mixes twelve AY channels and two speech sockets independently |

Keep chip state independent of SDL, slot addresses and stereo placement.
Each AY supplies three channel levels before panning. Preserve immediate
register readback, timestamped playback changes, address latch validation
and high-impedance reads. Keep one implementation of each AY generator.
Preserve the existing Mockingboard channel order, gain and waveform options.

## Clocks and mode selection

Use the machine's video-cycle clock as the base rate, approximately
1.0205 MHz on NTSC. CPU acceleration must not change pitch or timer speed.
The table describes the PR behavior to reproduce.

| Mode | Value | Audible AYs | AY clock | Speech interrupt |
|---|---:|---|---:|---|
| Mockingboard compatible | 0 | Primary on each VIA | 1× | VIA CA1 |
| Native Phasor | 5 | All four | 2× | Direct slot IRQ |
| Echo+ | 7 | Both on VIA-B | 1× | No direct speech request |

Clock both VIAs and both SSI XCK inputs once per video cycle in all modes.
Only the AY master clock doubles. Apply the multiplier to tone, noise and
envelope. Advance to the mode change under the old rate before applying the
new rate. Preserve oscillator phases and register values across switches.
Keep the ordering of mode changes and AY writes within a video frame.

Reads and writes at `$C080 + 16 × slot + offset` update the mode latch.
Reads return the floating bus. Reset selects mode 0.

```text
if offset & 8 then mode = 0
mode = mode | (offset & 7)
```

For slot 4, `$C0CD` selects native, `$C0CF` selects Echo+ and `$C0C8`
restores compatibility. Preserve intermediate latch values. They select
neither VIA nor speech on the slot page.

## Slot page and AY bus

For slot `n`, decode the low byte of `$Cnxx` as follows. A selected VIA
uses A3–A0 as its register number.

| Mode | VIA-A (current index 1) | VIA-B (current index 0) |
|---|---|---|
| Compatible | A7 clear | A7 set |
| Native | A4 set | A7 set |
| Echo+ | Never | Entire page |

Broadcast writes to all selected VIAs and OR their read values. Return
the floating bus when no device responds. On a native T1C-L or T2C-L read,
sample each selected VIA first, then advance **both timers on that VIA**
one additional tick. The [reference VIA](https://github.com/hasseily/appletini-one/blob/d225b7512e7b1fdf7162a1d90a55e4ef2927ad9d/hdl/apple/via6522.v#L103-L107)
uses a shared timer clock. Keep this extra tick in the Phasor adapter.
It must not advance speech, AYs, the other VIA or the machine clock.

Port A carries AY data. PB1 and PB0 drive BDIR and BC1. PB2 holds both
AYs on that VIA in reset while low. Recompute effective pins on ORB and
DDRB writes, including pull-ups on inputs. Release reset even on an
unselected bank. With no AY driving, read back `$FF` on input pins.

In extended modes PB4 selects primary and PB3 selects secondary, both
active low. Preserve the PR's latch and transfer equations, including
Echo+ routing. A native secondary latch reaches both chips. Remember the
selection per VIA and OR simultaneously driven read values.

| Native transaction | Latch then idle | Write then idle |
|---|---|---|
| Primary | `$0F $0C` | `$0E $0C` |
| Secondary | `$17 $14` | `$16 $14` |

## Speech and interrupts

The [Appletini notice](Appletini-Phasor.LICENSE) lists the shared speech
sources, ROM transcription, mixer and license terms. Both cards include
`PhasorSSI263.hpp`. The deprecated `Ssi263.hpp` wrapper and `ssi263/` C
engine remain in the source tree and are excluded from the build.

In modes 0 and 5, speech writes are additive to the VIA decode. A6 selects
primary and A5 selects secondary. Both set broadcasts to both sockets.
A2–A0 select the register, with 4–7 aliasing filter frequency.

| Socket | Compatible completion | Default pan |
|---|---|---|
| Primary, SSI1 | VIA-B CA1 | Right |
| Secondary, SSI0 | VIA-A CA1 | Left |

Compatible reads return VIA data. A native read with neither VIA selected
and a speech select present overlays readiness on floating-bus D7. Secondary
wins if both sockets are selected. Preserve the low seven floating-bus bits.

Route enabled completion at the XCK boundary, independently of audio
delivery. In compatible mode present the falling edge to CA1 and respect
PCR, IFR and IER. In native mode OR the two enabled pending requests with
the two VIA IRQs onto this slot's IRQ. Reevaluate pending requests on mode
changes, acknowledgements and reset. Clearing one source must leave any
other asserted source intact.

Preserve the PR's warm and cold reset semantics. Do not freeze silent
sockets, skip XCK edges or defer interrupts until frame delivery. Idle
clocking changes the initial conditions of the next phoneme.

Between events only counters advance. Process each selector change, latch,
filter transition, voice and pitch divider reload, and request boundary in
the original order. Always process the first edge after a write or reset.
After reset, the scanner and filter divider can advance in bulk once
the retained setup windows have closed. The first phoneme ends this
optimization until the next reset. CTL power-down alone leaves charge and
timing state that can affect subsequent speech.

Each capacitor bank latches its four-bit selection during precharge.
The selected plates share a voltage throughout charge transfer. The
renderer uses 16-entry capacitance tables, adds fixed and switched charge
before rounding, and preserves the original saturation points.

For a Release timing comparison run `build/phasor --benchmark`. The
optional argument sets FILFREQ for the speaking cases. Try 229 (the most
frequent write in a Willy Byte startup trace), 233 (mb-audit v1.58 speech
keys A–G), or 255 (a filter transition on every clock after reload).
The default is 231. Each result is the median of seven one-second emulated
intervals at 44.1 kHz. This measures the card alone, excluding SDL and
guest execution. Run the `ssi263` test for a sample and request comparison
against single-edge stepping across all 64 phonemes and a PCM checksum
from the original per-plate renderer.

## Host audio

Obtain the selected rate from `AudioSystem::get_device_sample_rate()` at
startup and after device changes. Use it for both cards' AY generators,
mixers, stream formats, queue thresholds and time-based effects. Remove
the fixed 44.1 kHz assumption from Mockingboard. No card requires the host
to run at 48 kHz.

Use a single sample schedule per card. For each elapsed video cycle add
the selected sample rate to an integer accumulator. Emit a stereo frame
when it reaches the video cycles per second and subtract that threshold.
Both cards batch elapsed cycles before register accesses, at frame
boundaries and on device changes. Carry the remainder across video frames.
Changing the AY multiplier must never change the sample count. Both cards
catch up at each possible SSI request. Phasor also catches up before mode changes.
Each VIA still ticks on every video cycle. Predict the next SSI request
from the remaining clocks in its current slot and the reload periods of
the following slots. Recalculate after speech writes and request boundaries.
Advance all XCK edges in order within each batch, stopping at each 48 kHz
speech sample and each host sample.

The PR speech engine advances on XCK. Its `renderSample()` reads the latest
tract output and decrements a diagnostic counter expressed in 48 kHz
samples. Keep that internal contract. At 48 kHz use the PR output directly.
At other rates adapt the speech output at the engine boundary, preserving
the reference sampling cadence and converting only the speech path as
needed. Mix with host-rate AY output. Never derive D7 or IRQ timing from
the diagnostic count or converted sample count.

Preserve the PR's speech engine and speech gain controls. Pan and sum the
shared AY voices at Mockingboard gain without intermediate 8-bit rounding.
As a provisional routing choice, match Mockingboard by VIA address (low
right, high left) for both banks. Physical board levels and routing still
need verification. Use sufficient headroom for
twelve voices and both speech sockets. Remove steady AY DAC bias from each
panned sum before adding speech. The emulator uses an 8 Hz high-pass filter
at the host rate. Keep AY, speech mixing, interpolation, tone shaping
and output in floating point through SDL submission. Leave headroom above
unity. Bypass the EQ and soft limiter by default. The
optional Mono Helper delays the right channel by 256 frames at 44.1 kHz
or the equivalent duration at the selected rate on either card.
Verify filter response and delay duration at each output rate.

On a device change, discard stale playback data, update the stream and
rate-dependent state, and resume without resetting guest registers,
oscillator phases or active speech. Each card buffers two 20 ms stereo
blocks locally. When both fill, the next sample replaces the oldest block
by rotating the buffers. Each normal frame submits the occupied blocks
in order if the whole batch fits within the 100 ms SDL queue limit.
Otherwise the card discards that batch. An empty SDL queue gets 40 ms
of silence before playback resumes. Guest timing continues even when
playback stalls or no output device is available.

## Configuration and debugging

Register `phasor` in the card picker and configuration loader. Support
multiple cards with independent settings, IRQs, audio and debugger
displays named by slot. Include the PR's `DualPhasor.gs2` example.

The optional mixer fields below show the neutral defaults.

```toml
[[cards]]
slot = 4
card = "phasor"
ssi_volume_db = 0
ssi_pan = [0, 15]
ay_pan = [15, 15, 15, 0, 0, 0, 15, 15, 15, 0, 0, 0]
bass = 0
mid = 0
treble = 0
volume = 0
warmth = 0
soft_limiter = false
```

Accept integer speech gain from −5 to +5 dB and tone and volume settings
from −8 to +8. Warmth runs from 0 (off) to 8 (Appletini response) and
the soft limiter is an independent boolean. Pan values run from 0 (left) through 8 (full on both sides)
to 15 (right). Require two speech positions in secondary, primary order
and twelve AY positions in A, B, C order for each chip. Chip order is
primary A, primary B, secondary A, secondary B, where A and B identify
the VIAs. Preserve settings through load, edit and save.

## Implementation and acceptance

1. **Establish the baseline.** Record the current enhanced IIe Mockingboard
   output, host rate and idle percentage with a repeatable guest workload.
   Run [mb-audit](../tests/compatibility/devices/mb-audit.py).
2. **Share the AY and audio code.** Re-run Mockingboard tests and compare
   sound at the same rate. Check tone pitch, noise, all envelope shapes,
   waveform selection, register readback and sampled volume playback.
3. **Bring up the card.** Port the PR decoder and tests into
   [mbtest](../tests/harnesses/mbtest/). Exercise all latch values, both
   VIAs, cross-timer effects, simultaneous selection, held reset and native
   detection. Verify a fixed tone doubles in frequency in native mode and
   returns to its original pitch on exit.
4. **Integrate speech unchanged.** Run the PR speech vectors and compare
   48 kHz output with the PR. Test both sockets, broadcast, D7 priority,
   pending requests across mode switches, ACK, reset and overlapping IRQs.
   Listen to the same speech and music passages on both implementations.
5. **Verify integration.** Test 44.1, 48 and 96 kHz, a live rate change,
   stalled playback, two Phasors and a mixed Mockingboard/Phasor system.
   At a steady rate, generated frame counts must agree with elapsed video
   cycles to within one sample. Guest IRQ cycles must match across rates.
   Verify configuration round trips, invalid values and separate debugger
   displays. Run the full CTest suite.
6. **Profile after functional sign-off.** Compare silence, AY playback,
   one speaking socket and two speaking sockets under identical conditions.
   The initial enhanced IIe observations were 98% idle with current
   Mockingboard and 91% with the PR. Treat these as observations, not
   acceptance thresholds. Evaluate speech optimizations separately against
   the saved timing and audio results.
