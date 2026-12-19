# SmartPort probe · 2026-12-18

GSSquared Release d22f7ceb, IIgs ROM 01, slot 7 drive 1 SmartPort, internal slot 6 with no media. Slot 5 held a protected copy of fixed1.woz in drive 1 and a blank copy in drive 2. Each write run used a fresh disposable replacement in drive 1. These are emulator measurements for comparison with a CFFA3000.

Both boots produced the same read-only screen. The empty 5.25-inch drive reports high SENSE on all four selectors. Forcing 3.5-inch routing clears all four. The two speed settings give similar VBL counts despite very different loop counts.

~~~
IWM PROBE 1    RAW HEX    ROM 01/03
C031 00   C02D 80   C036 84   C035 08

SENSE / STATUS     05  07  0D  0F
AS FOUND           80  80  80  80
FORCE 5.25         80  80  80  80
FORCE 3.5          00  00  00  00
5.25 OFF           84  84  84  84
5.25 ON            A4  A4  A4  A4
3.5  OFF           04  04  04  04
3.5  ON            24  24  24  24
5.25 OFF CA1 0/1/0   84  84  84

36 00      01      02      08      VBL
84 0000/FF 0035/35 0000/FF 0000/FF  45
   EXTENDED MODE 00  01A4FE
04 E766/66 001D/1D E766/66 E766/66  46
   EXTENDED MODE 00  00E766
TARGET E766/66  LATCH 001D/1D

PHOTO NOW. RESET TO FINISH.
OPTIONAL WRITE TEST ON SCRATCH DISK
W ORIGINAL   P EXTRA PRE-WRITE READ
~~~

## W run

~~~
IWM WRITE HANDSHAKE - HEX

POLL  READY  PRE3  POST3
 01     C0     --    C0

TARGET 01-02 / FF / -- / 3F
PRE3 ONLY SAMPLED IN P RUN.

PHOTO NOW. RESET TO FINISH.
~~~

## P run

~~~
IWM WRITE HANDSHAKE - HEX

POLL  READY  PRE3  POST3
 01     C0     80    C0

TARGET 01-02 / FF / -- / 3F
PRE3 ONLY SAMPLED IN P RUN.

PHOTO NOW. RESET TO FINISH.
~~~

## Physical IIgs comparison

Transcribed from three photos of Probe 1 covering the read-only, W and P screens. The fixed “ROM 01/03” banner does not identify the physical ROM revision. The drive chain and 5.25-inch media state were not recorded in the photos. The entry registers match GSSquared exactly.

~~~
C031 00   C02D 80   C036 84   C035 08

SENSE / STATUS     05  07  0D  0F
AS FOUND           80  80  80  80
FORCE 5.25         80  80  80  80
FORCE 3.5          80  80  80  80
5.25 OFF           84  84  84  84
5.25 ON            24  24  A4  A4
3.5  OFF           84  84  84  84
3.5  ON            24  24  24  A4
5.25 OFF CA1 0/1/0   84  84  84

36 00      01      02      08      VBL
84 0000/FF 0035/35 0000/FF 0000/FF  46
   EXTENDED MODE 00  01A8EB
04 E766/66 001D/1D E766/66 E766/66  46
   EXTENDED MODE 00  00E766

RUN  POLL  READY  PRE3  POST3
 W    01     FF     --    3F
 P    01     FF     BF    BF
~~~

### What the comparison establishes

- **Controller holdover.** All eight ordinary counter/result pairs match, including the three fast wraps and $0035 latch count. Both machines reproduce the v1.0 timer targets at $04 only. Hardware counted $46 VBLs at both speeds. GSSquared counted $45 and $46, within one frame of phase uncertainty. The slow extended count agrees exactly. I read the fast extended count as $01A8EB in the photo versus $01A4FE in GSSquared, about 0.92% fewer iterations in the emulator. Investigate fast polling throughput separately before changing the divider.
- **SENSE.** The initial four reads agree. On this IIgs every sampled disabled selector has bit 7 high, even with 3.5-inch routing forced. In GSSquared forcing that family immediately clears bit 7. Enabled 3.5-inch selector $0F also differs ($A4 versus $24). Check enable gating and selector $0F separately. The enabled 5.25-inch pattern matches the emulator’s prediction for writable media with PHASE1 low then high. Repeat with matched drive and media conditions before assigning that difference to the controller.
### Write handshake comparison

| Run | POLL | READY | PRE3 | POST3 |
|---|---|---|---|---|
| IIgs W | 01 | FF | — | 3F |
| GS2 W | 01 | C0 | — | C0 |
| IIgs P | 01 | FF | BF | BF |
| GS2 P | 01 | C0 | 80 | C0 |

Both machines detect starvation before the third store. PRE3 has bit 7 set (ready) and bit 6 clear (underrun) on both. On the IIgs bit 6 is still clear at both POST3 samples. GS2 reports it set both times. All sampled hardware handshake values have bits 0–5 set.

