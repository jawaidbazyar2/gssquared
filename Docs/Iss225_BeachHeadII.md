# Issue 225 — Beach-Head II fails to boot on track 18

## Timing experiment for [#267](https://github.com/jawaidbazyar2/gssquared/issues/267)

Correcting ordinary WOZ bitstream timing alone passed the track 18 check
on three consecutive launches of the enhanced IIe (NTSC). The stock build
failed all five attempts in a single launch. Both used fresh copies of the
image below. No CPU, latch, RAM or disk data changes were needed.

| Build | Samples at $40E3 in address order | $4165 at $4621 | Outcome |
| --- | --- | --- | --- |
| Stock | 55 55 55 55 55 55 55 55 55 55 | 0A | $48A9 after five attempts |
| Base clock with fractional carry | AA AA AA AA AA 2A 2A 55 55 55 | 08 | $4635 on first attempt, 3/3 runs |

With HEAD at `a89a5194`, the experiment relinked the existing Release build
with a temporary copy of `Floppy_woz.cpp`. In the bitstream path of
`fast_forward()`, it multiplied `elapsed * advance_per_cycle` by 1,000,000,
added the previous remainder, then divided by `clock->get_vid_cycles_per_second()`.
The quotient advanced the head and the remainder carried into the next call.
For this image's Optimal Bit Timing of 32, the original advance is exact
at 1 MHz. At 1,020,484 Hz the corrected interval is 4.081936 cycles per
cell. The 49,977-cell revolution therefore takes about 204,002.92 cycles
instead of 199,908. The 33-cycle delay stays fixed while the polling phase
relative to the cell boundaries changes.

Use this image as a regression case for #267. Check for the success branch
at `$4635` rather than requiring a particular sample sequence. Arm the
breakpoints about three seconds after launch to avoid early debugger BRK
stops. Full gameplay, other timings and mixed flux/bitstream media were
outside this experiment. A general implementation should calculate the
fraction before truncating the per-cycle advance for nonstandard timings.

## Original investigation

The seek to track 18.0 is intentional. GSSquared finds the signature and passes
the checksum. The loader then samples the Disk II latch ten times, once per
revolution. **All ten samples were `$55` on every observed attempt.** The loader
rejects that result. Changing one sample in RAM confirmed the success branch.

The same WOZ reportedly boots in AppleWin. We inspected its source but have
no AppleWin runtime trace yet. The reason for the difference remains open.
No emulator code or disk image changes were made. We deferred changing CPU
bus ordering because it affects video and peripheral timing throughout the machine.

## Reproduction

- Image `~/src/AppleIIDisks/BeachHead-Disk1_A.woz`, SHA-256
  `19282049e094caa9b0e9909c4f03421b0567853cf82bb872729e9640485c1524`.
  WOZ metadata identifies Access Software's **Beach-Head II**, disk 1 side A,
  imaged by 4am on 2020-06-10. The version field is blank.
- Used the existing `build/GSSquared` with an enhanced IIe (platform 3).
  Repository HEAD at handoff was `f4d598de`. The binary's exact revision
  was not verified.
- Ran `~/bin/gs2-mcp` v0.1.6 over stdio with `--gs2-bin` pointing to the
  absolute executable path. Used MCP `launch` with `platform=3` and
  `extra_args=["-ds6d1=/absolute/path/to/copy.woz"]` on a temporary copy.
  A short splash appears, followed by the seek and eventual failure.
- For a fresh trace, set EXEC breakpoints with `bp_set` at `$40D2` (sample
  in A), `$40E3` (all ten collected), `$4118` (decision), `$4621` (caller),
  and `$4635` / `$48A9` (outcomes). MCP takes decimal addresses.
  Use `continue_exec`, `wait_stopped`, `get_regs`, `get_trace` and `read_mem`.
  Check the current PC if a queued stop belongs to an earlier run.
  End with MCP `quit`. The original session was closed.

## Loader and protection

