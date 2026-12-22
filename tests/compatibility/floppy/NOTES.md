# Private floppy follow-ups

Run from the repository root with a stock desktop build. Keep the media and
screenshots private. The [runner](../run.py) looks for the sibling
`gs2_floppy_test_suite/media` directory and also accepts `--media-dir DIR`
with files named by SHA-256. Its generated packages pin the numbered disks
from [the boot catalog](../catalog.json) and the extra disks from
[media.json](media.json). Every attempt uses new read-only copies.

```sh
python3 tests/compatibility/run.py --list --tag floppy
python3 tests/compatibility/run.py floppy-protection
python3 tests/compatibility/run.py floppy-swaps
python3 tests/compatibility/run.py floppy-formats
python3 tests/compatibility/run.py floppy-bench
python3 tests/compatibility/run.py floppy-iwm
python3 -B -m unittest discover -s tests/compatibility/floppy
```

The 29 follow-ups are separate from the 45-image cold boot sweep.
Use IDs such as `boot13-05`, `bench-lock` or `iwm-45` for a single case.

## Scored evidence

The [acceptance procedures](../../../Docs/FloppyTests.md) define seven
checks. The private lab's protection.py and follow.py supply the original
breakpoints, disk pairs and interaction sequence.

- `flux-prodos` distinguishes $08FC from $093F on the unenhanced IIe.
  At $08FC it hashes $2000–$5BFF and compares with the digest of the
  15,360-byte PRODOS extracted in the 20261216 flux survey. It also looks
  for the ProDOS User's Disk menu. The failure branch leaves the payload
  and menu checks unresolved.
- `beach-head-ii` scores the enhanced IIe track 18 branch at $4635 versus
  $48A9. The archive also records ten latch bytes, a count and a later
  screenshot. The branch check alone cannot establish gameplay.
- `boot13-05` and `boot13-28` run BRUN BOOT13 from 06 and 29, respectively,
  wait for the slot prompt, swap disks and verify the DOS 3.2 banner
  and prompt. `border-zone` waits for the Side 2 request from 23, inserts
  24, selects chapter 1 and verifies Your Compartment. A missing prompt
  causes a timeout. A failed mount stops the sequence before Return.

## Evidence awaiting interpretation

- `wings-21` and `wings-44` boot 20 and 43 respectively. The original
  survey observed the title sequence at about 26.5 million CPU cycles.
  After Space, wait at least 10.4 million more cycles and for motor-off
  before swapping sides. Inspect **Select Rank** visually. Captures at
  those checkpoints include drive state. A stopped motor can also mean
  a hang. What stable guest marker should identify this graphics screen?
- The NIB and WOZ F-15 boots, Galactic Wars and Rescue Raiders run for
  48 seconds on IIe Enhanced. Alien Mind and Tomahawk run for 90 seconds
  on IIgs ROM 01 in slot 5. The four IWM follow-ups use the same IIgs
  in slot 6 and sample at 15 and 37 seconds, following iwm.py.
  The IWM samples are visual observations only. The review hints come
  from the disk catalog and may describe another machine's boot.
- The twelve bench.py workloads sample Disk II every 100 ms on IIe
  Enhanced through 24 million CPU cycles. Each on→off interval records
  the surrounding cycle counts. The summary records the first observed
  off time, peak sampled track and last cycle. Host load affects sample
  spacing and may obscure a brief transition. Compare like hosts and
  builds before setting any timing thresholds.
- Use `python3 tests/compatibility/run.py disk-save disk-save-35` for
  floppy persistence. The stock debugger mounts a blank scratch PO and
  ProDOS writes block 17. The runner checks discard, save while mounted,
  failure on an unavailable path, retry with save on eject, all bytes of
  the output file and guest readback after remount. The 140 KiB cases
  use S6D2 on IIe and both IIgs ROMs. The 800 KiB cases use S5D1 on IIgs.
  Locksmith and Copy II Plus copy operations still require their own
  destination comparisons.

## Late IIgs milestones

Alien Mind and Tomahawk retain screenshots through 90 seconds and
also capture the result at 210, 240 and 270 million guest cycles.
The collector taps Space after the 210-million-cycle frame to advance
the introduction. Earlier lab frames showed the two menus around 193 and 183 million
cycles respectively. With concurrent guests the elapsed time alone
can leave the capture on credits or a blank loading screen.
