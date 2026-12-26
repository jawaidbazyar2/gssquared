# Storage across resets

Run `python3 tests/run.py storage-endurance`. The enhanced IIe boots
MemState in slot 6 and uses the guest slot 7 driver on an initially empty
1 MiB image. Four rounds in one emulator session each contribute three checks.

1. Write distinct 512-byte patterns to blocks 0, 37, 255, 256, 1023 and 2047.
   Eject and compare the whole image, including untouched blocks.
2. Clear page 1, cold-reset and verify the startup menu and machine ID.
3. Remount, clear the read buffer for each block and verify all six patterns.

The round and block numbers are part of the pattern. Replaying old data or
aliasing two addresses cannot satisfy readback. Each session has a 420-second
limit. Use `--repeat N` for independent sessions with new disks.
