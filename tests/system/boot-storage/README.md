# Boot, storage and reset

Run `python3 tests/run.py boot-storage --repeat 3` from the repository root.
Each IIe Enhanced attempt has a 180-second timeout.

1. Boot a working copy of the original MemState disk in slot 6 and check
   the ProDOS menu and machine ID. Capture the initial screen.
2. Use the guest slot 7 driver to write a pattern to block 37 on a fresh
   1 MiB scratch image. Eject it and check the entire file on the host,
   including the untouched blocks.
3. Remount the image, clear the guest buffer and verify a guest read of
   the same block. Driver status and data hashes help diagnose failures.
4. Clear the screen before cold reset. Require the menu to reappear and
   capture the result.

The workload checks persistence across remounts within one emulator
session. Each repetition starts a new session with a new scratch disk.
