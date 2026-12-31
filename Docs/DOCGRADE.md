# DOCGRADE on the Apple IIgs

Ian Brumby's **Ensoniq Test Suite v1.1** identifies itself as **DOCGRADE 1.2**
in READ.ME. The two 800 KiB images examined contain byte-identical
`DOCGRADE.SYSTEM` files (37,956 bytes, MD5 `9a55b215d486cf8abcdd6b8f0edbfcec`).
The second disk already contains three captures by Geoff Pursell from a real
ROM 03. Keep those captures separate from emulator runs.

## Measurements

Release build, NTSC IIgs, 8 MiB, fresh system boot, slot 7 drive 1.
The baseline was revision `79e495ed` on `1.3/docgrade`.

| DOCGRADE group | Baseline ROM 01 | Updated ROM 01 | Updated ROM 03 |
|---|---:|---:|---:|
| Sound GLU | 3/11 | 11/11 | 9/11 |
| Registers | 0/2 | 2/2 | 2/2 |
| Scan and oscillator count | 2/6 | 6/6 | 6/6 |
| Modes and starts | 6/15 | 15/15 | 15/15 |
| Wave fetch and DATA | 5/12 | 12/12 | 12/12 |
| Interrupts | 3/12 | 12/12 | 12/12 |
| Power-on and reset | 0/1 | 1/1 | 0/1 |
| **Total** | **19/59** | **59/59** | **56/59** |

The register and read-latch changes brought ROM 01 to 22. Scheduling DOC
visits separately and changing phase, partner, DATA and IRQ handling brought
it to 51. Timed GLU transfers, block-move bus cycles and the late scan-count
change accounted for the last eight.

With the IIgs desktop running at stock speed, average idle time dropped
from 95–96% to 92%. That corresponds to an additional 3–4% of one host
CPU core for this workload.

Ian's November 12 report scores GSSquared 1.0 at 19/64 and his December 27
report scores GSSquared 1.2 at 21/120. The work here covers the supplied disk
and related November findings. In particular, this disk includes G5–G9,
D7, I12, I13 and R3. The reports include additional probes and output
measurements. This disk runs silently and cannot establish a score for either
report or validate the analog mix.

## Reproduction

The [private compatibility runner](../tests/compatibility/devices/README.md)
boots a disposable copy and records the guest's own verdict. Select
`python3 tests/compatibility/run.py docgrade` with the local disk configured
as described there. ROM 01 is scored against the disk's 59 checks. ROM 03
is recorded for comparison with hardware. The independent C++ checks run
with `ctest --test-dir build -R doc_accuracy`. Neither path adds tests to
the guest program.

The [offline decoder](../tests/compatibility/devices/docgrade_results.py)
reads the original program's grading tables and a saved binary or runner
JSON file. Use `--details` to see the inputs to each failed predicate.
Across 23 saved runs, including all three hardware captures, the decoder
reproduced the complete failure lists in the corresponding text files.
The compatibility runner always uses the guest's own verdict.

Use a **writable copy** of a clean disk. The program saves the next free
RESULTSn.BIN and RESULTSn.TXT pair, up to 9. An example on macOS follows.

```sh
work=$(mktemp -d)
cp "$HOME/Downloads/DOCGRADE.po" "$work/run.po"
./build/GSSquared -p 5 -ds7d1="$work/run.po"
# After all seven groups finish and the program stops, exit the emulator.
(cd "$work" && "$HOME/src/cp2_1.0.5_osx-x64_sc/cp2" extract run.po 'RESULTS*')
tr '\r' '\n' < "$work/RESULTS1.TXT"
```

Use `-p 6` for ROM 03. Scripted runs can use `--debug SOCKET`, wait for
the permanent loop at $00:548B, and call `c.quit()` via gs2debug. Allow time
for ProDOS to finish writing after the last group appears. Compare saved
files, since the display only shows the last failure.

## How the program works

Addresses below apply to the executable above. Load it at $00:2000.
Disassemble in 8-bit accumulator and index modes at entry, tracking REP/SEP
and XCE. The region after the entry JMP is a script. Decoding it all as
65816 instructions gives misleading results.

