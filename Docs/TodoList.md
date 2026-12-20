# GSSquared Todo List

Curated from open items, unchecked boxes, status tables, and known issues across `Docs/*.md`, plus open GitHub issues.

Many older checkboxes in `DevelopLog.md` are historical; this list prefers items that still appear open in feature docs, compatibility notes, or the roadmap. When a doc is clearly stale relative to `Roadmap.md`, the roadmap wins and the stale item is omitted or called out.

GitHub issue list last synced: 2026-07-19. Re-check with `gh issue list --state open`.

---

## Roadmap (release targets)

From [Roadmap.md](Roadmap.md):

### Release 0.10
- [X] Provide flexible AI-drivable binary protocol debugger interface

### Release 1.0
- [X] Fix all known / pending bugs

### Post-1.0
- [X] Refactor Mockingboard to use new fixed-point synth
- [ ] Optimize / cache UI elements

---

## Open GitHub issues

From [jawaidbazyar2/gssquared](https://github.com/jawaidbazyar2/gssquared/issues) (`gh issue list --state open`):

### Bugs
- [X] [#133](https://github.com/jawaidbazyar2/gssquared/issues/133) Unclaimed Sound Interrupt — QFTO (standard Sound Tools) dies to blue-screen after intro sound starts
- [ ] [#125](https://github.com/jawaidbazyar2/gssquared/issues/125) 5.25" drive missing when returning to Finder from GS/OS app; returning via P8 can leave continuous polling
- [X] [#124](https://github.com/jawaidbazyar2/gssquared/issues/124) Floating bus / edge artifacts on Sather Little Text Window demo
- [X] [#117](https://github.com/jawaidbazyar2/gssquared/issues/117) Locksmith 6.0 fails to copy Bilestoad (half/quarter-track read)
- [ ] [#112](https://github.com/jawaidbazyar2/gssquared/issues/112) `$C021` (IIgs): determine correct RESET state (mono bit not cleared by RESET)
- [X] [#101](https://github.com/jawaidbazyar2/gssquared/issues/101) textfunk timing incorrect — white border starts too early (memory access slowdown missing?)

### Enhancements / features
- [ ] [#140](https://github.com/jawaidbazyar2/gssquared/issues/140) International keyboards on GS (e.g. AZERTY)
- [X] [#81](https://github.com/jawaidbazyar2/gssquared/issues/81) Make OA / CA key assignments configurable
- [X] [#77](https://github.com/jawaidbazyar2/gssquared/issues/77) Debugger: render specified display page (`hgr1`, `80text1`, …) into Video pane
- [ ] [#73](https://github.com/jawaidbazyar2/gssquared/issues/73) Disasm: share trace disassembly; M/X width commands; track REP/SEP
- [X] [#69](https://github.com/jawaidbazyar2/gssquared/issues/69) Debugger UI: play/pause/step/step-over buttons; scrollbar click; section panes; monitor scrollback
- [ ] [#51](https://github.com/jawaidbazyar2/gssquared/issues/51) Printer emulation (ImageWriter II → PostScript/PDF / host print)
- [ ] [#49](https://github.com/jawaidbazyar2/gssquared/issues/49) Machine state save / load

---

## Platforms & major hardware

From [Documentation.md](Documentation.md), [AppleIIgs.md](AppleIIgs.md), [AppleIIc.md](AppleIIc.md):

- [ ] Apple IIc / IIc+ platform support
- [ ] Apple II Rev 0 / j-plus (not planned as high priority; still listed as unsupported)
- [ ] IIgs ROM03 (started)
- [X] Finish Ensoniq DOC (marked in-progress / ~half done)
- [ ] Finish / harden Zilog SCC 8530 (modem exists; control signals, reset cleanup, file device, etc. still open in [SCC8530_Serial.md](SCC8530_Serial.md))
- [-] RAMfast SCSI Interface (not started)
- [ ] Shift-key mod and Lowercase Character Generator (II+)
- [X] Crisp Lo-Res / Double Lo-Res special case in IIgs RGB mode ([AppleIIgs.md](AppleIIgs.md))
- [ ] Passport MIDI card + FluidSynth ([MIDI.md](MIDI.md))
- [ ] Advanced MMU (design agreed; not implemented) — see [MemoryProtection.md](MemoryProtection.md)

### Advanced MMU phases ([MemoryProtection.md](MemoryProtection.md))
- [ ] Phase 1: `MMU_Advanced`, shared physical map, PTE walk, `$C0Bx` registers, large pages
- [ ] Phase 2: R/W/X/PID protection + `/ABORT`; CPU opcode-vs-data distinction; TLB flush/purge hooks
- [ ] Phase 3 (optional): decoded TLB/cache if profiling justifies it
- [ ] Pick a better privileged register window than `$C0B0–$C0BF`

---

## Storage & disk

From [Documentation.md](Documentation.md), [Woz.md](Woz.md), [IWM.md](IWM.md), [DiskII.md](DiskII.md), [DevelopLog.md](DevelopLog.md):

- [x] WOZ 2.1 flux track playback (read-only)
- [X] Respect WOZ bit-timing field (Border Zone disk 2 is very slow)
- [ ] .nib 13-sector disks (size collision with DOS 3.3 .nib; need better detection)
- [ ] DOS 3.2 Disk II ROM variant + import conversion for 116K images
- [X] Disk II: return floating bus on reads instead of `0xEE`
- [X] Disk II: schedule true motor-off with a timer (sometimes stays on)
- [X] If no drive enabled, deactivate phases / Q6 / Q7 logic; clear on reset
- [ ] IWM: when booting ProDOS 8 with 3.5 already inserted, Copy II Plus may not see the disk until eject/reinsert
- [ ] IWM 5.25: make `motor_on` follow enable explicitly
- [ ] Gate `fast_forward` on `motor_on` (current `lss_disk_spinning`/enable check wrong for 3.5)
- [ ] Implement Disk Speed register
- [X] Multi-volume hard drive support
- [X] Quarter / half track support (Locksmith nibble copy / some utils)
- [ ] DiskII volume byte from DOS 3.3 VTOC when formatting image
- [ ] pdblock3: boot from lowest numbered unit, not always unit 1
- [X] pdblock3: ignore mount if that file is already mounted elsewhere
- [X] Rename Generic ProDOS Block 3 to "BazFast"
- [ ] Mount error status codes for distinct user messages
- [X] Drag/drop: save/discard prompt before remounting over modified media
- [X] Drag/drop: smart target anywhere in window; drop onto a specific drive icon
- [X] Stereo drive sound effects (drive 1 left / drive 2 right)
- [ ] 3.5 sound effects: low-volume spin; auto eject / insert spring-snap
- [ ] AppleDisk 5.25 effects: spin; eject/close (distinct recordings)
- [ ] Upscale disk UI assets

---

## Video & display

From [DevelopLog.md](DevelopLog.md), [AppleIIgs.md](AppleIIgs.md), [CompatibilityGS.md](CompatibilityGS.md), [UserInterface.md](UserInterface.md):

- [ ] Aspect ratio correction in VPP; correct defaults / window sizes
- [ ] Hot key for II-friendly vs GS-friendly window size toggles
- [ ] Disable invalid mixed modes (e.g. no 40-col text in double graphics)
- [X] Split GR/text in Ludicrous Speed should be color/NTSC, not mono
- [X] First pixel of HGR row disappears in Ludicrous Speed
- [-] Mid-line text→hires transitions (Crazy Cycles-style) need correct monochrome bit emission
- [X] Make SHR work again in composite (made the special GS composite)
- [X] Mono DHGR / graphics when `$C05E` active (incl. HIRES_NODELAY)
- [ ] IIe/65816: missing composite SHR; ctrl-reset should reset video registers based on scanner, not platform
- [ ] PAL //e broken (needs more scanlines; garbage/overrun)
- [ ] Implement PAL timing on GS; re-run irqtest
- [ ] Test RGB monitor colors
- [ ] Profile IIgs RGB TEXT40 and TEXT80 against full-screen GR and HGR with mixed mode off. Measure `generate_frame()` separately from total frame time.
- [ ] Benchmark a 128-entry glyph-row expansion table in `VideoScanGenerator_RGB` to avoid seven conditional foreground/background lookups per character. Verify identical pixels for both text widths, flash, inverse, and alternate characters.
- [X] Lower Planes: right border offset by 1–2 scanlines ([CompatibilityGS.md](CompatibilityGS.md))
- [ ] FTA XMAS: slight cycle timing defect on lower-right border
- [X] Phosphor persistence effect (multi-texture fade)
- [-] VideoScanner asserts so bad state can't crash
- [X] Clean up leftover `set_full_frame_redraw()` once LS full-frame path is settled

---

## Audio

From [Documentation.md](Documentation.md), [MockingboardBugAnalysis.md](MockingboardBugAnalysis.md), [DevelopLog.md](DevelopLog.md), [Compatibility.md](Compatibility.md):

- [X] Finish Ensoniq fidelity (SenseiPlay / some demos still imperfect; see also Ensoniq notes)
- [-] Mockingboard mixer AND-gate (tone+noise) if still using addition ([MockingboardBugAnalysis.md](MockingboardBugAnalysis.md) Bug 5)
- [X] Verify other MockingboardBugAnalysis findings are fixed in tree (bipolar mix, silent when both disabled, tone period/duty)
- [X] Noise vs tone amplitude balance on Mockingboard
- [X] Mad Effects #2 still wrong (MB interrupt / VBL timing specifics)
- [X] Speaker output delay
- [-] Configurable speaker output rate
- [ ] Mute / drain disk sound-effect queues in Ludicrous Speed (or on ctrl-reset)
- [X] Pause / mute audio when emulator window minimized
- [X] Chiptunes (Skull Island, Crazy Cycles 2): stop unending warning/spam streams
- [X] Add Mockingboard cycle hook into `NClockIIgs`
- [X] Rescue Raiders speech synth (or don't advertise speech chip) ([Compatibility.md](Compatibility.md)) (works on Total Replay, may just be a bad crack)
 
---

## Input, ADB, mouse, keyboard

From [ADB.md](ADB.md), [UserInterface.md](UserInterface.md), [Networking.md](Networking.md), [DevelopLog.md](DevelopLog.md):

- [X] Mouse interrupts only during VBL, max ~60 Hz
- [-] Cap mouse delta (±63 counts / ~0.8")
- [X] Button 1 support / correct XY+button read order
- [-] At RESET, disable mouse interrupts
- [ ] GS AKD bug: hold G then H, release H → AKD still set (real GS clears)
- [X] ADB vs gamecontroller modifier keymap conflict (Alt/Win)
- [X] Joyport workaround timing for GS reset (200ms @ 2.8MHz)
- [-] Control-Shift-2 / Control-Shift-6 → correct ASCII (Lode Runner cheat)
- [ ] Test mouse-wheel → arrow-key insertion; remove "wheel as paddle"
- [ ] Extra `0x7F` on ctrl-reset (suspect should be `0xFF` clear)
- [-] Alien Typhoon / similar: paddle jitter when stick centered
- [ ] Gauntlet (GS): joystick won't go right/down (timing?)
- [ ] SNESMAX gamepad support (Donkey Kong mentions it)
- [ ] Write ADB test cases for recent learnings
- [ ] Add reset down/up distinction to OSD HOVER RESET button
- [ ] Right-click accelerate: restore clock correctly if GS changed speed mid-accel (`NClock` feature)

---

## Debugger, trace, external debug

From [Roadmap.md](Roadmap.md), [DebugProtocol.md](DebugProtocol.md), [DevelopLog.md](DevelopLog.md), [65816.md](65816.md):

- [X] Ship flexible AI-drivable binary debug protocol (roadmap 0.10)
- [X] Trace option: hide raw bytes (`PCPC: LDA $xxxx` only) — debug window `B)ytes`
- [X] Scrollable text widget + clickable scrollbar (click-to-jump position)
- [ ] Trace cursor → show regs / P decode for that record
- [X] Monitor remembers bank like IIgs monitor
- [ ] Monitor command to display stack
- [X] Address parser support for `/`
- [X] Disassembler: set/track M/X widths (REP/SEP)
- [X] Breakpoints: PC-only / MEM-only / BOTH; value match; “write value to address”
- [X] BP on 0 must not fire on immediates like `LDA #1`
- [X] Debug frame-step: don't consume/modify normal frame-end path; interrupts shouldn't fire while CPU frozen
- [-] Debug window near screen edge + flash → runaway flash / slow debug updates (pretty sure this is a MacOS problem)
- [ ] Store `e` bit in trace flags; polish immediate-operand display
- [X] STP / WAI; abort/IRQ/NMI/RES stack paths if still incomplete ([65816.md](65816.md))

---

## UI / OSD / config

From [UserInterface.md](UserInterface.md), [SystemConfigTOML.md](SystemConfigTOML.md), [DevelopLog.md](DevelopLog.md):

- [X] Manage slots in Control Panel (only when system off)
- [X] Show / manage devices on serial ports
- [X] Create / Save / Load system configs from UI (File menu + Select screen `+` / folder) — verify vs current Config Editor
- [X] On first run, copy default extra configs into user systems folder
- [ ] Cache Control Panel template texture (static chrome vs dynamic widgets)
- [ ] UI texture redraw only when dirty
- [ ] Platform specifies allowed CPU speed settings in OSD
- [-] Remove "IIgs with 5.25 only" test config tile
- [ ] Professional cleanup of artwork / higher-res assets scaled down
- [X] "Lots of buttons" polish pass

---

## Printers, serial, networking

From [SCC8530_Serial.md](SCC8530_Serial.md), [Parallel.md](Parallel.md), [Imagewriter.md](Imagewriter.md), [Networking.md](Networking.md), [Documentation.md](Documentation.md):

- [X] Incoming serial handshake (CD / CTS / DSR) — [SerialPortSpec.md](SerialPortSpec.md)
- [ ] Outgoing DTR/RTS to the host UART (hang up a real modem by dropping DTR)
- [X] Clear SCC queues on reset
- [X] Implement "file" serial device (complete path)
- [X] Print to clipboard serial/parallel device (#165)
- [X] ImageWriter II emulation
- [X] OSD gizmo when a capture file finishes writing (path toast)
- [X] Refactor parallel card onto threads; connect to file (ImageWriter later)
- [X] Parallel: flush/close after inactivity; reopen on write; close on ctrl-reset (via FileDevice)
- [ ] Full printer→PDF pipeline (libHaru / preview window) beyond raw dump
- [X] Serial-to-telnet / Hayes path hardening as needed
- [X] Super Serial Card (`super_serial`) — 6551 + ROM + Modem/File attach; see [SSC.md](SSC.md)
- [X] Host serial port attachment (#155) — macOS `/dev/cu.*`; Windows `COMn`; Linux `/dev/ttyUSB*`
- [X] Apply `[[connections]]` at runtime for SCC and SSC
- [ ] Optional FujiNet-PC / NetSIO bridge
- [X] Uthernet II emulation
- [ ] Optional pcap/bpf Uthernet backend
- [X] SMB FST via Uthernet (noted as preferred home-network path)

---

## CPU / MMU / clocks

From [CPUs.md](CPUs.md), [DevelopLog.md](DevelopLog.md), [Documentation.md](Documentation.md):

- [ ] NMOS 6502: ASL/LSR/ROL/ROR abs,X always 7 cycles
- [ ] NMOS 6502: JMP (abs) page-boundary bug + cycle count vs 65c02
- [ ] Rockwell/WDC extras if ever needed: BBR/BBS, RMB/SMB (not used on Enhanced IIe)
- [ ] Audit address-mode edge cases across 6502 / 65c02 / 65816
- [ ] Check 65c02 vs NMOS differences thoroughly
- [ ] IIe reset conditions vs Understanding the Apple IIe tables 5.4 and 7.1
- [X] Bank latch / direct bank `$E1` tests and analysis
- [X] MMU SoA + static aligned page table experiment (perf)
- [ ] Address mask + debug OOB warnings on MMU
- [X] Thunderclock: interrupts, writing clock, more testing
- [X] Fast accesses for IIgs memory softswitches ([AppleIIgs-Memory.md](AppleIIgs-Memory.md))
- [X] Only-one-instance flags where hardware uniqueness matters (e.g. some cards)

---

## Compatibility — still noted as broken / imperfect

From [Compatibility.md](Compatibility.md) and [CompatibilityGS.md](CompatibilityGS.md) (items that still read as open at last doc update):

### Apple II
- [X] Mad Effects #2 (Mockingboard / VBL timing)
- [X] keywin.2mg (800K) does not boot
- [X] Locksmith nibble copying / quarter-track cases
- [-] ProTerm 2.2: loops asking for keyboard after "confirm hardware" (ProTerm 3 works fine)
- [ ] Wizardry + Videx: shows only Videx screen on II+ (fine on //e)

### Apple IIgs
- [X] Zany Golf: black playfield once in a level (still after KEGS-matching RAM size; LocInfo/blit)
- [X] Bard's Tale I/II: re-verify current status (had Ensoniq / SmartPort issues)
- [X] A2Desktop text editor/viewer crash (AUX/MAIN?)
- [X] A2Desktop with floppies enabled: hang reading floppies
- [X] SenseiPlay: songs still incorrect after Ensoniq IRQ fix
- [X] Megademo: non-responsive after menu; fillmode defects on first screen
- [X] Nucleus / Sales Demo-class instrument artifacts (if still present)
- [X] Photonix: direct 3.5 access / "Non bootable disk" loop
- [X] Airheart standalone on GS vs //e (5.25 bootloader / `C0EC` loop)
- [-] DreamVoir (Golden Orchard variant) BRK after splash

---

## Cleanup / engineering hygiene

From [DevelopLog.md](DevelopLog.md), [Woz.md](Woz.md), [runloop.md](runloop.md):

- [ ] Clean memory allocation on VM shutdown
- [-] Pull SDL init/deinit out of power on/off loop
- [ ] Improve debug emitters in diskii_controller / Floppy525
- [ ] Optimize rdpulse/wrpulse (avoid recalculating bit index every call)
- [-] 74LS259 latch registers as bools
- [ ] `slot_rom_ptable` 16 entries for clearer loops
- [-] Evaluate shadow+optimized vs full-frame draw
- [-] Menu-hold / timer interaction causing audio slips (Mac menus) (worked around it)

---

## Sources

Primary docs consulted:

| Doc | Role |
|-----|------|
| [Roadmap.md](Roadmap.md) | Release checklist |
| [Documentation.md](Documentation.md) | Feature status matrix |
| [Compatibility.md](Compatibility.md) / [CompatibilityGS.md](CompatibilityGS.md) | Software-specific bugs |
| [DevelopLog.md](DevelopLog.md) | Long-running checkbox backlog |
| [UserInterface.md](UserInterface.md) | OSD / CP / config UI |
| [Woz.md](Woz.md) / [IWM.md](IWM.md) / [DiskII.md](DiskII.md) | Floppy / IWM |
| [AppleIIgs.md](AppleIIgs.md) / [ADB.md](ADB.md) / [SCC8530_Serial.md](SCC8530_Serial.md) | GS hardware |
| [MemoryProtection.md](MemoryProtection.md) | Advanced MMU design |
| [MockingboardBugAnalysis.md](MockingboardBugAnalysis.md) | AY-8910 bugs |
| [Networking.md](Networking.md) / [Parallel.md](Parallel.md) / [Imagewriter.md](Imagewriter.md) / [MIDI.md](MIDI.md) | Peripherals / net |
| [CPUs.md](CPUs.md) / [65816.md](65816.md) | CPU fidelity |
| [DebugProtocol.md](DebugProtocol.md) | External debugger |
| [GitHub issues](https://github.com/jawaidbazyar2/gssquared/issues) | Tracked bugs & feature requests |

When closing an item, prefer also updating the source doc checkbox (and closing the GitHub issue when applicable) so this list, the feature docs, and `gh` stay aligned.

# V1.x Work

## V1.x Features

The goal of 1.X train features is: only one major feature per release. Slow the Releases to maybe 6 or 4 per year (maybe 4) so I can reduce the time I'm spending on the emulator.

Shaders Galore to move a lot of rendering into GPU:

    [X] Increase resolution of ntsc rendering - switch NTSC render to shader and simulate against not 560 but say 1120 pixel positions. This ought to improve clarity and accuracy of the render, as well as performance. (this would be very hard with current LUT approach). Keep current approach as fallback if user lacks GPU. (this was ish but did produce crisper ntsc)

    [X] Shader to model SHR-on-Composite based on above

    [X] Switch monochrome render to shader and handle phosphor persistence on green/amber/white displays. Implemented as a single GPU history texture: each frame it is faded by a per-color factor (mono_persistence_table) and the new mono frame is max-blended in (PhosphorPersist).

    [X] SHR Shader to correctly render 14/16mhz pixel dot rate speed shifts

    [X] IIgs PAL timing mode (50Hz/60Hz switching)

    [ ] Bunch of postprocessor shaders (the ones I like!)

    [ ] Model unique shadow masks for Composite, RGB, and green screen

[ ] Expose the shared host folder as an AppleShare-style `/HOST` volume in ProDOS 8 through [BazFast 3 MLI interception](ProdosHostFiles.md).

    Install the BazFast 3 slot-ROM wrapper automatically and use controller I/O offsets $8–$F so boot disks and CPU cores need no changes. Use Kelvin Sherlock's [ATINIT](https://github.com/ksherlock/host-fst/blob/HEAD/atinit.aii) and GSPlus `host_mli.c` as references. Verify activation timing and supported ProDOS versions.

    Include `/HOST` in `ON_LINE`, handle absolute paths, prefixes and open file references, and pass unrelated calls through to ProDOS. The host volume provides file access only, with no raw block access.

    Keep the MLI handler separate from the GS/OS FST. Reuse the shared folder settings and helpers in `src/devices/hostfst/` for directory scanning, file metadata, text conversion and host errors.

[X] Implement the new fixed-point mockingboard AY synths

[x] Auto Updating. Have a notifier that alerts users when there is a new version.

[ ] Get added to AppImage directory with a "correct" ubuntu 22 build.

[X] if debug build display that in title bar

[X] Mockingboard Speech support

[ ] AppleTini card

[ ] IIgs Virtual Memory: memory protection, paging

[ ] IIgs other foreign language keyboard layouts

[ ] IIgs ADB - emulate the microcontroller itself

[ ] Midi Support for IIe and IIgs

[ ] Debug enhancements (see Debugger.md)

## V1.x Bug Fixes

[X] debugger single-step video desynchronize

[ ] Eliminate some Code Smells (display could use some reorg)

[X] GS MMU performance improvement by using LUTs instead of tons of IFs.

[X] correctly model colorburst change latency

[ ] pass IWM test suite

[ ] pass Ensoniq test suite

[ ] pass SWITCHES test suite

[X] don't drop trace files all the time

## V1.x Optimizations

[X] Optimization in ntsc_render so it's not calling out to a method all the time; 2X-2.6X speed improvement;

