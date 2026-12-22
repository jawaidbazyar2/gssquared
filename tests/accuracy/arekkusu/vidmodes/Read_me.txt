VidModes_260421

This 140k ProDOS disk image contains tests written to verify Apple II hardware behavior, resolve documentation ambiguities, and improve MAME emulation.



The disk uses Prodos 2.4.3 and FP BASIC, so should run on any Apple from the ][+ to the IIgs.  All tests were written by verifying against hardware behavior on:
* Apple IIgs ROM3, Zip GSX
* Apple //e Enhanced
* Apple //c (PAL), thanks to Colin Leroy-Mira
* Apple ][+, thanks to Will Scullin

Most tests run for a few seconds and then return to the BASIC prompt.  Tests which don't can be quit via the ESC key.  You may then RUN STARTUP, BYE, or reboot.

It's normal for the screen to flicker or the speaker to click while running tests.

Be warned: most tests touch the annunciators; if you have your model train set plugged into the gameio port, expect the lights to flash.  A lot.



Brief for each test:

(1) SWITCHES
Informative.  Reads all softswitches from C000 to C08F: displays the current value, and indicates (via a second INVERSE value) if the switch reads the floating bus.  Should be deterministic on a ][+, but later Apples have a few softswitches which change dynamically (C019, C02E, etc), these will be FLASHING.

(2) VIDMODES
Informative.  Cycle-counted mode-switching torture test showing all video softswitch latencies and glitches on one dashboard.  Each graphics mode contains an appropriate "rainbow gradient", and PAGE2 inverts PAGE1.

(3) VIDSYNC
Interactive.  A subset of VIDMODES, to compare beam sync method alignment and glitches.  Can sync via vaporlock, VBL, VBLIRQ, SCBIRQ, or position counters.  Both NTSC and PAL displays are supported (and the IIgs can dynamically toggle.)

(4) FLASHHZ
Interactive.  Displays a (possibly seizure-inducing) pattern of columns blinking at decreasing rates, to verify the speed of FLASHING text.  The (D) key delays the blinking by one frame, to manually align the phase of column G (or column F on the ][+).  Both NTSC and PAL displays are supported (and the IIgs can dynamically toggle.)

(5) LANGSEL
Informative.  Displays all text characters, and alternates (MouseText, or katakana, or other languages.)  On the IIgs, the language can be cycled, and all languages are shown side-by-side at the bottom.  Both NTSC and PAL displays are supported (and the IIgs can dynamically toggle.)

(6) BEAMPOS
Pass/fail.  Analytically validates the C02E/2F counters, paying particular attention to the off-by-one edge cases. It checks the VERTCNT wrapping sequence in active and border locations, in 60 and 50Hz timings. Then it checks the HORIZCNT wrapping sequence cycle-by-cycle. Then it carefully measures the relative timing alignment between the position counters, VBL, VBLIRQ, SCBIRQ, and floating bus readback. It also looks at 8/16-bit differences reading the counters.

These tests require a IIgs:

(A) IRQTEST
Pass/fail.  A suite verifying many aspects of VGC and MegaII interrupts.  Other IRQ sources are not tested.  Yet.

(B) HANGVGC
Interactive.  Reproduces a programmer error that should hang the system with an unresponsive infinite IRQ loop (you will need to reboot.)

(C) HANGMG2
Interactive.  Reproduces a programmer error that should hang the system with a ProDOS [RESTART SYSTEM] error screen (you will need to reboot.)



(!) CALIBRATE submenu:

These each isolate one sync method, toggling the border color on IIgs, else HGR PAGE2.  Unlike VIDSYNC they do not compensate for any machine- or softswitch-specific delay; they provide base data to understand the alignment of each timing signal.

(1) VPR             sync via Lancaster-style vaporlock reading the UNUSED8
(2) HGR             sync via Elliot-style vaporlock reading HGR line 191
(3) VBL             sync via VBL
(4) IRQ             sync via VLBIRQ (on //c or IIgs)

These tests require a IIgs:

(A) GSSHR           sync via super hi-res vaporlock
(B) GSHGR           sync via Elliot-style vaporlock reading HGR line 191
(C) GSVBL           sync via VBL
(D) GSIRQ           sync via VLBIRQ
(E) GSPOS           sync via position counters
(F) GSSCB           sync via SCBIRQ
(G) GS16BIT         sync via Elliot-style vaporlock, but use 16-bit softswitch reads



(@) EXAMPLES submenu:

A collection of classic and more recent beam-racing and floating bus tests.  These have each been modified to improve compatibility (NTSC/PAL support, VBL differences, disabling Zip Chip, etc) and to make them runnable in sequence from a menu.

(1) BISHOP.SPLIT    text / GR vapor split
(2) SATHER.SPLIT    GR / HGR unsynchronized split
(3) SATHER.UNDER    text / GR underlines via HBL, ][+ only
(4) SATHER.WINDOW   text / GR beam-racing via VBL
(5) MMPHOS.RAINBOW  GR / HGR vapor split
(6) QKUMBA.JSRC050  executes graphics softswitches
(7) QKUMBA.JSRC000  executes keypress
(8) ELLIOT.KILLER   HGR vapor composite color-killer
(9) ELLIOT.WINDOW   text / GR vapor beam-racing
