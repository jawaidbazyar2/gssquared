# Apple //c

Initial target is the 128K Apple //c with ROM 4 (`$FBBF = $04`). The baseline for comparison is the Enhanced //e.

## Same as the Enhanced //e

- 65C02 CPU and `NClockII` timing.
- 64K main RAM, 64K auxiliary RAM, language-card banking and 80STORE.
- Video scanner, 40/80-column text, graphics and double hi-res.
- Keyboard and speaker emulation.

## Different from the Enhanced //e

- **System configuration** — One SystemSelect tile. All peripherals are built in. Show fixed firmware assignments in EditSystem and allow changes to media, serial connections and optional expansion RAM.
  - Slots 1 and 2 — Printer and modem. Reuse the two 6551 ACIAs and host connections. Omit SSC card ROMs and DIP switches.
  - Slot 3 — 80-column firmware.
  - Slot 4 — Memory expansion firmware. Reuse the Apple memory expansion card registers and RAM if installed.
  - Slot 5 — SmartPort firmware.
  - Slot 6 — Internal and optional external 5.25-inch drives.
  - Slot 7 — Mouse firmware. ROM 255 and 0 placed it in slot 4.
- **MMU** — Select //e or //c behavior when constructing `MMU_IIe2`.
  - The 32K ROM has two 16K banks. `$C028` toggles the ROM visible at `$C100–$FFFF`, respecting language-card RAM overlays.
  - Always use internal firmware. Omit INTCXROM, SLOTC3ROM and slot-based `$C800` ROM selection.
  - Leave `$C015` and `$C017` to the //c IOU.
- **Input** — No cassette or annunciators. `$C060` reads the physical 40/80-column switch. Only two paddle inputs remain. Limit the paddle trigger to `$C070`.
- **Disk controller** — One IWM at `$C0E0–$C0EF` serves both slots 5 and 6. Reuse the IWM and 5.25-inch drives. Omit the IIgs `$C031` disk register and direct-drive 3.5-inch interface.

## New emulation

- **IOU mouse and vertical blank interrupts** — The main 65C02 runs the mouse firmware. Feed it movement events paced in emulated time.
  - `$C015` and `$C017` report X and Y interrupts. `$C048` clears both.
  - `$C019` reports a latched VBL interrupt in place of the //e live VBL signal.
  - IOUDIS controls whether `$C058–$C05F` access interrupt controls or expose double hi-res switching at `$C05E–$C05F`. Implement `$C07E–$C07F` control and status.
  - `$C063` reads the active-low mouse button. `$C066–$C067` read X and Y direction.
- **External SmartPort bus** — Implement IWM phase-line signaling, handshakes, packet encoding, checksums and device discovery.
  - Share block I/O between an intelligent UniDisk 3.5 and a SmartPort hard disk. Model removable media and write protection.
  - Full UniDisk hardware emulation would require its ROM and a separately scheduled drive CPU. Defer that work and the //c Plus.

## References

- [Apple IIc Reference Manual, Volume 2, Appendix F — Apple II Series Differences](http://www.applelogic.org/files/IICREFV2.pdf)
- [Apple IIc Technical Notes #1, #5 and #7 — mouse, memory expansion and ROM revisions](https://mirrors.apple2.org.za/Apple%20II%20Documentation%20Project/Computers/Apple%20II/Apple%20IIc/Documentation/Apple%20IIc%20Technical%20Notes.pdf)