* $541E selects slow speed, copies $4444 bytes from $00:7000 to $01:2000,
  and calls the grader's setup entry. The program initializes the DOC,
  loads and verifies wave RAM, then starts the script at $2003.
* $557C reads an opcode via $FA/$FB and dispatches through $559A indexed
  by twice that byte. $5F07 stores a result at ($F8),Y with Y=0, advancing
  the pointer up to $7800. Opcode $18 seeks to $7000 plus a little-endian
  offset. $02 writes a register, $07 reads one, $09 reinitializes the
  voices, $16 drains requests and $19 grades a group.
* $5F33 waits on $C03C bit 7. $5F39 sets $C03E from X and writes A to
  $C03D. $5F43 sets the pointer, primes a read, waits and reads again.
  Some probes deliberately bypass these helpers.
* $5623 calls $01:2003. In bank 1, $2103 looks up the test's predicate at
  $2E53. $2334 interprets stack operations on the saved bytes and constants.
  Opcode $13 dispatches to a native statistics routine for S1 or G5–G9.
  Test IDs start at $3101. Group sizes and first test numbers are at
  $3074 and $307B. This is why a pass can depend on a frequency of outcomes.
* $5D52 saves the binary, $01:2006 formats the text, and $54C2 writes it.
  The first $800 bytes of the 18,384-byte file correspond to $7000–$77FF.
  The rest starts with a GX header and timing records at $7810.
  At $548B both write buffers are intact. Read $47D0 bytes at $7000 and
  the number of bytes specified by the word at $1EFE starting at $0800.
  These matched the ProDOS files extracted with CiderPress II.

Useful execution stops after the program loads are $00:6448, $00:5623
and $00:54C2. A trace ending at $6448 showed A=$0000, X=Y=$C03D before
the MVN at $6445 and A=$FFFF, X=Y=$C03E after it. A device trace recorded
only the read and write 14 ticks apart in the old implementation. The two
trailing destination reads had been reduced to internal CPU cycles. All
four accesses matter to the GLU. The trace run and uninterrupted run on
the same build produced identical binary readings.

## Baseline failure analysis

Offsets and bytes below are hexadecimal unless a count is specified.
The exact phase of a sample can move with the boot path. The test IDs
refer to this disk's grader.

### CPU port and register file

| Test | Probe and observation |
|---|---|
| G1 | $5704 sweeps 16 delays. A 16-bit store of $46A5 at $C03D changes $C03E on its second cycle. All 16 results at +000 selected register $45. A pending write can instead land in $46. |
| G2 | $5761 puts direct page at $C000. LDA ($3C),Y touches $C03D, then samples busy. All 16 bytes at +010 were zero. The grader requires at least 12 successful polls within 32 attempts each. |
| G3 | $57E8 produced 11 11 22 **33** 33 at +020. Writing register $47 replaced a pending read of $45. The fourth byte must remain 11. |
| X2 | +033..035 held FF 3E 00. Writing 3E to $E1 and 00 to $C5 must read back FF and 80. $E0 also has bits 0 and 6 pulled high. |
| X8 | +036..037 was 00 00. Writing $85 after $C5 cleared bank bit 6. With the bank set and then clear the reads are C0 80. |

$6068 runs eight probes 200 times with varied delay, writing 64 bytes per
round at +810. Each 8-byte record contains flags/delay, read latch, pointer
low/high and up to four check bytes. A record with bit 7 of its flags set
is discarded. At +3A10 there are 880 additional pairs of short address
probes. The counts below are for one updated ROM 01 run.

| Test | Probe and observation |
|---|---|
| G5 | PEI at $627A and $636A changes the pointer after reading. Neither byte redirected any baseline read. High redirected 677/1080 and low 549/1080. High must redirect at least half the trials and exceed low by 1/16 to 1/4 of the trials. |
| G6 | MVN at $6445 and $652B reads and writes $C03D with auto-increment off and on. The baseline always returned D7. Without increment D7 landed at $5A80, with increment at $5A81. The grader requires a distribution of outcomes in both cases. |
| G7 | PHA at $68AC writes B6 to $C03D then changes $C03C to register mode. RAM always took the byte. On the updated run RAM took 97, the register took 80, and 23 went to neither. Each destination must take at least 20% and 5–25% must be lost. |
| G8 | INC at $6624 makes a read followed by two writes. The baseline latch always held D8, the incremented value. A late replacement can leave a DOC fetch. The grader requires at least 20% recognizable fetches and four distinct values. There were 71/200 and 27 distinct values. |
| G9 | INC at $670A and MVN at $67E0 test the following register slot. The baseline never reused the previous register. The grader counts A7 72 at +83C and masks of 5B at +841, both with stride $40. Holding the register alone yielded 50 and 0 matches. ANDing it with the concurrent DOC fetch yielded 50 and 21. The minimum counts in 200 trials are 16 and 6. |

