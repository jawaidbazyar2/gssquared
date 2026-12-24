# Changelog

## Unreleased

Covers commits after `v1.1.0` through `0dd4b52` (2026-12-22).

### Features

- **Debugger scanner capture.** The debug protocol and Python client now control Scanner and its dimming preference. A stopped `VIDEO_PNG` request includes pending scanner samples without advancing the CPU.

- **Two monitors.** Choose **Display → Card Monitor → Separate** to put Videx or Video Overlay Card output in its own window while the main window shows the Apple display. Screen copy also works in the extra window. (`ab538c7`, `24c813e`, `8817515`)
- **Video Overlay Card.** On desktop, IIgs software can now use the card’s chroma key to overlay Apple graphics on live video from a camera or capture device. The GPU mixes the two pictures. The card’s 640×400 mode remains separate from camera overlay. (`df1d506`, `dc20ce1`, `e77fa8e`)
- **Camera selection.** In **F4 → Connections → Video Overlay Card**, choose a camera, use **Automatic** for the first available device, or select **Off** to stop capture. GSSquared remembers your choice and waits for a missing camera to reconnect. Scroll the Connections panel with the mouse wheel when controls extend below the window. (`0dd4b52`)
- **Adjust Picture.** **Display → Adjust Picture…** offers horizontal and vertical size and position sliders on all monitors, plus hue and saturation on composite monitors. Settings persist across launches. (`9eeb795`, `0d1015f`)
- **IIgs PAL timing.** Software can switch between 50 Hz and 60 Hz through the LANGSEL register at `$C02B`. (`e3da1b5`)
- **International IIgs keyboards (#140).** Host key mappings follow the keyboard language selected in the IIgs Control Panel. **Settings → Keyboard → Show IIgs Keyboard** opens a clickable original IIgs layout. Physical keystrokes light up the corresponding keys. Click a modifier to latch it or hold a key to repeat. (`9d0f3e3`)
- **Keyboard shortcuts (#250, #255).** The IIgs **Control Panel** menu command sends Control–Open Apple–Escape even when the host intercepts it. On the IIe, **Settings → Keyboard → Delete as Backspace** sends `$08` (Left Arrow) instead of `$7F`. (`f4d598d`, `1684f19`)
- **ProDOS 8 host files on macOS.** On an enhanced IIe or IIgs with BazFast 3 in slot 7, supported ProDOS 8 versions can access the shared folder as `/HOST`. **F4 → Connections → Host Folder** controls ProDOS 8 and GS/OS access independently. Both default to read/write, so guest programs can change or delete host files. (`77a4470`, `ab1bf99`)
- **BazFast 3.** Select 8 or 32 SmartPort units in **F4 → Connections**. On desktop, select several images for one empty BazFast icon to mount them in filename order and eject them as a group. For faster multi-block transfers under GS/OS, install `BAZFAST.DRIVER` from `GS2.Drivers` and restart. (`77a4470`, `83ff37a`, `20aac87`)
- **WOZ 2.1 flux tracks (#197).** Disk II and IWM can play WOZ images with flux tracks, including disks that mix flux and bitstream tracks. Images containing flux are read-only. (`9fc8ac5`)
- **Find Apple II Software (#214).** The new menu item opens [arQyv](https://arqyv.net). (`35c4d57`)

### Bug Fixes

- **IIgs video (#225).** Midline mode changes emit the correct pixel count. Mixed Super Hi-Res and legacy lines account for the 16 MHz and 14 MHz dot clocks without spilling into the next line. Blanking clears stray border pixels. (`c8da7b9`, `2578abb`, `a3b8911`, `0d1015f`)
- **IIgs timing.** Corrected RAM refresh near the end of a scanline and scanner counter reads at `$C02E/$C02F` when a slow cycle is pending. The CPU now tracks the interrupt line directly. (`a3d2e93`, `0dbd8fa`)
- **Videx.** Changing the monitor color repaints the entire screen immediately. (`f2f3023`)
- **IIgs mouse and keyboard (#125, #269).** Mouse tracking follows QuickDraw’s screen width on mixed 320/640 displays such as HyperCard’s Color.Gallery. ADB-injected key releases and modifiers preserve the character latch, preventing prolonged floppy polling on return to Finder. (`b8d91ac`, `c5249da`)
- **Ensoniq stereo.** A brief rest on one side no longer pulls the mix to the center. Mono mirroring resumes after five emulated seconds without stereo activity. (`41a9b06`)
- **5.25" disks (#267, #268).** WOZ playback honors recorded bit timing and retains fractional rotation between polls. This fixes the Beach-Head II loader timing check while preserving synchronous writes for Copy II Plus. NIB images now map all quarter-tracks. (`24d8f5b`, `ac43b35`)
- **IWM and 3.5" drives.** Modeled the tachometer, motor speed detection, spindle coast and restart, head stepping, track-zero timing and eject latch. The IWM now distinguishes motor holdover from switching drives and keeps the asynchronous write clock running through underruns. (`1854aab`, `b56ce9d`, `5bbeade`, `d22f7ce`, `fe180ab`)
- **Disk mounting and saving (#265).** Drive menu actions run through the main event loop. File pickers remember the last image across drives. Floppy saves report write and close errors, and incomplete block image exports fail. (`51e6c21`, `83ff37a`, `5cfc3f9`)
- **Startup and shutdown (#266).** Packaged and standalone builds locate resources consistently. Configuration errors distinguish invalid TOML from operating system failures. Closing the debugger releases its video textures before destroying the renderer. (`80f103a`, `43d61f4`, `6b5c7d4`)

### Debugger and Automation

- **Single-step video.** The default view shows RAM changes immediately without advancing the scanner. Turn on **Scanner** in the Trace toolbar to watch the current scan replace a dimmed previous frame. Border markers show the next scan position. (`095463d`, `5187079`)
- **Raster breakpoints (#162).** The monitor and debug protocol can stop at the instruction boundary after the scanner crosses a target. Stops report horizontal and vertical position and the 14 MHz clock count. Fixed execution breakpoint handling on resume. (`4368d64`)
- **Debug protocol and Python client.** Inject mouse motion and clicks in window or IIgs Event Manager coordinates with `MOUSEEVENT`, capture guest video with `VIDEO_PNG`, and save floppies with `DISK_SAVE` or on eject. A failed save leaves the disk mounted. (`e4a8f63`, `8088fa7`, `a88f645`)

### Performance, Builds and Tests

- **Video windows.** The video system now manages multiple windows and composites card output in layers. (`110262d`, `e456a37`, `ca6d453`, `f63e356`)
- **CPU and video.** Batched instruction execution, specialized 65816 cores, cached memory mappings and a faster video scan loop reduce emulation overhead. Ludicrous speed adapts its multiplier, and pausing no longer busy-waits. (`ffea3e9`, `fc0e76e`, `a7cfe8e`, `71f986c`, `9777187`, `a6d3519`, `964a803`, `85f3e8f`, `c02ec8b`, `e170686`)
- **Desktop and web builds.** Updated SDL to the 3.4 release line. Linux AppImages build on Ubuntu 22.04 for compatibility. Release builds check for libdecor to keep window borders and title bars on GNOME/Wayland. Web builds omit CPU tracing and unsupported networking code. (`fcfd023`, `7490d3c`, `d1fba40`, `913140d`, `ef6db41`, `8b89e4d`)
- **Testing.** Added CPU benchmarks, a combined CPU test runner with quiet mode, video test patterns and IIgs hardware probes. Consolidated emulator tests under `tests/` with automated scoring, evidence collection, regression reports and a static dashboard. (`ffea3e9`, `6bafbe8`, `d11f72a`, `a853526`, `095bf32`, `d22f7ce`, `2de179f`)

## 1.0 (2026-09-29)

Covers commits since the v0.11.0 release through 2026-09-29.

### Features

- **GS2 packs (`.gs2pack`).** One uncompressed ustar holds `machine.gs2` plus its disk images. Opening a pack (double-click, drag, **File → Launch Config…**, or the command line) extracts it, boots that machine, and rewrites the archive when the session ends so guest disk writes stay with the pack. While a pack is running, the drive button lists that pack’s images; **Open from this computer…** still mounts a local file that is not stored back into the pack. Associations are registered on macOS, Windows, and Linux. Packs are capped at 200 MB; gzip is not a pack. (`fb6d074`)
- **arQyv packs.** Desktop and the web player can fetch a pack served by arQyv. A Collection item writes back on close, or from **File → Save to Collection**. The browser build at gssquared.net/live plays a pack from `#pack=`. (`13b8df5`, `0f071cc`, `1651597`, `5e8243f`)
- **Web player.** The Web build is paced to the Apple II frame (~59.92 Hz) instead of the display’s vsync, so a session is not locked to 60 Hz or to the panel rate. (`60049b8`)
- **`.gs2` documents.** A color-band gear icon and file associations on macOS, Windows, and Linux; double-clicking a `.gs2` launches that machine. IIgs battery RAM is stored in the `.gs2` (legacy BRAM files are imported). User machine profiles live in a user-visible systems folder. (`de39c18`, `b59054e`, `de0ceea`, `4a14e98`) 
- **New Disk Image.** **File → New Disk Image** writes a blank image and does not mount it: 5.25" WOZ (unformatted, DOS 3.3, or ProDOS), 3.5" ProDOS WOZ, or a 32 MB hard disk (raw zeros, or formatted ProDOS). (`023b657`, `318ecda`)
- **BlueSCSI `.hda` suffix (#190).** `.hda` files are accepted and treated the same as `.hdv`. (`cb8ff63`)
- **Video Overlay Card (#175).** IIgs slot 3 can take the VOC and show 640×400 SHR by interlacing the `$E0` and `$E1` buffers, presented as a progressive 60 Hz frame. (`da900dc`)
- **Second Sight Host Text and GPU text.** Memory-mapped Host Text (including 80×43, 80×50, and 132×60), a GPU drawing mode, and GPU text (word stream on `C0B1`). These modes render inside a border so they occupy the same window area as Apple II video. Glyphs load from both legacy and modern locations, VGA mode can be toggled, and Version / GetCapabilities are implemented. (`88c9a8e`, `6df4af4`, `d5b6375`, `2346091`, `7092605`, `599db0a`, `7d23dae`, `d4db2e5`)
- **ThunderClock Plus (#178).** Full card: uPD1990 protocol, timer-pulse IRQ, and the firmware utilities ProDOS uses to read the clock. ProDOS 2.4.3 no longer crashes when the card is installed. (`bd4ca81`)
- **Virtual modem / inbound telnet.** With Modem attached, GSSquared listens on TCP port 6502. A telnet client rings the guest; `ATA` answers, `ATS0=n` auto-answers, and `ATV0` / `ATV1` select numeric or word result codes (including CONNECT 57600). Carrier detect follows the TCP session. Inbound sessions negotiate telnet binary so ZMODEM and XMODEM work. (`5875176`, `7cc19e0`, `6824aab`, `4e3d591`, `63f1717`)
- **Linux motherboard serial ports.** The Host Serial picker lists real `/dev/ttyS*` UARTs (PC COM ports and similar). Empty 8250 nodes with no UART are omitted. (`59d7823`)
- **Sirius Joyport (#184, #195).** **Settings → Game Controller → Joyport Controller Select** emulates the Left / Center / Right switch (Center lets software pick stick 1 or 2 with Annunciator 0). Either gamepad face button acts as fire, so an Xbox-style A button works as well as B. (`a65700e`, `7eb2907`)
- **Speed and display in the config (#177).** A `.gs2` saves host speed (1.0 / 2.8 / 7.1 / 14.3 MHz) and monitor type (composite, GS RGB, green, amber, white). (`9dbe113`)
- **Apple Keys (#81).** **Settings → Apple Keys** chooses which host keys are Open Apple and Closed Apple (Command, Alt, or Left Option). (`c704602`)
- **Check For Updates.** **Docs → Check For Updates** opens the gssquared.net updates page for this version, build, and platform. (`27b8821`)
- **HUD.** Speed and side buttons restyled. The Host FST control is a smaller **Host Folder…** button. (`bfbced8`, `c2f4efd`)

### Bug Fixes

- **Uthernet II receive buffer (#172).** Socket data is no longer dropped when more arrived than the chip buffer could take in one pull. a2stream cover art and audio were garbled because of this. (`6fe6106`)
- **65816 8-bit index registers.** Switching X/Y to 8-bit now clears the high byte. (`c9883d9`)
- **6502 RESET (#148).** Reset matches the real sequence (vector fetch modeled like `BRK`, read-only stack walk). The stack pointer is set to `$00` on power-on only. (`8652715`)
- **Ensoniq DOC (`$E0`).** A Sound GLU data read acks the oscillator-IRQ register at most once per transaction, so the ROM’s double read of `$C03D` no longer retires two IRQs. Fixes the GSIRC intro (the same bug is in the MAME reference). (`7634b15`)
- **IIgs mouse clicks (#180).** Clicks outside the guest display (letterbox, chrome) no longer reach the ADB mouse while Event Manager tracking is on. Tracking also requires SHR to be active. (`533d876`, `d380e05`)
- **IIgs mouse vs other windows (#191).** A pointer over the debugger (or any window other than the emulation window) is not treated as guest content, and does not hide the host cursor. (`b22a234`)
- **Right-click on System Select (#194).** Right-clicking a System Select tile started the machine with the button still down, then restored a garbage speed and could crash. Tiles respond only to the left button, and releasing the right button or Insert without a matching press no longer restores a stale speed (including the ludicrous multiplier). (`87f56ac`)
- **No audio device.** Drive sound no longer crashes when the host has no audio device. (`ae574e1`)
- **Serial receive pacing (#193).** SCC and Super Serial Card receive data is metered to the programmed baud rate. IIgs ProTERM on port B at 2400 no longer overruns. (`0f774f4`)
- **Inbound telnet.** Protocol fixes for sessions answered on port 6502. (`38334fe`)
- **Web file dialog (Safari).** Open-file works around Safari’s file-input limits. (`ab3d782`)
- **WOZ writes to an empty track (#117).** A 5.25" write onto a quarter-track (or any track) that has no WOZ data allocates a track, sized from a neighbor or 51150 bits if the image has none. Locksmith 6.0 can nibble-copy Bilestoad onto a blank WOZ and the copy boots. (`d9b67a8`)
- **EventTimer clock (#192).** The “event is before the current cycle” check always compared against CPU cycles, including events scheduled on another clock. Each event is now checked against its own clock. (`49ca2a3`, `84f172e`, `271b254`, `77f95eb`)
- **High-DPI menus (#173).** The in-window menu (web, and Linux at high DPI) is drawn on the right scale, so item text is visible and the highlighted item matches the cursor. (`2e4b2e5`)
- **arQyv launch under MSYS2.** Opening an arQyv pack works when the Windows build is started from an MSYS2 shell. (`6047e50`)

## 2026-08-25

Covers commits since the 2026-08-24 changelog entry through 2026-08-25, plus Host Serial (landed 08-24/08-25 but omitted from that entry) and two debugger/mouse fixes from 08-22 that were never listed.

### Features

- **Host Serial.** Serial ports (IIgs SCC, Super Serial) can attach a real host UART from the OSD or config editor: macOS `/dev/cu.*`, Windows `COMn`, Linux `/dev/ttyUSB*` / `ttyACM*` / `ttyAMA*` (Bluetooth/debug callouts skipped). The port list is rescanned while the picker is open. Guest baud/data/parity/stop settings pass through; unplugged dongles stay attached and retry. (`fb52cc7`, `e75e005`, `f6f9005`, `5b280b4`)

### Bug Fixes

- **IIgs mouse tracking (#170).** GS/OS tracking now reads the SHR Scan Control Byte through the linearized Mega II mapping, so a 640 desktop no longer tracks as 320. (`1f95ff7`, `bd182ac`)
- **Debugger monitor pane (#169).** After a monitor command, the pane jumps to the newest output instead of staying scrolled to the top. (`d7173f7`)

## 2026-08-24

### Features

- **CRT shader on Linux.** The CRT GPU shader is available on Linux (Vulkan / SPIR-V). The prebuilt `crt.frag.spv` is committed like the Windows DXIL blob; DXC is not required to build.

## 2026-08-22

Covers commits since the 2026-08-19 changelog entry through 2026-08-22.

### Features

- **Print to clipboard (#165).** Serial and parallel ports can attach a Clipboard device (OSD and config editor). Guest output is buffered (128KB), high-bit stripped, CR converted to LF, and copied to the host clipboard on idle-close (~10s) or Ctrl-Reset, with a toast for the byte count.
- **IIgs paste / debug-protocol PASTE_TEXT (#167).** Paste now works on IIgs ADB (KeyGloo), matching the existing II/IIe path: Shift+Insert and Edit → Paste Text fill a buffer that is metered one character per frame. The debug protocol gained `PASTE_TEXT` (and Python `paste_text`) so agents can replace that buffer in one round-trip; the guest paces drain. (`bf8471d`)
- **Debug Protocol on Windows (#168).** The debug protocol server now listens on Windows AF_UNIX sockets, so `--debug` works on Win10+. (`0df4821`)

## 2026-08-19

Covers commits since the v0.10.0 release (2026-08-01) through 2026-08-19.

### Features

- **Second Sight text mode (#156).** Apple II text can be rendered through Second Sight VGA (Apple-ified font from the Second Sight ROM); fonts load from compact 4K `.bin` files, with a menu toggle to enable. (`7de4caf`, `bbbe1fa`)
- **Debugger display pages (#77).** The debugger can render a specified display page (`hgr1`, `80text1`, …) into a Video pane. Apple II rendering was refactored for fast static snapshots. (`c914232`)
- **APM / CD-ROM on BazFast.** Apple Partition Map support on BazFast volumes, primarily for mounting and booting CD-ROMs. (`5963009`)
- **Windows Host FST.** Host FST now works on 64-bit Windows. (`d8c5b69`)
- **CRT shader on Windows.** The CRT GPU shader is available on Windows (HLSL/DXIL). (`fffa140`)
- **Debug Protocol.** Mount/unmount storage images; linearized text-page capture; get/set CPU registers. (`29dadbb`, `84b83b3`)
- **Drivers volume.** Built-in drivers disk now includes the installer plus Marinetti/Uthernet drivers. (`8920254`)

### User Interface

- **Windows File → Quit.** The Quit menu item now works on Windows. (`0892702`)
- **Scrollbar origin.** Scrollbars can reverse the “0” point. (`7738b64`)
- **Windows paths.** Tweaks to path handling in `SystemSettings`. (`25ee968`)

### Bug Fixes

- **IIgs FPI / cycle timing (#150, #101).** FPI registers (`$C035`–`$C037`, `$C02D`, `$C068`, `$C071`–`$C07F`) are billed as fast cycles instead of 1 MHz Mega II accesses — fixes textfunk display timing. (`7333660`)
- **Ludicrous speed.** Reworked as fixed multiples of the 14 MHz clock so the video scanner still runs; speaker, Ensoniq, and related devices no longer break under LS. (`e169b2b`)
- **Second Sight VBL (#159).** Temporary fix so VBL is generated in Second Sight text mode under ludicrous speed (GNO/ME no longer freezes). (`03c52c8`)
- **65816 / 6502.** WAI implementation; `PLB` is 4 cycles (was 2); `XCE` is 2 cycles (was 1); native-mode relative branches no longer take a page-cross penalty (#157, ROM 03 beep pitch). (`8fbca78`, `d981a26`, `34022cf`)
- **ROM 03 keyboard repeat (#145).** Repeat rates above default are no longer extremely slow. (`887d943`)
- **IIgs MMU.** Bank `$E1` language-card decode (#154); linearization and shadow bugs from Arekkusu tests; ROM 03 cold-start reset; banks `$F0`–`$FF` treated as fast ROM. (`42fd845`, `18f5d04`, `35505bd`, `992a523`, `52dcd30`)
- **`.2mg` images.** Truncation/misread when header parameters are missing or zero; stronger header sanity checks. (`e2f6ab5`, `f169170`)
- **BazFast mounts.** Reject 140K floppy images on the hard drive; refuse mounting the same image more than once. (`343082c`, `b066409`)

### Internals

- **MMU reset.** `reset()` now takes a cold-start flag. (`35505bd`)
- **Display.** Shared GS color tables and a missing initializer. (`b87142f`)
- **Docs.** Debugger user guide (`UsingTheDebugger.md`); PR template and contributing notes. (`881ccb3`, `1713b7e`)

## 2026-08-01

Covers commits from 2026-07-10 through 2026-08-01.

### Features

- **Apple IIgs ROM 03.** New ROM 03 platform with 256K ROM bank `$FF` offset derived from ROM size, text page 2 shadowing, ROM 03 identity flags, and boot-hang workarounds. (`4fdb2ea`, `f6a9a5c`, `ad5f436`, `6fc73cd`, `605a2c3`)
- **Debug Protocol / external debugger.** New `DebugProtocolServer` with a Python client library and examples: RESET, memory domains (`MEGAII`, `MAIN_RAW`, `MEGAII_RAW`), `bpd`/`bpi` breakpoints, `step_info` with count, trace-buffer access, Ensoniq introspection, and DiskII hooks (`.po` uses `vol=>0` for a2osx). (`948ff76`, `7fd2a99`, `e951d15`, `904ddd4`, `5b0d837`, `b92dccd`, `74b2ac2`, `65ea90d`, `709653d`)
- **Uthernet II.** Slirp-based Ethernet card that works out of the box on macOS, Windows, and Linux; libslirp version pinned. (`a1b2a00`, `8498cc0`)
- **Super Serial Card.** New SSC device with MOS6551 emulation. (`5e35081`)
- **IIgs Host FST and drivers volume.** Initial Host FST port plus a built-in drivers volume (à la VMware) that toggles mount/unmount of the Host FST and host driver. (`51a34a3`, `99fbb44`, `e1f62d6`, `0556e3c`)
- **Apple Mouse III.** New Mouse III card with PIA6520; Mouse II paths redirect to the III implementation. (`10ad57a`)
- **Screenshot to disk.** Save Screen writes timestamped screenshot files (#134). (`1e53380`)
- **Serial / parallel connection UI.** In-app UI for managing serial and parallel connections; `FileDevice` shows a toast with the filename on close; parallel card refactored onto `FileDevice` and a child thread. (`29b57cb`, `93d3d71`)
- **DOC stereo and drive stereo.** Ensoniq DOC stereo output (mono copied to both channels when needed); drive sound effects stereo-ified. (`160721c`, `d2a0e05`)
- **IIgs French keyboard.** French ADB keyboard layout. (`cacab7d`, `8d45c69`)
- **`.gs2` UUID / per-config BRAM.** Auto-generate and persist a UUID on `.gs2` files; BRAM files are named by that UUID so configs keep distinct battery RAM. (`a8ad06b`)
- **Custom configs in Prefs.** Custom configs live as `.gs2` files copied into Prefs on startup; Launch defaults there; empty recent-config list is seeded from distributed configs. (`bd3a75b`, `6f33a97`, `7315428`)

### User Interface

- **HUD and gamepad preferences (#139).** Menu toggles to hide HUD stats and drive icons, plus “disconnected when no gamepad.” (`78e309f`)
- **System Select / config editor polish.** Launch button; hover hints for +/Edit; restyled new/edit controls; version display; website and donate menu links. (`6d52665`, `2c19e82`, `a734321`, `e1443a0`, `235b966`, `c057046`)
- **Debugger UX.** Monitor command rewrite; scrollable debug window; buttons to toggle debug-module panes; colored shared 6502/65816 trace; GS-style `/` bank separator and 24-bit addresses; M/X width in disassembly. (`7f1e34d`, `ab94831`, `855c93b`, `b5528bb`, `1f67146`, `695f440`, `423811d`)
- **File dialog paths.** Last open/save locations tracked in `SystemSettings` instead of `Paths`. (`17175bf`)

### Bug Fixes

- **CPU / IRQ.** IRQ takes 7 cycles (was 6) with the missing phantom read on all CPU types — fixes Mad Effects 2; IRQ-pending reevaluated on reset. (`6b91d9c`, `be5c869`)
- **IIgs RAM sizing.** Correct sizing with 8MB memory expansion plus motherboard RAM (ROM 01 128K / ROM 03 1M). (`e0729c9`)
- **IWM / floppy.** Correct drive-enable model, empty-drive sense, and LSS clocking (#137). (`3d4efff`)
- **ADB / mouse.** ADB mouse cursor read from Event Manager bank globals (#135); ROM 03 mouse tracking fixed. (`d36c06c`, `90afdeb`)
- **Game controller / Joyport.** Floating GC switch behavior when no pad is connected (#143); Joyport suspend timing after reset; multi-gamepad startup fix. (`d79be3c`, `0e60636`, `5bd804a`, `cf94661`)
- **Ensoniq.** Round of DOC / SoundGlu fixes for misbehaving titles. (`6eefad5`)
- **Video soft switches.** Fixes to pass vsync and vidmodes tests (II+ / IIe solid; some GS switches still tentative). (`829bd5e`, `0d95d93`)
- **`.2mg` images.** Fixed offset error. (`ba91cf6`)
- **Host FST.** Fixed use-after-free in upstream `host_fst.c`. (`5bd8570`)
- **Trace / debugger.** Wrong effective address on `LDA [d,X]` fixed with an explicit R/W flag in the trace record; gamepad debug output no longer hardcodes `gps[0]`. (`9420cac`, `a359889`)

### Internals

- **BreakpointTable.** Dedicated class for breakpoint management in the debugger. (`16066ec`)
- **Default slotting.** Clock included by default on Enhanced IIe for A2Desktop; unenhanced IIe description corrected (no clock). (`b693acb`, `c95348f`)
- **Code cleanup / reuse.** Game-controller readability refactor; 6502/65816 trace sharing; misc dead-API and cleanup passes. (`cba9c84`, `1f67146`, `a73d3e3`, `80e02e1`)
- **Test tooling.** Python scripts for Ensoniq regression titles; arrow scancodes for input coverage. (`5283908`, `82ddc93`)
- **Docs / agent notes.** Host FST and driver docs, networking/SSC notes, expanded agent instructions. (`e1f62d6`, `d948aad`)

## 2026-05-19

Covers commits from 2026-05-01 through 2026-05-19.
```
### Features

- **3.5" floppy / WOZ support and IWM2 rewrite.** Added true 3.5" floppy WOZ read/write alongside the existing 5.25" path, with a major IWM2 rewrite that unifies the 3.5/5.25 floppy API. All WozTestImage test cases now boot and play. 3.5 writeback to WOZ and BLK images is complete; `.po` imports correctly into the internal WOZ representation. Head and read pointers gained 16× resolution, with `fast_forward` advance calculated from the mounted WOZ image (#115). Mount-time tests reject images incompatible with the target drive. (`91750ce`, `479c20d`, `13dd7bb`, `f34ea82`, `e0c6f15`, `7429b17`, `93a1539`, `29c6389`, `25be9e0`, `f3c834f`, `5d88290`)
- **Floppy source reorg and nibblizer refactor.** Moved all WOZ floppy code into `src/devices/floppy/` as its own library; eliminated the old `diskii_fmt` path in favor of `woz_nibblizer` classes; deleted legacy IWM, `ndiskii`, and `Floppy525` implementations; flattened the class tree by removing the redundant `FloppyDrive` wrapper. (`.nib` images are now read-only — lossy FF-as-8-bit conversion works for read but cannot be written back safely.) (`96539fa`, `913920d`, `77a89c2`, `77496fc`, `53bf070`)
- **BazFast hard drive (formerly pdblock3).** Renamed pdblock3 to BazFast. Added `.pmap` ("partition map") file support for mounting multiple volumes at once; `StorageDevice::mount` now accepts an array of `media_descriptor`. All 10 SmartPort units are registered. (`7f7091f`, `dc2b3b7`, `de8d525`, `2843e3f`, `9eda065`)
- **Drives HUD / Control Panel overhaul.** New AppleDisk 3.5 and HD20SC button types with matching atlas assets; `DrivesOSD` uses a height-efficient layout grid. Drive type is stored in each button so the HUD composes correctly — IIe and later show the AppleDisk icon, II+ and below show Disk II; a lone HD drive is centered. (`eae604e`, `ae9803b`, `2642468`, `5f10110`, `1014c86`, `a39151c`, `695a560`)
- **Modal dialog stack.** Implemented a modal dialog stack with window-centering; quit flow moved to a `QuitModal` that can chain into dirty-disk-save dialogs; dirty-disk save logic extracted into its own modal subclass, removing several layers of indirection from the main app event loop. (`9647640`, `bdbe63b`)
- **CLI platform auto-launch.** Added `-p PLATFORM` to launch directly into a configured platform and auto-quit when the window closes (#113). (`4f8b9d7`)

### User Interface

- **Debugger.** Enter/exit debug window is now bound to F10 to avoid conflicting with emulated keyboard layouts. (`5707dd2`)
- **System select.** Reduced CPU burn during the system-select screen by updating only when mouse-related events occur. (`90dc139`)
- **Drive activity indicator.** Active-after-access timeout restored to 1 second. (`1014c86`)

### Bug Fixes

- **Floppy / IWM2.** Fixed all known issues with the new floppy code and IWM2; see `IWM.md` and `Woz.md` for details. (`13dd7bb`)
- **Build.** Fixed a Windows build issue. (`68f1a45`)

### Internals

- **Disk controller API.** Controllers now expose `read`/`write` (instead of `read_cmd`) and take the register value rather than the full memory address. (`d1b61c1`, `eb3961f`, `ed6a946`)
- **Mount plumbing.** Added `PMap` utility class and extended `mount.cpp` for multi-volume BazFast mounts. (`dc2b3b7`)
- **Docs / notes.** Expanded `IWM.md`, `Woz.md`, and `Storage.md`; added Phasor card notes; updated Linux AppImage build instructions and copyright message. (`e21ea46`, `9eda065`, `bbce706`, `b3fd897`, `3e57e22`)

## 2026-04-30

Covers commits from 2026-03-25 through 2026-04-30.

### Features

- **WOZ disk image support (read + write).** Added full support for WOZ 1.0 / 2.0 disk images, including an internal floppy representation in WOZ format and a new `ndiskii_woz` device wired up for Apple IIe testing. Writing is now working and tested: disk-speed tests are correct, the vast majority of WOZ Test Suite images boot/work correctly, Locksmith can bit-copy a disk, and Copy II Plus can block-copy a disk without errors. Added the ability to write the internal WOZ image back out to the original block format. (`0a61790`, `02af752`, `b040e55`, `cc8ee63`)
- **`.img` disk image suffix support.** `.img` files are now accepted and treated the same as `.hdv`. (`98a5df5`)
- **Mockingboard 2.0 rewrite.** Mockingboard emulation was effectively rewritten: the 6522 and AY8910 are now broken out into their own classes, a new top-level Mockingboard class wraps them, and the C0xx interface layer is now a thin C-like shim. Added an L/R-to-mono decoupler that fixes chiptune phase-cancellation problems. The new implementation switches to cycle-by-cycle 6522 emulation and now passes all `mb-audit` 6522 tests (#94), including T1/T2 timer behavior validated against `irqtimetest` and the GS-IRQ test. (`abdc694`, `3a44ad5`, `7ef7f63`, `495370d`, `f749490`, `5be06ab`, `af14fff`)
- **Audio decorrelation.** New audio decorrelation feature in the `AudioSystem`, integrated with the AY8910s and exposed as a Settings menu toggle; ~5ms decorrelation was found to work well in practice. (`5d4e5b3`, `8631ef1`)
- **New Video Scan Generator (VSG) pipeline.** Introduced a new video model with `VSG_Comp`, `VSG_RGB`, and `VSG_Intf` classes, a new `FrameVSG` frame type, a small ring-buffer utility for HGR pixels, methods for multi-pixel insertion, and a companion `vpp2` test app. The render interface now takes a new VSG frame, GuS colors were replaced with Renée colors, and a 24-bit color cache keyed off the 12-bit values was added. (`52ea2a6`, `30be13c`, `7884597`, `64c729f`, `bdc21ef`, `9ff95d5`, `abb8e44`, `83e0d1d`, `56779f3`)
- **CPU event timer.** Added an `EventTimer` inside the IIe `NClock` with a minimal schedule/cancel API, used by the Mockingboard and by the computer to track reset assert/deassert times for a game-controller joyport fix. (`9659824`, `55583eb`, `ce1cdba`)
- **LORES7M display mode.** Implemented the LORES7M mode along with correct reset semantics in the display and game controller for the AN[0-3] switches and DBLRES. (`2479694`)
- **C021 register support.** Added (provisional) support for the C021 register and reimplemented the full-frame video update as a 17030-cycle loop. (`a975352`)
- **Full video register reset states.** Implemented all known video-register reset states for both //e and IIgs. (`4400238`)

### User Interface

- **Menu / input controls**
    - Right mouse button now temporarily accelerates the emulator to 14 MHz, with a matching on/off menu toggle. (`40f7819`, `aad9fe6`)
    - `INS` key triggers the same temporary speed-up as the right mouse button. (`578aa4d`)
    - Middle mouse click now toggles mouse capture (#109). (`4e149e5`)
    - Added "scrolly momentum" to scrolling UI. (`84fad77`)
- **Debugger UX**
    - Added buttons for step functions and reorganized the debugger layout. (`c30ced6`)
    - "Step over" on a non-`JSR`/`JSL` now behaves the same as single-step. (`6db8f03`)
    - Audio device info is now shown at the bottom of the debug view. (`5b59269`)
    - Display debug now shows hcounter/vcounter in hex. (`3bff817`)
    - Added a keyboard debug hook. (`96b9633`)
- **Keyboard handling**
    - Any code path that checks for a key-down now consumes the matching key-up, preventing leakage into the emulated keyboard. (`7c6629a`)
    - Reimplemented AKD (Any Key Down) by counting non-modifier key-up/key-down events. (`955d498`)
- **Disk mount feedback.** On mount failure, a user-visible heads-up message is now shown. (`1dfd029`)
- **Fullscreen rendering.** Fixed fullscreen; dropped `SDL_RenderSetScaleMode` in favor of rendering directly to the calculated window rect, with a new rect-calculation method that scales correctly for tall fullscreen. Also added a fake border area for Videx so it composes correctly. (`03e2ee7`, `1f05ec5`)

### Bug Fixes

- **CPU / 65816**
    - Fixed the same bad STA (ZP),Y phantom-address calculation on the 65816 that was previously fixed on the 6502. (`282d43d`)
    - Fixed a double-add in the (ZP),Y phantom read. (`f85562d`)
    - Fixed placement of the P-bit write in `RTI` on both 65816 and 6502. (`9372901`)
    - Fixed cycle-count errors for `dp,x`, `REP`/`SEP`, `PLD`/`PHD`, and `XBA` (validated against `textfunk` and `videomodes.po`). (`9987d17`)
    - `PEA` is 3 bytes, not 2. (`2c4c903`)
    - More accurate CPU interrupt handling: tightened up when IRQ fires and when IRQ-in is sampled; `irq_asserted` is now a `bool`. (`0ad763c`, `d8c5d56`)
- **Disk II / floppy**
    - Fixed a 525 floppy bug where the disk would sometimes load corrupted. (`8a5ff65`)
    - More thorough init/cleanup of variables on disk mount (remount). (`d4bf550`)
    - Odd reads now return floating bus. (`4a27e54`)
- **Soft switches / video**
    - Fixed broken `C01C` (page2 soft-switch status). (`3fc46e5`)
    - RGB display: Fixed double lores color selection on the aux byte. (`5f098aa`)
    - Fixed IIgs lores (was broken); IIgs does not force `C05E`. (`ae7c014`)
    - Screen capture was inadvertently scaling Videx output. (`9dd3964`)
    - Fixed the screen-grab path again. (`052d674`)
- **Mockingboard / 6522 / AY8910**
    - `IRA` is now set to `$FF` on reset and during bus cycles when inactive, reflecting Mockingboard pull-up behavior (passes all `mb-audit` tests). (`af14fff`)
    - Don't try to disassemble the `$C400` space (hack to stop stepping through Mockingboard ROM). (`8417765`)
- **Build**
    - Fixed Windows build issues. (`5790c4b`, `1428de8`)

### Internals

- **DiskII WOZ controller refactor.** Introduced a `sequencer_state` for LSS `READSHIFT` behavior, refactored `READSHIFT`/`READLOAD` handling, improved `data_register` updates, and added extensive comments on bit-cell accumulation and non-destructive reads. (`003ee45`, `f6b323c`)
- **Debug tooling.** Added DiskII and Floppy525 debug output and a method to directly `printf` a `DebugFormatter`; added a video-cycle callback queue; moved the debug emitter into the clock and fixed `ram_refresh` timing. (`492dff0`, `b54f0dd`, `ddb64c3`)
- **Clock / event timer plumbing.** `NClock` became a forward declaration where possible; it now uses the `EventTimer` internally; the IRQ trigger cycle number is cached for debug. (`da3285c`, `55583eb`, `9659824`)
- **Test harness.** Improved the test harness, added 6522 regression tests, added a 65816-specific cycle test and fixed cycle-delta display, and disabled tests that are no longer used. (`680896d`, `495370d`, `76d84c3`, `36f395e`)
- **Build / dependencies.** imgui source is now included directly in-tree instead of relying on a system-provided library; CMakeLists always copies resources on build to avoid stale files; `pdblock3` ROM updated to jump back into `SLOOP` so other devices get a chance to boot. (`9786602`, `0728ef6`)
- **Slow-cycle / Mega II timing.** Added a couple of missing `slow_cycle` cases for Mega II access. (`d727e78`)
- **Video pipeline plumbing.** Video no longer calls back out to clear page2 (it handles it itself); page2 is now cleared directly on reset; fixed placement of hsync/vsync and emission of blank cycles. (`f548d4a`, `bb6c771`, `e3cac80`, `8605944`)
- **Dead code / cleanup.** Multiple large passes of dead-code removal and cleanup, including removing the `full_frame_redraw` flag, the `vid_timer`, unused variables, and the deprecated pre-split Mockingboard class; dropped `scale_x/y` from `VideoSystem`; miscellaneous tidy-ups. (`c11203e`, `504df75`, `0dd5820`, `26d039f`, `cfffd4c`, `f016952`, `6454450`, `e8546d3`, `dbe8bf4`, `88f2339`, `5e38fc4`, `48719f9`)
- **Misc / docs / notes.** Docs added for `.img` files and the virtual modem; various notes files committed. (`625e49c`, `8567ace`, `d4affc3`, `8917833`, `acacf59`, `66f5052`, `5ae6d71`, `1d7d784`, `19e3a69`, `7f5d73f`)
- **Submodule debug integration.** Tied in submodule debug and suppressed `generate_frame` when in step mode. (`011d012`)
