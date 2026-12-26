# IIgs IWM probes

## Probe 2 · One-boot write test

**The test destroys data on the replacement disk. Use a fresh, disposable, writable 800K floppy.** Start with a different, write-protected 800K disk. Keep valuable disks out of the drives.

1. Assign `iwmwrite800.hdv` to the CFFA3000 as a SmartPort hard disk. Use Fast speed, no accelerator, internal slot 6. Keep the SmartPort image mounted.
2. Boot with the protected disk in the first 3.5-inch drive. Press Space at the original IWMTest prompt. Wait for the eject request.
3. Eject the protected disk. Wait for the insertion prompt, insert the expendable blank in the same drive and press Space. Confirm with Y on the Probe 2 warning screen.
4. Photograph the complete **IWM PROBE 2** report, including the three MEDIA rows. Reset to finish. W and P both run automatically.

Build from this directory with `python3 build.py --write-probe`. This assembles [write.s](write.s) and [screen.s](screen.s) and also produces a 140 KB floppy variant, iwmwrite.po. The ordinary build still generates Probe 1. Both use the pinned original system file described below.

### Reading Probe 2

Results are hex except the delay labels, which give extra nominal CPU cycles in decimal. The first four columns are four repetitions. Each trial exits write mode, repeats the original two writes and starvation delay, then changes the sequence around the third write. A taken initial ready wait has a timeout guard, so its retry timing can differ from Probe 1.

| Row | Measurement |
|---|---|
| POLL, READY | Second-byte poll number and first-byte ready value from W |
| W DIRECT | Original immediate read after store 3 |
| D JMP | W plus just a three-cycle JMP between store and read |
| C VBL | P with a synchronized $C019 read in place of the PRE3 handshake read |
| P PRE, P POST | Handshake before and after store 3, with the same extra instructions as Probe 1 P |
| CYCLES / POST | Eight independent W trials with 1–16 NOPs between store and read |
| STARVE | Three consecutive reads after starving a fresh two-byte trial |
| WR 3/4/5 | Three more write/read pairs after STARVE and a later sample. |
| Q7 RESET, EN PULSE | Starved value, then three consecutive reads following a new store. Q7 is lowered then raised by the store, or ENABLE is pulsed off/on while Q7 stays high. |

Compare W with D for a delay-only effect, C with P for a possible handshake-read effect and D with C for pre-store timing. The extra accesses may affect clock alignment. Inspect bits 7 and 6 separately. A later fall in bit 6 can reflect a new underrun.

### Raw media cross-check

The probe scans the lower head before and after a sequence of three bursts. DE starts normally, EE follows a starvation gap without lowering Q7, and FA follows a second gap and a Q7 restart. Each burst starts with one store and attempts 96 additional stores paced by ready. UNSENT reports how many additional stores were skipped if the poll budget expired.

BEFORE and AFTER show the longest observed run for each pattern, accepting circular bit rotations. These are sampled runs, not exact disk byte counts. Large increases for both DE and FA with no increase for EE and zero UNSENT would support a write gate that stays closed until restart. If the controls are missing, the baseline is already high, or stores were skipped, treat the readback as inconclusive. Repeated use of the same scratch disk can leave stale markers.

## Probe 1 · Original timing and SENSE diagnostic

This diagnostic targets IWMTest v1.0's two SENSE failures, four motor timer failures and two handshake failures. The first screen still says IWMTest. The probe takes over when you press Space.

## SmartPort boot on a CFFA3000

Build with `python3 build.py`. Assign **iwmprobe800.hdv** (800 KB, 1,600 ProDOS blocks) as a SmartPort hard disk and boot it. Keep slot 6 internal. Start with a write-protected 800K disk in the first 3.5-inch drive. Leave the SmartPort image mounted throughout. The optional write tests swap only the 3.5-inch disk in drive 1.

