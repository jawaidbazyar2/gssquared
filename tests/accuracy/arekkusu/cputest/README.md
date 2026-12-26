# Arekkusu CpuTest 260818

Run `python3 tests/run.py cpu-cycles` on both IIgs profiles. The runner
boots the [original 140 KB release disk](disks/CpuTest_260818.po) from
slot 6. STARTUP launches CPUCYCLES automatically. See the author's
[notes](Read_me.txt) for scope and the ROM 03 hardware reference.

The guest runs 2,840 timing trials. Each of five CPU modes contributes
one check, with all 255 tested opcode results preserved. STP is omitted.
An opcode may be exercised with several cycle penalties. The first
mismatch for each opcode has bit 7 set in the corresponding result byte
at $4000–$44FF. The guest error counter can exceed the number of marked
opcodes. The archived event includes all five result pages in hex.
The runner advances intermediate error prompts and checks that the final
guest verdict and total agree with the result pages. This measures
instruction timing independently of CPU functional correctness.

The [STARTUP](src/STARTUP.txt) and [CPUCYCLES](src/CPUCYCLES.txt)
listings were exported using CiderPress II. The supplied
[CPUCYCLES.S](src/CPUCYCLES.S) assembles to 1,811 bytes. The disk's
1,816-byte binary includes an extra five bytes immediately before the
HPOS sanity test, equivalent to `BIT $03CF` and `BPL .+18`. The optional
verifier restores these instructions in a temporary source copy, checks
that the reassembled binary matches the disk byte for byte and verifies
both BASIC listings. Run with CiderPress II and DASM on PATH or specify
absolute executable paths.

```sh
python3 tests/accuracy/arekkusu/cputest/verify.py
```