Bit 7 distinguishes the hardware runs. W samples busy ($3F), P samples ready ($BF). The [P patch](../../testdev/iwmprobe/probe.s#L259) adds a handshake read and saves it before the store. It also executes a JMP back to $28B8 **after** the store, delaying POST3 by three CPU cycles. These observations cannot distinguish a read side effect from a timing difference. The printed $3F target is for W.

To isolate the difference, first add only the post-store JMP delay to W. Then compare P against a version replacing the PRE3 read with a cycle-matched read that leaves the IWM switches alone. Record bits 6 and 7 separately. The two samples do not establish when underrun clears or whether ready briefly dropped between P reads.

## SHA-256

~~~
93158c7197927ea155a2a34e798210ac3b8f8544aaa2be9578ef7817e3ec34fe  build/GSSquared
c7d40fb8bbacf3ee9f97a9db35c57c7b16dfabe937091a4b00561e3d996f6d1d  testdev/iwmprobe/iwmprobe800.hdv
~~~

## Probe 2 · GSSquared ROM 01

[One-boot hardware instructions and row definitions](../../testdev/iwmprobe/README.md). Same emulator and slot layout as Probe 1. The final SmartPort image was unchanged after the test. All three media patterns increased after writing. In this build the serializer resumes writing even without a Q7 restart. Compare the EE column against both controls on hardware.

~~~
IWM PROBE 2    HEX   SPEED 84
TRIAL       1  2  3  4
POLL        01 01 01 02
READY       C0 C0 C0 C0
W DIRECT    C0 C0 C0 C0
D JMP       C0 C0 C0 C0
C VBL       C0 C0 C0 C0
P PRE       80 80 80 80
P POST      C0 C0 C0 C0

CYCLES +2  +4  +6  +8 +12 +16 +24 +32
POST   C0  C0  C0  C0  C0  80  80  80

STARVE      80 80 80
WR 3/4/5    C0 40 C0  NEXT 80
Q7 RESET    80 C0 C0 C0
EN PULSE    80 C0 C0 C0

MEDIA       DE EE FA
BEFORE      02 01 01
AFTER       18 1A 1F
UNSENT      00 00 00
PHOTO NOW. RESET TO FINISH.
~~~

Image SHA-256 for iwmwrite800.hdv is `c1ce659b0ba88c2240558d4544912f15bd025e9c06943fd0097b07b7e27127d3`.

## Probe 2 · Physical IIgs

Transcribed from the supplied photograph. Speed is the entry value of $C036. The delay labels are extra nominal CPU cycles in decimal. The other measurements are hexadecimal.

~~~
IWM PROBE 2    HEX   SPEED 84
TRIAL       1  2  3  4
POLL        01 01 01 01
READY       FF FF FF FF
W DIRECT    3F 3F 3F 3F
D JMP       3F 3F 3F 3F
C VBL       BF BF BF BF
P PRE       BF BF BF BF
P POST      BF BF BF BF

CYCLES +2  +4  +6  +8 +12 +16 +24 +32
POST   3F  3F  3F  3F  BF  BF  BF  BF

STARVE      BF BF BF
WR 3/4/5    3F 3F 3F  NEXT BF
Q7 RESET    BF FF FF FF
EN PULSE    BF BF BF BF

MEDIA       DE EE FA
BEFORE      03 02 03
AFTER       03 02 03
UNSENT      00 00 00
PHOTO NOW. RESET TO FINISH.
~~~

### What changes the handshake

- **Timing.** W and D agree in all four trials. The extra post-store JMP alone cannot explain P. C substitutes a VBL read for P’s handshake read and reproduces P in all four trials. Reading the handshake before the store is therefore unnecessary to produce $BF. The two sequences also delay the store itself.
- **Transfer phase.** At the original store position, the last busy sample is +8 and the first ready sample is +12. These are separate trials. Including the final LDA, that is roughly 12 to 16 nominal cycles after the store. C and P add roughly 11 cycles before the store and three after, returning ready just seven nominal cycles after their later store. This suggested testing a serializer that keeps its byte cadence during starvation. The sweep does not establish a universal latency.
- **Underrun.** Repeated reads, three more writes and the brief ENABLE pulse all leave bit 6 clear. The Q7 low/high restart with a new byte restores bit 6 by the first sample. These data do not identify the exact clearing edge. Bit 7 can recover while bit 6 remains clear. Before this change, GSSquared restored bit 6 on ordinary writes and reported the same high bits for both restart paths.
- **Media.** Neither positive control (DE or FA) rose above baseline. EE therefore tells us nothing decisive about the physical write gate. Zero UNSENT means the CPU issued all stores. It does not establish successful recording. One concern in [burst](../../testdev/iwmprobe/write.s) is the JSR and register setup between the first and second stores. Check that interval against a byte time and verify sustained no-underrun status before relying on this media test.

## After the serializer change

[Build 20261218-01](history/20261218-01/build.txt) reproduced [W](history/20261218-01/probe1-w.txt) and [P](history/20261218-01/probe1-p.txt) on ROM 01. Every line of the [Probe 2 capture](history/20261218-01/probe2.txt) through EN PULSE matches the photograph, including all four trials and the eight delay samples. The first implementation used the WOZ playback rate and became ready at +6. With the controller clock at 28 C14M ticks per cell in mode $0F, the transition falls between +8 and +12.

The emulator still emits buffered bytes after starvation. The new media peaks were $0E, $0E and $14 for DE, EE and FA with zero unsent. The hardware control patterns were inconclusive, so the handshake observations alone do not justify shutting off physical writes until Q7 restarts.

### Regression checks for 20261218-01

- Brumby’s suite improved from 59 to 61 of 67 at default speed on ROM 01. Only Write 2 and Write 3 changed. All nine CTest tests passed.
- Copy II Plus formatted an 800K image and copied 17 files. CiderPress II verified all 17 against the source. This run used the controller clock change before the final mount and flux timing refinements. The final build booted the copy on ROM 03.
- CiderPress II found all 280 decoded blocks identical after a 5.25-inch copy. The Locksmith speed marker was centered.
- The full ROM 03 diagnostic was still in RAM test 2 at the 120-second cutoff. A second run skipped test 2 via the ROM test mask at $031F and reached the System Good path at $FF65F8. This verifies the selected tests only. Separate IWM coverage comes from the probes and disk operations.