Record the SmartPort slot and what is in each floppy drive. For comparison with GSSquared use slot 7, an empty 5.25-inch drive 1 and a blank 3.5-inch disk in drive 2. Press Space at the prompt and photograph the report. The first screen of measurements is read-only. For a PHASE1 comparison, repeat with a writable 5.25-inch disk in drive 1, still booting from SmartPort.

The 140 KB image retains the original floppy boot path. Boot medium and floppy contents affect the inherited SENSE state, so label the two configurations separately.

## First run from the 140 KB floppy — read only

1. Use a stock IIgs at Fast speed with internal slot 6. Disable any accelerator. Record ROM version, 50/60 Hz, drive models and chain order, including any drive emulator. A real 5.25-inch drive is particularly useful for the PHASE1 measurement.
2. Boot **iwmprobe.po** in slot 6 drive 1. Use a writable copy for the first run. Leave it inserted. Use a write-protected 800K disk in the first 3.5-inch drive. A second 3.5-inch drive is optional.
3. Press Space promptly at the protected-disk prompt. Leave both disks alone. Expect the running screen for about 15 seconds. Photograph the whole 40-column report. All numbers are hexadecimal.
4. Reset or power cycle to finish. The program stays on the report and never saves results to disk. Only the optional paths below issue data writes.
5. Repeat with the same disks, waiting five seconds at the first prompt before pressing Space. This lets the boot motor timer expire. Compare bit 5 in AS FOUND. If it was already clear, the first run also missed the holdover.
6. Repeat with the **5.25-inch boot copy write-protected** at boot, matching the previous key delay. Keep the 3.5-inch disk protected. This isolates the boot drive's write-protect circuit. If available, repeat with a different 5.25-inch drive type.

A single first-run photograph is useful. Label every photograph with boot disk protection and prompt delay. Use the IIgs Control Panel's Fast setting for every run. The program automatically performs the slow comparison. If the speed byte already has bit 7 clear, the two timer rows both run slow.

## Reading the report

The top line captures disk register $C031, slot ROM selection $C02D, speed $C036 and shadow register $C035 immediately before the first selector. An external slot 6 selection stops the probe. Bit 6 of $C031 selects the drive family (0 for 5.25, 1 for 3.5). Bit 7 is the head selector.

The four columns are Brumby's $05, $07, $0D and $0F status queries in that order. Each cell is the entire $C0EE read after $C0ED. Mask with $80 to compare with IWMTest, which expects zero in all four. Bit 5 is controller enable. Bits 0–4 are mode. For example, $A0 means high SENSE with enable active in mode zero.

| Observation | What it tests |
|---|---|
| AS FOUND | Boot state before the probe changes family, drive number, enable or mode |
| FORCE 5.25 and FORCE 3.5 | Repeat the same selectors after clearing and setting $C031 bit 6. No explicit enable change. Check bit 5 for natural expiry between samples. |
| OFF and ON pairs | Unit 1, mode $04 for immediate disable, first disabled then enabled. ON refers to IWM enable. No Sony motor command is sent here. |
| 5.25 OFF CA1 | Hold CA2 and CA0 high and SEL low. Toggle only PHASE1 low, high, low. GS2 predicts $04 $84 $04 with writable media. |

If the real machine enters with bit 6 set, investigate boot routing. If it enters with bit 6 clear but gives low SENSE for $0D/$0F, compare CA1, enable and protection before changing routing. A change correlated with bit 5 points to drive gating. A change with disk protection points to the 5.25-inch sensor. The four reads alone do not establish whether a SWIM chip is present.

### Timer rows

The first column is $C036. The first row uses the inherited value. The second clears only bit 7. The drive family stays at 3.5 inches, as in Brumby's code at this point. The full preceding mechanical test sequence is skipped. Each mode cell shows the 16-bit direct-page counter followed by the byte returned by the original routine.

