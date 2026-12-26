MemState_260731

This 140k ProDOS disk image contains tests written to verify Apple II hardware behavior, resolve documentation ambiguities, and improve MAME emulation.



The disk uses Prodos 2.4.3 and FP BASIC, so should run on any Apple from the ][+ to the IIgs.  All tests were written by verifying against hardware behavior on:
* Apple IIgs ROM3 with a Grappler+, ZipGSX 15 MHz/64k, and Xdrive
* Apple IIgs ROM1 with a Booti (thanks to Colin Leroy-Mira)
* Apple //e Enhanced with a Buffered Grappler+, Apple Mouse, and Disk ][
* Apple ][+ with various cards (thanks to retro-mike)

Tests run for a few seconds and then return to the BASIC prompt.  You may then RUN STARTUP, BYE, or reboot.

It's normal for the screen to flicker or the speaker to click while running tests.



Brief for each test:

(1) SWITCHES
Informative.  Reads all softswitches from C000 to C08F: displays the current value, and indicates (via a second INVERSE value) if the switch reads the floating bus.  Should be deterministic on a ][+, but later Apples have a few softswitches which change dynamically (C019, C02E, etc), these will be FLASHING.

(2) MEMSTATE
Pass/fail.  Verifies all legacy memory banking behavior:
* C08x ][+ Language Card
* C00x //e aux memory, 80STORE precedence
* C02x //c ROMBANK
And additional interactions on the IIgs:
* bank 00/01 E0/E1 independent LCs
* ROM 1/3 ROMBANK behavior
* C068 bit mirroring, LC writability
* C029 bank LSB latching

(3) CLRROM
Informative.  Looks at the CFxx expansion disable behavior, and
* identifies the lowest address where a card disables C800
* shows if the bytes returned by those final reads are floating bus, or not
...for all slots, internal firmware, and aux ROMBANK, where possible.
This shows card-specific behavior.

(4) SLOTROM
Informative.  Shows the CSxx ROM plus the expansion ROM after IOSEL and after CFFF disable.
...for all slots, internal firmware (INTCX, not INTC3), and aux ROMBANK, where possible.
...and on the IIgs, forces C02D all-internal on the left, and all-slots on the right.
This shows the full truth-table of how the slot/internal ROM (or floating bus) is visible, with each combination of interacting softswitch state and IOSEL assertion.

(5) INTC8ROM
Informative.  Shows a matrix of bus fights
* by asserting IOSEL on a pair of slots without a CFFF disable in between
...for all combinations of slots, and internal firmware (INTC3-only, then INTCX-only)
...and on the IIgs, forces C02D all-internal on the left, and all-slots on the right.
This shows the simple case of one card's firmware replacing an empty slot, and the INTC8ROM behavior where slot 3 internal firmware overrides any slot (empty or not.)  But when two cards collide, the bus fight winner is undefined.

These tests require a IIgs:

(A) MUSTBE0
Pass/fail.  Verifies all softswitches with bits documented as "must be zero" (only some are forced to zero; some are forced to one, and some are not forced.)

(B) SHADOW
Pass/fail.  Verifies all memory shadowing behavior:
* each shadow-able region read/write (ROM1/3 TEXT2 behavior)
* C036 all banks interaction
* C029 bank LSB latching, linearization
 
(C) BANKMAP
Pass/fail.  Visualizes the power-on memory detection results, by drawing a grid of the first byte of each bank. (On my 37-year old PCB, the bank register via the floating bus is noisy, so each byte is read 100 times to report the noise %.) The results are compared to pass/fail expectations, computed by the test according to the detected memory amount and motherboard ROM version.  This test must be run after booting ProDOS, not via GS/OS.
