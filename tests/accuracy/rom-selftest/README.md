# Built-in ROM diagnostics

Run `python3 tests/run.py rom-selftest` or select one profile with
`--platform 3`, `--platform 5` or `--platform 6`. No disk is required.
Each machine boots a fresh offscreen emulator. The IIgs RAM sweep can
take more than a minute.

The collector pauses, issues a warm reset and stops immediately after the
firmware reads the Apple keys. It selects the diagnostic by advancing PC
over the conditional branches after checking the ROM bytes at that address.

| Profile | Branch | Resume |
| --- | --- | --- |
| IIe Enhanced | $00C2BE | $00C2C0 |
| IIgs ROM 01 | $FF8545 | $FF8549 |
| IIgs ROM 03 | $FF7F9F | $FF7FA3 |

The firmware then runs uninterrupted. This bypasses physical keyboard and
game-port detection. No ROM bytes or diagnostic outcomes are patched.

Each machine contributes one check. The IIe reports `System OK`, and the
IIgs reports `System Good`. A recognized diagnostic error, including a
IIgs `System Bad` code, is a failure. Unknown output and incomplete tests
remain unresolved. Retain the result screenshot for manual inspection.
