FloatBus_260630

This 140k ProDOS disk image contains tests written to verify Apple II hardware behavior, resolve documentation ambiguities, and improve MAME emulation.



The disk uses Prodos 2.4.3 and FP BASIC, so should run on any Apple from the ][+ to the IIgs.  All tests were written by verifying against hardware behavior on:
* Apple IIgs ROM3, Zip GSX
* Apple //e Enhanced
* Apple //c (PAL), thanks to Colin Leroy-Mira

This disk is a self-driving suite that iterates through every relevant video mode, and:
* draws a test pattern designed to highlight the memory layout of that mode
* reads the entire NTSC/PAL video scan-out via floating bus
* spot-checks a handful of pixels in locations prone to off-by-one errors
* compresses the snapshot and saves it to disk for offline inspection

The snapshots can be converted to GIF on a modern machine. Mac (fat, unsigned) snap2gif tool and (posix-y) source is included.

This allows visualization and debugging of the HBL/VBL memory layout, as described by Bob Bishop and Jim Sather.

(updated 260630 to remove CFFF Sanity test, after MAME PR#15619)
