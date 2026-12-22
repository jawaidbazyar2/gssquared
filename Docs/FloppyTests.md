# Floppy regression tests

Run `cmake --build build --parallel` and `ctest --test-dir build -R 'wozflux|woznib' --output-on-failure` first.
[The NIB test](../apps/wozutil/nib_test.cpp) checks all quarter-track positions
and verifies that writable and embedded nibble images keep their original maps.
[The synthetic test](../apps/wozutil/flux_test.cpp) exercises WOZ 1, 2 and 2.1 loading,
flux decoding, mixed-track seeks, write protection and writeback. It checks 16, 28
and 32 ticks on both NTSC and PAL, comparing one second of individual polls with
a single advance. It also writes an eight-bit pattern at four CPU cycles per bit
and reads back across the track boundary.

## Timing under test

For [#267](https://github.com/jawaidbazyar2/gssquared/issues/267), one recorded
cell lasts `Optimal Bit Timing × 125 ns`. Use the base video rate to convert elapsed
cycles, carrying fractional position across polls. The elapsed clock is still
the CPU for 5.25-inch drives and video for 3.5-inch drives. This preserves
5.25-inch accelerator behavior. See [WOZ 2.1](woz21flux.md) for flux timing.

Disk II and synchronous IWM writes shift every four CPU cycles. Applying the
playback clock to the write shifter lost bits at 32-cycle byte boundaries.
Copy II Plus failed formatting at track 0. A 300 RPM blank has room for
`round(base_rate / 20)` synchronous cells per revolution, or 51,024 on NTSC.
Keep existing track lengths and inherit neighboring lengths on blank half-tracks.
A WOZ stores one nominal timing for the disk. A newly written 51,024-cell track
played at 32 ticks takes 204.096 ms, even though its synchronous write takes
about 200 ms. Test the write-speed graph and recorded playback separately.

## Real media

The private suite lives in `~/src/gs2_floppy_test_suite`. Open `index.html` for
the run history and `history/20261216-flux/index.html` for the original survey.
`manifest.json` records titles, original paths, expected screens and SHA-256.
Keep masters read-only. Use one working directory per launch, including a fresh
destination for every destructive test. Preserve the saved images with the run.

On a Mac with the Release Ninja build, run the following from the repo root.
The suite uses the Python client in this checkout and the local CiderPress II
installation. Override `GS2_REPO` and `CP2` if necessary.

```sh
suite="$HOME/src/gs2_floppy_test_suite"
(cd build && python3 "$suite/instrument.py")
cd "$suite"
python3 check.py
python3 boots.py $(seq -w 01 45)
python3 boots.py alienmind tomahawk
python3 boots.py f15 f15woz galactic rescue
python3 follow.py
python3 protection.py
python3 iwm.py
python3 bench.py
python3 lab.py lock 3 61 speed < speed
python3 bit.py
python3 copyplus.py block
python3 copyplus.py iwmblock
python3 copyplus.py files
python3 report.py
```

The lab relinks a separate `GS2FloppyLab` with screenshots directed to the run
directory and explicit writeback on the selected destination's debug unmount.
For new runs use the stock debugger on scratch copies. Check that
`c.unmount(slot, unit, save=True)` returns `MEDIA_OK` before remounting.
Use `c.disk_save(slot, unit)` to save without ejecting. Ordinary unmount
discards edits and QUIT bypasses the save prompt.
For manual tests use the UI to save before ejecting. Always remount saved
outputs before verification. The client uses zero-based drive units.

## Acceptance checks

| Exercise | Procedure and expected evidence |
| --- | --- |
| Cold boots | Run the 45 WOZ images on an unenhanced IIe. Capture at 8 and 24 seconds, extending to 48 seconds for active drives or delayed demos. Compare the actual screen to the manifest. |
| IIgs 3.5-inch boots | Boot Alien Mind IIgs Disk 1 and Tomahawk IIgs separately from S5D1. Allow 90 seconds each. Capture at 8, 24, 48, 65, 78 and 90 seconds and check for a title or start screen. |
| NIB compatibility | On an enhanced IIe, allow 48 seconds for both F-15 Strike Eagle images to reach mission selection. Check Galactic Wars and Rescue Raiders for their title screens. See [NIB mapping](Storage.md) for the half-track convention. |
| Secondary disks | Boot 05 and 28 with BRUN BOOT13 from 06 and 29. Expect the DOS 3.2 prompt. Swap 20→21 and 43→44 for Wings of Fury's Select Rank. Swap 23→24 for Border Zone, choose chapter 1 and expect Your Compartment. |
| Protection | [Beach-Head II](Iss225_BeachHeadII.md) reaches $4635 and the title. The flux ProDOS User’s Disk reaches $08FC, matches all 15,360 extracted PRODOS bytes at $2000 and displays the menu. |
| Locksmith 6.0 Rev A | On an enhanced IIe select B, input 1, output 2, tracks $00–$22 step 1. Answer N to sync and length preservation. At the insert prompt replace Locksmith with the DOS 3.3 System Master WOZ (29) and mount a new blank WOZ in drive 2. Require all 35 tracks and 280 decoded blocks identical. Track gaps and container bytes can differ. |
| Speed | Select S, 300 RPM, output 2, fresh blank WOZ, fine scale, three samples per line. Check the marker against the center line on two captures. This destroys data. |
| Copy II Plus 8.4 | Boot ProDOS 2.4.3 in S6D1. On both enhanced IIe and IIgs, format a fresh 5.25-inch WOZ in S6D2 as ProDOS, select Copy → Disk from S6D1 to S6D2, save, remount and Verify → Disk. Expect zero errors and an independent 280-block match. |
| IIgs 800K | Boot the same S6D1 disk. Format a blank 819,200-byte PO as ProDOS in S5D1. Copy → Files, select all 17 files including PRODOS, then G. Save and compare every extracted filename and byte with the source. |
| Other formats | Benchmark DSK, DO, PO and NIB on the enhanced IIe. Sample motor state every 100 ms. Record the first on→off transition in CPU cycles, peak track, and the screen near 24 million cycles. An early stop alone cannot establish boot success. |

Run `python3 check.py history/<run>` on each saved copy. CiderPress II reads
all 280 blocks from WOZ, or extracts files for the 800K comparison. Retain the
validation JSON. Record visual observations by run name in `observations.json`
and regenerate the report. A clean emulator exit alone does not establish a pass.