The [Computist #51 article, page 33](https://mirrors.apple2.org.za/computist-project.net/Hardcore%20Computist/issue51.pdf#page=33)
lists a change at track `$00`, sector `$02`, offsets `$72–$77`. CiderPress2
confirmed the original bytes `60 EA EA EA EA EA`. The published replacement
`A9 E4 8D 26 40 60` stores `$E4` at `$4026` and returns. This was a clue to
locate the code. The separate article in issue 42 covers the first game.

1. `$4600` sets up a read of track `$12` (18 decimal) and initializes the
   retry count at `$4634` to five. `$461B` calls `$0400`, then `$461E` calls `$4000`.
2. `$4000` and `$4166` decode the routine using XOR constants `$CD` and `$B5`.
   Inspect it in RAM at `$4029`. The decoded instruction at `$4026` is
   `JMP $4166`. The routine re-encodes itself on return.
3. The reader searches for `AA AD AA B3`, reads 19 nibbles into
   `$4142–$4154` in descending address order, and requires their XOR to be
   `$FF`. It then checks for four consecutive `$AA` nibbles.
4. The final polling read and the timed read are both `LDA $C08C,X` with
   `X=$60` (slot 6, `$C0EC`). The second read accepts a partial nibble.

```asm
40BF  BD 8C C0    LDA $C08C,X
40C2  10 FB       BPL $40BF
40C4  C9 AA       CMP #$AA
40C6  D0 DF       BNE $40A7
40C8  08          PHP
40C9  28          PLP
40CA  08          PHP
40CB  28          PLP
40CC  08          PHP
40CD  28          PLP
40CE  EA          NOP
40CF  BD 8C C0    LDA $C08C,X
40D2  AC 59 41    LDY $4159
40D5  99 5B 41    STA $415B,Y
```

The successful poll to sample interval is `4 + 2 + 2 + 2 + 3×(3+4) + 2 = 33`
cycles. `$4159` counts samples. The ten bytes occupy `$415B–$4164`.

The comparison starting at `$40E3` counts adjacent pairs that match or
contain a zero, then adds one. A count of ten at `$4165` leaves V set on
the observed path. A smaller count executes `CLV` at `$4117`. The routine
propagates V through the saved status byte at `$4156`. At `$4621`, `BVS`
takes the retry path. After five failed attempts the loader enters the
memory-copy loop at `$48A9`. With V clear, `$4623` jumps to `$4635`.

## Measurements

One unmodified ten-sample run gave the following instruction trace timestamps
for `$40CF`. Every sample was `$55`, exactly 33 cycles after the final
successful `$40BF`. These are instruction timestamps, not direct MMU timestamps.

```text
30857166  31057076  31256983  31456890  31656800
31856707  32056614  32256524  32456431  32656338
```

The intervals repeat 199910, 199907, 199907 cycles. The mean is 199908
cycles, equivalent to 49977 four-cycle cells. The polling loop takes seven
cycles per unsuccessful read. One observed sequence was `02 05 15 55 AA`
followed by the timed `55`.

| Experiment in temporary RAM | Result |
| --- | --- |
| Original 33 cycles | Ten `$55` values, count 10, retry |
| 34 cycles | Ten `$AA` values, count 10, retry |
| 36 cycles | Ten `$AA` values, count 10, retry |
| Original timing, change only `$4164` from `$55` to `$AB` at `$40E3` | Count 9, V clear, reached `$4635` |

The last test verified the branch only. Full gameplay was not tested.
The delay experiments changed the interval between reads. Moving every
CPU bus access by one cycle would leave that interval at 33 cycles.

## Disk data and latch behavior

Inspect with CiderPress2 from the repository's development environment.

```sh
cp2=~/src/cp2_1.0.5_osx-x64_sc/cp2
disk=~/src/AppleIIDisks/BeachHead-Disk1_A.woz
"$cp2" read-sector "$disk" 0 2
"$cp2" read-track "$disk" 18
"$cp2" read-track --no-latch "$disk" 18
```

The latched signature starts at offset `$16CD`. After `$B3` the raw stream
contains `FF FE FF AE FF FE FF AE FF FE AE FE AE`, then eleven repetitions
of `10101010 00` starting at bit 47393. The trailing zero of `$AA` plus the
two extra zeros produce three consecutive zeros. The four-zero weak-bit
detector does not trigger in this run.

For the same aligned input, a small simulation of both latch algorithms
gave the same CPU-visible values. Time zero is the completion of a nibble,
which can precede the CPU's successful poll.

| Cycles after completion | 0 | 4 | 8 | 12 | 16 | 20 | 24 | 28 | 32 | 36 | 40 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Latch (hex) | AA | AA | AA | AA | 02 | 05 | 0A | 15 | 2A | 55 | AA |

Two nominal bit cells take eight emulated cycles. Leading zeros extend the
hold. The comment in [diskii_controller.hpp](../src/devices/diskii/diskii_controller.hpp#L220)
needs to be read alongside the `sequencer_state = bit` condition.

## AppleWin comparison

Inspected local `~/src/AppleWin` at `6643437b`. See
[Disk.cpp](https://github.com/AppleWin/AppleWin/blob/6643437b/source/Disk.cpp#L1199-L1508).

- Both models use four CPU cycles per cell for WOZ optimal timing 32.
  AppleWin carries a fractional remainder. GSSquared uses fixed point in
  [Floppy525_woz.hpp](../src/devices/floppy/Floppy525_woz.hpp#L53) and
  [Floppy_woz.cpp](../src/devices/floppy/Floppy_woz.cpp#L183).
- AppleWin shifts into a separate register, sets a seven-cycle latch delay,
  subtracts four per cell, and extends the delay while the register is zero.
  GSSquared combines the visible register and a hold state.
- AppleWin normally shifts in the previous bit of its head window.
  GSSquared uses the current bit. AppleWin retains 100 cells of catch-up
  after a long gap, GSSquared 32. Their weak-bit generators also differ.
- AppleWin's explicit jitter cases apply to a particular track 0 pattern
  and long sync runs on tracks 33 and above. Neither covers track 18.
  We have no evidence that adding random jitter is the right fix.

## CPU ordering and next investigation

[bus_read and bus_write](../src/cpus/base_6502.cpp#L476) perform the raw
access before `incr_cycles`. The [I/O slow path](../src/cpus/base_6502.cpp#L305)
commits elapsed cycles before invoking the MMU. The 5.25-inch drive uses
the CPU clock. [NClockII](../src/NClock.hpp#L396) advances the video scanner
and cycle handlers on the slow tick.

AppleWin's [65C02 opcode handler](https://github.com/AppleWin/AppleWin/blob/6643437b/source/CPU/cpu65C02.h#L309)
does the load before charging the instruction's four cycles. Its
[I/O macro](https://github.com/AppleWin/AppleWin/blob/6643437b/source/CPU/cpu_general.inl#L72)
passes the executed-cycle count. For a four-cycle indexed load starting
at cycle 100, the source suggests timestamps of 100 in AppleWin, 103 in
GSSquared, and 104 if GSSquared advanced first. Verify at the actual I/O
callbacks. A constant offset can cancel when the drive's time origin moves too.

1. Capture AppleWin's ten samples at `$40D2` and the branch at `$4621` with
   the same image and machine. Establish which values actually differ.
2. Compare the successful `$40BF` and timed `$40CF` accesses in both emulators.
   Log CPU timestamp, track bit offset, fractional cell position, cells
   advanced, incoming bits and visible latch. Include the preceding polls
   to locate the first divergence.
3. Test any phase hypothesis locally in the disk timing model first.
   A global CPU reorder would also affect floating-bus reads, video fetches
   relative to RAM writes, soft switches, and scheduled peripheral events.
   Validate those separately before considering a CPU-wide change.