G6 uses the following counters at $01:65C8–65D3. The target column gives
integer weights out of 2,560. The bytes show the latch, pointer low/high and
RAM starting at $5A80. Breakpoints at $01:27DF and $01:2A67 confirmed the
counts calculated from the saved readings.

| Auto-increment | Bytes | Target | Baseline | Updated ROM 01 |
|---|---|---:|---:|---:|
| Off | D7 80 5A D7 22 | 1968 | 200 | 159 |
| Off | 11 80 5A 11 22 | 592 | 0 | 41 |
| On | 22 82 5A D7 22 33 | 662 | 0 | 52 |
| On | 33 83 5A 11 D7 33 | 653 | 0 | 55 |
| On | 22 82 5A 11 22 33 | 650 | 0 | 48 |
| On | 33 83 5A D7 22 33 | 595 | 0 | 45 |

For each setting the grader sums the absolute differences between the
observed and target fractions, then adds the unclassified fraction. Each
sum must be at most 0.30. With increment on, all 200 baseline trials had
D7 82 5A 11 D7 33, which matches none of the four patterns. The two sums
went from 0.4625 and 2.0000 to 0.0525 and 0.0427.

### Scan, phase and partners

| Test | Probe and observation |
|---|---|
| S1 | $5990 samples DATA differences for voices 0, 8, 16 and 24, 96 times each at +30C. All four baseline histograms had nearly the same fractional offset because every voice advanced simultaneously. A visit every 16 ticks separates their phases. |
| S4 | $59CB reduces 16 voices to 2 and checks voices 20 and 24. No baseline trial advanced voice 20 after the cut (+24E, stride 4). At least three trials must advance it by one and none by more. Once the terminal comparator has passed, scanning continues through voice 31. |
| S6 | +28C never showed deltas 1,0 for voices 22,21 when increasing 2 to 32. +4E5 never showed final deltas 0,1 for voices 20,24 when cutting 8 to 4. A late write advances to (old terminal OR $15) + 1. |
| S7 | $5C31 compares rows before and after removing voices 1–31 for increasing delays. At +4CF all eight controls stayed F1 and both change counts were zero. All eight controls must change. The grader requires at least 69 changed registers in rows 1–23 and at most eight in rows 24–31. The updated counts were 138 and 8. |
| M2 | +03C held 02 03 03. An odd halted swap oscillator must restart its even partner on subsequent visits, producing 02 02 02. The later control/DATA pair at +206 was 0B A5 and must be 0A with DATA in 2F–33. |
| M3 | +03F was 06 instead of 07. A CPU halt of the even swap voice incorrectly started the odd one. |
| M4 | +041 was 07 07 instead of 06 06. A halted even swap voice fetching zero must keep offering starts. |
| M7 | +046 was 66. The old even sync wrap addressed the preceding oscillator, including an invalid index for voice 0. Its odd partner should return to the head, reading 01–04. |
| M8 | +048 advanced 7B to 29. Restart zeroed the phase. Preserving it gives 7B to A4, a delta of 29 within 23–2F. |
| M11 | +1F7 and +1FF were 0A instead of 0B. A running swap partner incorrectly restarted an even one-shot. |
| M13 | +1D3 and +1DD were 09 outside 27–2B. +1E9 and +1F1 were 06 outside 2D–31. The end of an odd swap wave reset a running even partner's accumulator. |
| M15 | $564C polls for a halt at fast speed then writes swap mode. Four pairs from +222 read 03 9A instead of 02 29. The halted odd voice now offers a start on its visit. |
| X11 | +21C, +23A, +240 were 08 00 00 instead of 09 01 01. A zero under a halted free-running oscillator inhibits the partner start. |
| X3 | +04F advanced 3F to 81, delta 42 outside 21–27. Wrapping at table size minus one lost a byte each round. The counter now wraps on carry and keeps the remainder. |

