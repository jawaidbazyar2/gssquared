# Debugger and device regression coverage

Run `python3 tests/run.py debug` to exercise the debug suite, or use any
single ID below. The framework starts fresh processes, saves PNG evidence
and sends QUIT. These checks cover the protocol, configured cards and guest
programs. They do not establish hardware alignment.

| ID | Cases | Scope |
| --- | --- | --- |
| debug-smoke | IIe, ROM 01 | Handshake, platform and ping |
| debug-breakpoints | IIe, ROM 01/03 | Pause, raster, execution, stepping, trace, reset and 256-entry capacity |
| debug-inspect | IIe, ROM 01/03 | Registers, memory search, 40/80 columns, temporary floppy mount, mouse packet bounds |
| debug-loadmem | IIe, ROM 01/03 | File loads, memory domains and failures |
| debug-ensoniq | ROM 01/03 | DOC RAM and state packet |
| debug-layouts | ROM 01/03 | 10 keyboard layouts with 12 plain and 12 shifted keys each. Compare latch values and glyphs with the character ROM separately. Requires Pillow and a US host input source. |
| debug-applemouse | IIe | Slot 4 AppleMouse III state, injected motion and Applesoft IN#4 readback |
| debug-thunderclock | IIe | Slot 5 ThunderClock signature, time read/set and IRQ alias behavior |
| debug-bazfast | ROM 01/03 | Original multi-bank bus exercise, including negative requests and shared eject, on generated disks |

The breakpoint, layout, AppleMouse, ThunderClock and BazFast packages pin
the existing [examples](../../../clients/python/examples/) by SHA-256 and run
their helpers on the framework connection. Review changed expectations before
updating hashes. BazFast reports one composite verdict because its later steps
depend on earlier state. A failed assertion records its source line.

## Open findings and limits

- Python's Ensoniq ID 22 and mouse ID 17 returned unknown device in the initial
  runs. Direct requests with the [C++ enum](../../../src/Device_ID.hpp) IDs
  21 and 16 succeeded. These checks remain independent. Review the pinned
  numeric probes if the enum changes.
- The speaker test executes a known LDA $C030 in guest RAM and sets
  a second execution breakpoint after the read to detect missed I/O stops.
  The optional mouse desktop and gallery workflows need their specific screens.
- The private `thunderclock` suite exercises the DOS and ProDOS disks.
  Slot-level checks require neither disk.
- A passing layout comparison verifies the displayed glyphs against the
  installed ROM. It cannot verify that ROM against a physical keyboard.
- Private ADB and IWM probes run through the [compatibility runner](../../compatibility/devices/README.md).

The private [mb-audit runner](../../compatibility/devices/README.md)
uses one slot 4 Mockingboard on the enhanced IIe. Its single guest verdict
covers quick diagnostics and the prompted warm reset. Manual tones are
unscored.
