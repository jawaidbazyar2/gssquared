# Private compatibility captures

From the repository root, use the normal desktop build and run

```sh
python3 tests/compatibility/run.py --list
python3 tests/compatibility/run.py woz-01
python3 tests/compatibility/run.py textfunk --platform 5
python3 tests/compatibility/run.py crazy-cycles crazy-cycles-2 xmas-demo
python3 tests/compatibility/run.py truegs --media-dir DIR
python3 tests/compatibility/run.py 6502irq
python3 tests/compatibility/run.py woz-boots
python3 tests/run.py --dashboard
```

The [6502IRQ test](IRQ.md) scores the interrupt count using a guest binary.
The 45 WOZ boots and timed demos collect screenshots for manual review.

The opt-in entry point creates temporary packages for the standard runner.
It uses the same archive, timeouts, screenshot storage and repeat support.
The main runner's `--all` remains usable without private media. To replay
a private record use this entry point with `--replay`.

The [catalog](catalog.json) pins the 45 numbered WOZ images under
`../gs2_floppy_test_suite/media/01.woz` through `45.woz` and lists the sibling paths,
profiles and slots for Textfunk, both Crazy Cycles demos, the FTA XMAS Demo
and truegs. When a file is absent, supply
`--media-dir DIR` containing files named by their SHA-256 hashes.
Only disposable read-only copies reach the emulator. Keep the originals
and captured evidence private.

The stock emulator boots WOZ images on the IIe in slot 6 and Textfunk on
the IIgs ROM 01 and 03 in slot 5. Each timed session records screenshots after
approximately 8, 24 and 48 seconds from debug connection, including
the final automatic result image. The WOZ sweep takes at least 36 minutes.
Timing depends on host load. The local Evidence view shows the private
suite's review notes for each image. Some milestones refer to additional
interaction or disk swaps beyond this initial boot. A capture is unscored,
even if the guest hangs at a blank screen.

## Additional packages

| Selection | Details |
| --- | --- |
| `--tag floppy` | [Disk swaps, protection, Disk II timing and IIgs IWM boots](floppy/NOTES.md) |
| `--tag memory`, `--tag diagnostics` | [Apple diagnostics, Audit, truegs and MMUProbe](memory/NOTES.md) |
| `p8host` | [ProDOS host access, faults and GS/OS transitions](host/README.md) |
| `--tag adb`, `--tag iwm`, `mb-audit` | [Peripheral probes](devices/README.md) |
| `disk-save`, `disk-save-35` | [Floppy writeback and remount](floppy/NOTES.md) |
| `plus-keyboard`, `gs-keyboard` | [Guest keyboard diagnostics](memory/KEYBOARD.md) |
| `issue125` | [Finder polling after BASIC](../system/issue125/README.md) with and without the ReadOnly extension |
| `thunderclock` | DOS utility test in slot 5 and ProDOS MACHID bit and clock vector |

The stock Finder volume tests the ADB SendInfo fix in `c5249da6` with WakeUp
and ReadOnly enabled. Both it and the ReadOnly-disabled control must return
to normal disk activity after BYE. Each run archives
the elapsed samples, cumulative IWM access counts and desktop indicators.

## Compare with the earlier private floppy survey

With Pillow installed, generate a local four-column comparison of the
latest attempt for each disk against the latest matching successful lab
process in the private survey. A recorded lab exit alone says nothing
about the screen. Matching requires the same disk digest, platform and
exact native RGB pixels at one of the three captures.

```sh
python3 tests/compatibility/compare_boots.py --html build/woz-review.html > build/woz-review.json
```

The report links directly to private files. Keep both outputs local.
Differences can arise from startup timing or animation. Missing inputs,
incomplete attempts and changed images are separate categories. No
comparison modifies a verdict or writes into the results archive.