S1 first requires 87 of the 96 voice 0 readings to fit in two adjacent
bins. The split between those bins estimates the starting phase. For the
other voices it compares the fit with that same phase to the fit with
offsets $3C3C, $7878 and $B4B5 in 16-bit fractions of a round. The signed
score at $01:6BE6 must reach 59,093. Replaying the grader's integer lookup
tables gave −742,382 at baseline and 585,451 after the fix. The live value
at $01:2C81 was also 585,451.

### DATA and interrupts

| Test | Probe and observation |
|---|---|
| D1 | +05A had four identical before/after pairs. After removing, halting and restoring the voice, the first halted visit must fetch the next byte in each pair. |
| D2, D3 | +062 was 00. A one-shot must fetch past the zero and retain the nonzero 81. Both predicates use this same reading. |
| D4 | +064 was 52. It and the 17 other one-shot checks should all read the table head 01 after the first halted visit. |
| D6 | +216 was 00 instead of 7F. Free-run and swap terminators must leave the last nonzero byte in DATA. |
| D7 | +4D9 repeated 52 twelve times. Changing the pointer under halted voices should produce 33 80 80 in each of four modes. |
| I1, I2 | +065 and +066 were 59 and 5B. +205 and +20C also read 59. Software halts generated wave-end IRQs. All four reads should be idle, with bit 7 high. |
| I3, I4, I7 | $5A75 reads $E0 64 times. $5BE6 records up to three (first index, source, run length) triples. At +067 the first baseline triple was 01 49 3F in all 32 trials. Lowest-number priority selected voice 4 and the GLU suppressed subsequent $E0 reads. The scanner presents voice 20 (69), drops IRQ, then presents voice 4 (49). A read in the presentation slot can repeat the source. |
| I8 | +1AC and +1AF were 59 FF. A halted voice over zero must request again after acknowledgement, giving 59 59. |
| I9, I13 | +188 and +5F8 began with source 49. Voice 20 should already be presented (69). Disabling IE or rewriting control cancels voice 4's waiting request, leaving no second source. |
| I12 | +5E5 and +5EE contained only FF. After roughly two seconds outside the scan an enabled row can request at its next visit. |
| R3 | +033 always returned FF. A cold ROM 01 commonly retains oscillator 26 (F5). The test rejects idle sources 0 and 31. |

The 32 IRQ trials start at +067 with nine bytes each. I3 requires at least
24 pairs in order 69 then 49 and no trial with 49 first. I4 requires a gap
between two distinct sources in at least one trial. I7 requires the second
source to repeat in at least one and at most half of the valid pairs. On
the updated run all 32 pairs were in order with a gap and six repeated.

### Why a swap error affected I3

