# Ian Brumby’s IWMTest 1.0

Run the IIgs ROM 01 disk-controller checks from the repository root with a
native build, a graphical session and the included 140 KB ProDOS test disk.

```sh
python3 tests/run.py iwmtest --failures-only
```

The runner prints all 67 checks without the filter. Exit 1 means at least
one measurement failed, while 2 indicates incomplete execution. The
2026-12-21 migration check reproduced every reading from 20261218-01.
61 passed and six failed. Status 08 checks 3–6 measure motor-off timing.
Status 0D and 0F each have one setup-dependent SWIM failure.

Each live run saves [PNG evidence](../../README.md#screenshot-evidence)
of the initial setup, both media change prompts and the final result
screen. The 67 verdicts still come from memory and text screen checks.

## Reference disk

Ian Brumby gave permission to include [iwmtest.po](disks/iwmtest.po)
in GSSquared for automated regression testing. This original 140 KB ProDOS
image contains IWMTEST.SYSTEM and its assembly source. The runner verifies
the following SHA-256 and mounts only a disposable copy.

```text
cf267c706502d8957ec7ec2b8ee6bcc242ab19582be1bc6633cfe455f2d57789
```

Extracted files under `src/` stay local. For
source inspection, run the following in this package directory with
CiderPress II available. The runner itself needs no extraction tools.

```sh
mkdir -p src
(cd src && cp2 extract ../disks/iwmtest.po IWMTEST.ASM IWMTEST.MAC IWMTEST.SYSTEM)
```

## Reproducing the machine setup

Use fresh disposable copies. Boot the test in S6D1 **writable**. Mount a
write-protected blank 3.5-inch WOZ in S5D1 and a writable blank in S5D2.
The [collector](run.py) uses the bundled ProDOS blank and sets the WOZ2
INFO protection flag, recalculates the CRC and makes the protected copy
read-only. Any equivalent blank works. Leave S5D2 mounted throughout.

1. Wait for the protected disk prompt and press Space.
2. Eject S5D1 when asked. At the insertion prompt mount a fresh writable
   blank in S5D1 and press Space again.
3. Wait for the results screen. Compare the displayed marks to the bytes
   in main memory and the limits embedded in the running test.

On ROM 01 the early SWIM checks can see the 5.25-inch write-protect line
before the program selects 3.5-inch routing. Making the boot copy read-only
changed Status 05 and 07 from $00 to $80 in both migration trials.
The two resulting 59/67 runs are setup experiments. Keep them separate
from the writable-boot baseline. The original media is never mounted.

## Evidence and scoring

The [manifest](manifest.json) assigns IDs by group and one-based column.
The result array at $337B holds 20 groups of nine bytes. Two pointer tables
follow it. ValidTbl, ExpectedLowTbl and ExpectedHighTbl start at $3597,
$364B and $36FF. The collector checks the entry bytes, initial zero array
and table fingerprint. The [decoder](iwm.py) checks the screen positions
for all 180 slots, including blanks. High-bit-stripped ticks appear as D or
E and crosses as X or control-X. A disagreement invalidates the capture.
The common scorer applies the inclusive bounds to the 67 active slots.

The [offline fixture](fixtures/) contains the screen, bytes and tables
from 20261218-01. Run the decoder tests without media or GSSquared.

```sh
python3 -m unittest discover -s tests/accuracy/iwmtest -v
```

## History

The [inventory](../../../Specs/TestInventory.md#iwmtest-migration-fixture)
summarizes seven original runs. The [importer](import_history.py) checks
every result against the screen and original CSV, preserves the original
build notes and file hashes, and assigns deterministic run IDs. Unknown
times and build details remain null. To verify a local archive, run

```sh
python3 tests/accuracy/iwmtest/import_history.py ../gssquared-research/IWMTest
```

Add `--write` to import missing records into `../gssquared-testresults`.
Existing records are checked and never overwritten. To rescore the last
historical capture from the results repository alone, run

```sh
python3 tests/run.py --replay f58c6cca-4290-5e41-b6d9-c4573db1e8b6 --failures-only
```
