# LOADMEM protocol regression

Run `python3 tests/run.py debug-loadmem` on the enhanced IIe and IIgs
ROM 01 and 03. Each session pauses a fresh emulator, loads generated
files from its temporary workspace and records a final screenshot.
No disk image is required.

Based on [test_load_mem.py](../../../clients/python/examples/test_load_mem.py).
The payload changes across 256-byte boundaries to expose offset errors.
Positive cases check the returned byte count and readback. Negative cases
check exact [LOADMEM](../../../Docs/DebugProtocol.md) error codes.
The IIe must reject MEGAII and Ensoniq transfers. Both IIgs models must
support them. These checks exercise debugger behavior.

Run the offline fixtures with
`python3 -B -m unittest discover -s tests/system/debug-loadmem`.