| Mode | IWMTest target | GS2 $84 | GS2 $04 |
|---|---|---|---|
| $00 normal | E766/66 | 0000/FF | E766/66 |
| $01 latch | 001D/1D | 0035/35 | 001D/1D |
| $02 asynchronous | E766/66 | 0000/FF | E766/66 |
| $08 2 microseconds | E766/66 | 0000/FF | E766/66 |

The original $2793 routine starts the timer via $C0E9 then $C0E8. At $27A4 it loops on status bit 5. A counter wrap returns $FF with counter zero. EXTENDED repeats mode zero separately, redirecting only the overflow exit so it can count beyond $FFFF. This adds a few cycles once per wrap. VBL is another separate mode-zero trial counting rising edges of $C019 bit 7 while controller enable remains high. Allow one frame of phase uncertainty. At 60 Hz, $45–$46 means roughly 1.16 seconds. At 50 Hz expect about $3A for the same duration.

Compare the extended counts and VBL together. Similar frame counts with different loop counts isolate CPU throughput. Different frame counts indicate different elapsed enable times. If the real machine returns E766 at $84, record the frame count and latch result as well. $C036 by itself cannot reveal the effective bus speed.

## Optional destructive write tests

**Use only an expendable, writable 800K 3.5-inch disk for the replacement. The test writes raw data and can destroy its contents.** Keep the protected disk installed until the eject prompt. Do not use valuable media in either drive.

1. Photograph the read-only results. Press W and then Y to confirm. The original drive preparation runs for several seconds.
2. At the eject request, remove the protected 3.5-inch disk. At the insertion request insert the disposable writable disk and press Space. Keep the 5.25-inch boot disk in place.
3. Photograph the write report. Reset and repeat from boot with P instead of W, again starting with a protected disk. Use another blank or reinitialize the scratch disk.
4. Record W or P with each photo. Any confirmation key other than Y halts before the write. Reset to restart.

W executes Brumby's original handshake sequence at $27D6. P adds a $C0EC read after starvation just before the third byte, so its POST3 timing is deliberately different. POLL should be 01 or 02. READY should be FF and POST3 should be 3F for W. PRE3 is only sampled in P. Bit 7 means ready and bit 6 means no underrun. Compare the low six bits separately. A clear bit 6 before byte three followed by a set bit 6 after it indicates that the underrun cleared during the intervening sequence.

## Build and validation

Run `python3 build.py` here. Override `IWMTEST`, `MERLIN32`, `MACROS` and `CP2` as needed. Defaults use the laptop's ~/src tree. The builder requires the specific v1.0 executable verified by SHA-256. It works on a temporary copy using CiderPress2 and Merlin32. It emits iwmprobe.po, iwmprobe800.hdv and PROBE.SYSTEM locally and checks the executable by extracting it from both images.

The Merlin32 program is an overlay at $3960 in unused result descriptions. The builder replaces the call at $23D5 with a jump to the probe. It changes four AND #$80 masks to cycle-equivalent ORA #0 instructions to preserve raw status bytes. Original disk startup, selector instructions, polling loop and file length are retained. The 140 KB disk includes the original IWMTEST.ASM and IWMTEST.MAC sources. The SmartPort image contains only PRODOS and the patched IWMTEST.SYSTEM. The probe source and integration code are in probe.s and build.py.

Tested on GS2 ROM 01 and ROM 03 with writable S6D1, protected S5D1 and a blank S5D2. Both produced $C031=00, $C02D=80, $C036=84, $C035=00. AS FOUND and FORCE 5.25 gave 20 20 A0 A0 and FORCE 3.5 gave 20 20 20 20. Extended counts were 01A4FE and 00E766. VBL was 45 or 46. W returned 01 C0 -- C0 on ROM 03. P returned 01 C0 80 C0 on ROM 01. These are emulator baselines. The physical IIgs comparison used the SmartPort boot image.

The local research archive at `../gssquared-research/IWMTest/SmartPort-ROM01.md` contains both write variants and the read-only screen. See the [automated IWMTest](../iwmtest/README.md) for the standard ROM 01 setup.
