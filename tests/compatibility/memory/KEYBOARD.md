# Guest keyboard diagnostics

Run the private tests with the original dealer and IIgs diagnostic disks
described in [the diagnostic notes](NOTES.md). Select one guest profile
with `--platform 1` (Plus), `5` (ROM 01) or `6` (ROM 03).

```sh
python3 tests/compatibility/run.py plus-keyboard
python3 tests/compatibility/run.py gs-keyboard
```

Both collectors use keyboard events through the debug client. They exercise
the guest-visible effects of US layout scancodes in the emulator. Neither
requires mouse input or changes the diagnostic programs.

The II Plus program displays 86 character targets on text page two. A
recognized character disappears or briefly shows the cursor at its former
position. The runner checks each transition and records the scancode,
modifier mask and byte values. Its three groups cover 59 printable symbols,
23 control characters and Escape, Return and the horizontal arrows.
The initial Space starts the test and does not contribute a score.

The IIgs ADB program draws an unlabeled US key diagram on high-resolution
graphics page one. The first check records whether the program reaches
the chart or reports an ADB failure. On a reported failure, the remaining
checks are skipped. Five row checks cover 56 distinct keys. A key must be
unhighlighted before its event and highlighted afterward. The runner
records the before and after bytes at a fixed interior point of each key.
The separate Control-A check observes the program advance to the Open Apple
prompt. Stop there, since the standalone Apple-key events did not advance
that prompt in a ROM 01 probe. The remaining modifier sequence and
separate keypad, IIe keyboard, language, mouse and paddle tests remain
outside this runner. Scores cover the observed transitions only. The
diagnostic screens do not provide an overall keyboard verdict.
