# 6502IRQ

Use `python3 tests/compatibility/run.py 6502irq` with the sibling
`apple2validation/Test_6502IRQ/mbtest140.po` disk or its digest-named copy
in `--media-dir`. Neither the disk nor its executables are redistributed.

The source and hardware references are in
`apple2validation` revision `881399784053c0d4b992f79690fe011109f552b6`,
under `Test_6502IRQ`. The 140K and 800K disk variants differ. CiderPress II
extraction from the 140K disk produced the same MBTEST and GSTEST binaries
as the local development copies. The runner verifies the disk digest and
the loaded binary before execution.

After ProDOS boots from slot 6, the collector resets, loads MBTEST on
the enhanced IIe (slot 4 Mockingboard) or GSTEST on the IIgs (VBL), then
runs 800G from the monitor. At the final JMP to the monitor it reads
the two-byte count at the end of the binary and preserves the text screen.
The documented hardware result is one interrupt and a single 0001.
A different count fails. Missing completion remains unresolved.