An odd voice accepting a start was still offering a start back to its
partner on that same visit. The native playback regression runs two
four-visit swap waves through two complete cycles. It checks for a single
silent sample only when handing back to the even voice, as described in
[Apple IIgs Technical Note 11](https://apple2.gs/technotes/tn-iigs-011/).

Fixing the overlap exposed an earlier problem in S7. Setting every bit in
unscanned controls at once put every pair into swap mode. The script's
reset at $5F6F writes halted free-run mode, preserving the phase left by
those pairs. A debugger stop on the script fetch at $3D07 found voice 4
at $89FF76 and voice 20 at $00518C. With a period of $20000 and a step
of $1000, voice 4 needed only one visit to wrap. It beat voice 20 in the
first trial. Both one-shots then returned to zero, so the next 31 passed.

The hardware captures show a first control change of F1 to F3. The model
now separates this partial decay from full charge loss. At the end of S7
both phases were zero. At $3D07, after the intervening DATA probes, the
phases were $000000 and $005200. Voice 20 was presented first in every
trial. No special handling of the script or of either oscillator is needed.

## Checks already passing at baseline

These 19 predicates also passed on the updated ROM 01. The readings in this
table are from the baseline. DATA deltas are taken modulo 256.

| Test | Probe and accepted reading |
|---|---|
| G4 | $5840 streams A1–A4 across the $1EFF boundary, verifies both streaming and individually addressed reads at +025 and +02B, then checks B1 B2 in registers $45 and $46 at +02F. |
| X1 | $5946 searches $1700–$1707 in all 256 CPU banks for the eight-byte DOC RAM marker. The match count at +038 must be 00. |
| X10 | $590D writes 5C to register $45 with $C03F set to 12. Reading with the high byte set to 00 and 12 gives 5C both times at +031. |
| S2 | $2056 uses frequency 4 and a fixed delay with 32, 16 and 8 oscillators. The three DATA deltas at +242 were 29, 4E and 8C. Allowed ranges are 27–2C, 4B–50 and 89–8E. |
| S5 | $20CE cuts 32 to 16 and restores 32. The controls of voices 2, 3, 20 and 21 stay 00 03 00 03 at +248. |
| M1 | $32E1 starts voice 12 in swap with 13 halted. Their controls become 07 06 at +03A. |
| M5 | $33C1 runs the even voice through a sync wrap with IRQ enabled. Its control at +043 remains 0C. |
| M6 | $33DC starts the even sync voice with the odd one halted. The odd control at +045 stays 05. |
| M10 | $344E starts two zero-frequency voices. A zero at the first pointer halts it. The second keeps running on 80, giving 01 00 80 at +04A. |
| M12 | An even one-shot keeps its mode through a partner swap. After the partner leaves swap, the even voice stops at its end. Both +1D7 and +1EB hold 03. |
| M14 | $37A5 runs an odd swap and an even one-shot. A CPU halt of the even voice holds. Their respective controls at +20F and +20D are 06 and 0B. |
| X9 | $3A6C takes an even free-running voice through wrap with an odd halted swap partner. Their controls at +04D stay 00 07. |
| X4 | $3AB6 drives a voice with frequency 1. DATA at +051 changes from 01 to 33, a delta of 32 within 31–36. |
| X5 | $3AD8 plays a zero at volumes FF and 00. Both control reads at +053 show the halt bit, 01 01. |
| X6 | $3B05 changes frequency from 8 to $20 while running and then points to page $18. DATA at +055 goes 04 to D2, a delta within CA–D1, then reads 33. |
| X7 | $3B36 checks automatic halt with IE off and on. +058 gives 03 0B. The grader also checks four 0E and two 0B controls from the paired voice probes starting at +221. |
| I6 | $4297 lets voice 20 request, then cuts to eight voices. The presented source at +1B5 is still 69. |
| I10 | $42B5 ends a one-shot with IE off, then sets IE while halted. The recorded request source at +1BE is FF, meaning none. |
| I11 | $42D0 runs through a zero in free-run mode with IE set. The three source checks at +1C7, +214 and +21B all identify voice 12 (59). |

## Hardware comparison and limits

ROM 03 clocks the DOC on the opposite 7M edge to ROM 01. The model shifts
the common slot clock by one 14M tick. It uses reproducible cold IRQ latch
values instead of choosing a random source. Charge loss is an approximation
with a one-second request timeout, partial register decay after 1.5 seconds
and full control decay after 2.5 seconds. Real bits drift at different
times and depend on temperature. The interrupt controller sees the IRQ edge
after the status register changes. The scheduled delays are 11 and 12 ticks
at 14M for assertion and release, rounded up from 21 and 24 master clocks.
The score does not establish pin-level IRQ timing or analog output accuracy.

Geoff's ROM 03 runs failed G5, G6, G8, G9, S6 and S7 every time, G7 twice,
and R3 once. The idle $E0 readings were CF, CF and FF. On the emulated ROM 03
G7 lost 52/200 writes (the grader allows 10–50), G8 saw 39/200 fetches
(minimum 40), and R3 saw FF. **A higher score against ROM 01 predicates
does not imply a closer match to ROM 03.** In particular the real captures
show no G5 redirects or G8 fetch signatures, and one changed upper control
at the longest S7 delay. The emulator still produces redirects, some fetch
signatures and faster uniform register decay. These differences need further
board-specific measurements.
