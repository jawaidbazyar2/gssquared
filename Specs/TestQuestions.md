# Test coverage decisions

Use [Testing.md](Testing.md#coverage-roadmap-and-handoff) for the coverage
roadmap and [TestInventory.md](TestInventory.md) for source locations.
This list separates decisions about how to judge results from observed
failures. A new failure never changes an expectation automatically.

## Decisions

- Use the standard debugger on disposable images. Call
  `unmount(slot, unit, save=True)` for save and eject. Use
  `disk_save(slot, unit)` for in-place writes without ejecting. Verify
  persistence with independent file comparison and guest readback.
- Use the [demo gallery](../tests/dashboard/README.md) and exact pixel
  comparisons. Keep elapsed-time frame changes separate from test scores.
- Skip the external serial test in Apple IIgs Diagnostic 3.1. Internal
  and crystal diagnostics remain enabled. ProDOS 2.4.2 is optional.
- Start with keyboard diagnostics. Defer new interactive mouse, paddle,
  color, tape and audio tests.

## Deferred work

- Keep real-machine comparisons in phase 22 until the real IIgs remote
  project is available. Pending references include MMU1 packets, ADB SRQ,
  IWM handshake timing, informational MemState tables and video alignment.
- The original 140 KiB Arekkusu distributions must remain intact. Other
  private media stay local. Generated screenshots and raw diagnostic data
  remain in the separate results archive.
- Keep the previously reviewed public selection until a release baseline
  and publishable evidence are selected. The local dashboard combines the
  latest attempts across builds and hosts.
