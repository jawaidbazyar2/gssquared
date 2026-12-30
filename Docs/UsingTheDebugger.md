# Using the Debugger

GSSquared includes a built-in debugger for inspecting CPU execution, memory, video pages, and device state while the emulated Apple II is running. It is intended for diagnosing emulator behavior, reverse-engineering software, or stepping through code you are developing for the guest machine.

The debugger opens in a **separate window** from the main display (desktop builds only — it is not available in the web/Emscripten build).

For automated control from scripts or external tools, start the emulator with [`--debug PATH`](CommandLine.md) and use [gs2debug — Python API for agents](gs2debug.md). An external **Go MCP sidecar** (not in the app bundle) exposes the same protocol to LLM hosts — see [McpServer.md](McpServer.md). Developer design notes live in [Debugger.md](Debugger.md); wire-format details are in [DebugProtocol.md](DebugProtocol.md).

---

## Opening and closing the debugger

| Method | Action |
| --- | --- |
| **F10** | Toggle the debugger window open or closed (works from the main emulator window or from the debugger window itself) |
| **OSD → Debug button** | Move the mouse over the main display to reveal the hover controls on the left; click **Debug** |

When you close the debugger window (F10 or the window close button) while the CPU is in single-step mode, execution resumes at full speed automatically.

---

## Window layout

The debugger window is resizable. Use the tab buttons at the top to show or hide panes; the window grows or shrinks horizontally as you open and close panes.

| Tab | Purpose |
| --- | --- |
| **Trace** | Instruction history, CPU registers, run-control buttons, and forward disassembly while stepping |
| **Monitor** | Text command line (Apple Monitor–style) with scrollable output |
| **Watch** | Live hex dumps of watched memory ranges plus optional device diagnostic panels |
| **Video** | Static thumbnails of guest video memory decoded as text, lo-res, hi-res, double hi-res, or SHR |

At least one pane is always visible. **Trace** is shown by default when you first open the debugger.

---

## Execution control

The debugger distinguishes **full-speed run** from **single-step mode**. Most run-control actions only apply while the CPU is in single-step mode (after you have stepped at least once, or after a breakpoint stops execution).

### Toolbar buttons (Trace pane)

These appear in the upper-right when the Trace pane is open:

| Button | Action |
| --- | --- |
| **>** | Step into — execute one instruction |
| **^** | Step over — if the current instruction is `JSR` / `JSL` / `JML`, run until control returns; otherwise same as step into |
| **>\|** | Step out — run until the next `RTS` / `RTL` |
| **>>** | Continue — resume full-speed execution |
| **Scanner** | Toggle the main window between a static snapshot and the partially scanned frame |

### Main-window display while stepping

With **Scanner** off (the default), the main window shows a snapshot of video memory using the current display soft switches. Use this view to see a screen write immediately. Flashing text continues to blink while the CPU is stopped.

Click **Scanner** in the Trace toolbar to see what the video hardware has read so far. The button lights up when selected. By default, at vertical sync the completed frame dims to half brightness. Each new scan replaces dim pixels with fresh ones. A write behind the scanner becomes visible on its next pass. Flashing text follows emulated frames in this view.

The [debug protocol](DebugProtocol.md) shares this button's setting.
`GET_SCANNER` reports availability and dimming. `SET_SCANNER` can disable
dimming for undimmed captures. The setting persists across steps and
continues. `VIDEO_PNG` includes the stopped raster without position markers.

White markers with black outlines show the next scanner position. The top and bottom markers span one video cycle. The left and right markers identify the scanline. During offscreen blanking, each marker stays at the nearest visible edge. The markers follow scanner timing, so monitor phase shifts can displace the displayed pixels relative to them.

Switching views or repainting a stopped machine leaves guest timing and interrupt flags unchanged. If you switch between RGB and composite partway through a scan, the current decoder finishes the frame. The new decoder takes over at the next emulated vertical sync.

For IIgs Super Hi-Res, choose RGB or an RGB-backed IIgs monitor mode. The legacy composite decoder cannot display SHR and the Scanner button is dimmed in that combination.

### Keyboard shortcuts (debugger window focused)

| Key | Action |
| --- | --- |
| **Space** | Step one instruction (enters single-step mode) |
| **Return** | Continue (full speed) |
| **O** | Step over |
| **R** | Step out |
| **T** | Toggle instruction tracing on/off |
| **B** | Toggle display of raw opcode bytes in the trace |
| **Up / Down** | Scroll the trace one line |
| **Page Up / Page Down** | Scroll the trace one page |
| **Home / End** | Jump to oldest / newest trace entries |
| **Alt+Left / Alt+Right** (macOS: **Cmd+Left / Cmd+Right**) | Jump to oldest / newest trace entries |
| **F10** | Close (or open) the debugger window |

Sound is muted while the CPU is in single-step mode.

---

## Trace pane

The Trace pane is the primary view for “what did the CPU just do?”

### Register bar

Below the status line, a compact register display shows the current CPU state:

- **6502 / 65C02** — `PC`, `A`, `X`, `Y`, `SP`, flags (`N V - B D I Z C`), emulation flag, and IRQ state.
- **65816** — `PB/PC`, `DB`, `DP`, `A`, `X`, `Y`, `SP`, flags (`N V M X B D I Z C`), emulation flag, and IRQ state.

The `M` and `X` flag columns reflect the current accumulator/index width on the 65816.

### Instruction log

Each traced instruction appears on one line with columns for cycle count, registers, program counter, opcode bytes (optional), mnemonic, effective address, access direction (`R`/`W`), data byte, and an optional symbol label.

- **Tracing** is **on by default**. **Settings → Debug → CPU Trace** sets the default for new sessions; press **T** in the debugger to disable recording new entries (useful if you only care about breakpoints and want less overhead).
- Press **B** to hide or show raw opcode bytes (`B)ytes: ON/OFF` in the status line).
- Scroll backward through up to 100,000 retained instructions.

When you are in **single-step mode**, up to ten lines of **forward disassembly** appear below the executed trace. The next instruction to run is highlighted. Forward disassembly assumes straight-line execution (branches are not taken).

### Breakpoint stops

When an enabled breakpoint fires (or a `BRK` instruction executes), the emulator switches to single-step mode and stops with the program counter on the stopping instruction. Data and I/O breakpoints stop immediately after the triggering access.

Breakpoints remain active even when the debugger window is closed, as long as they were set and not cleared.

---

## Monitor pane

The Monitor pane provides a command line at the bottom of the pane. Click the input area, type a command, and press **Enter**. Previous commands are recalled with **Up** and **Down** while the input field is focused. After a command runs, the pane jumps to the newest output.

Type **`help`** for a summary of commands. Addresses use **`BB/AAAA`** bank/offset form on the Apple IIgs (bank is sticky across commands). On 8-bit machines, or to continue working in the same bank, a bare hex address such as `0400` is enough.

### Inspecting and changing memory

| Command | Example | Description |
| --- | --- | --- |
| *address* | `C000` | Read one byte |
| *address*:*values* | `2000:AA 55 CC` | Write bytes |
| *range* | `2000.201F` | Hex dump (16 bytes per line with ASCII) |
| `set` | `set 2000 FF 00` | Write bytes (alternate syntax) |
| `move` | `move 1000.100F 2000` | Copy a range to a new address |

### Breakpoints

| Command | Example | Description |
| --- | --- | --- |
| `bp` | `bp C000.C0FF` | Set execution breakpoint on a range |
| `bp` | `bp` | List all breakpoints |
| `bpd` | `bpd C000 w` | Data breakpoint (read `r`, write `w`, or `rw`) |
| `bpi` | `bpi C010 rw` | I/O breakpoint ($C0xx region) - Matches I/O from any bank |
| `bpr V` | `bpr 100` | Start of scanline 100 |
| `bpr V H` | `bpr 100 35` | Horizontal cycle 35 on scanline 100 |
| `bpr * H` | `bpr * 35` | Horizontal cycle 35 on every scanline |
| `nobp` | `nobp 3` | Remove breakpoint by id |
| `nobp` | `nobp C000` | Remove execution breakpoint at address |

Raster coordinates use **decimal** scanner positions including blanking. V ranges from 0 to 261 (NTSC) or 311 (PAL). H ranges from 0 to 64. The CPU finishes the instruction that crosses the target. The monitor shows both the trigger and stop positions, which can differ by several cycles. Continue waits for the next crossing.

### Disassembly

| Command | Example | Description |
| --- | --- | --- |
| `list` / `l` | `l C000` | Disassemble from address |
| `l` | `l` | Continue disassembly from last position |
| `m` | `m 16` | Set assumed **M** flag width for disasm (8 or 16) |
| `x` | `x 8` | Set assumed **X** flag width for disasm (8 or 16) |

### Memory watches

| Command | Example | Description |
| --- | --- | --- |
| `watch` | `watch 40.4F` | Watch a memory range (opens the Watch pane) |
| `watch` | `watch` | List watches |
| `nowatch` | `nowatch 2` | Remove watch by id |

Watched regions refresh every frame in the Watch pane as hex + ASCII.

### Card memory

A card can have memory that the Apple does not see. These commands show it by name:

| Command | Example | Description |
| --- | --- | --- |
| `dump` | `dump` | List the memories of the installed cards and their ranges |
| `dump` | `dump "name" 00/0400.041F` | Display card memory as hex + ASCII |
| `watch` | `watch "name" 00/0400.040F` | Watch card memory in the Watch pane |
| `list` | `list "name" 0100` | Disassemble the program of a card's processor |
| `list` | `list "name"` | Continue that disassembly |

Addresses have the bank/offset notation of Apple memory. Give the bank, or the command uses the last one. A read does not change the card. `watch` lists both kinds of watch, and `nowatch id` removes either kind. Breakpoints and the Trace pane are for the Apple's CPU.

### Files and symbols

| Command | Example | Description |
| --- | --- | --- |
| `load` | `load "file.bin" 2000` | Load a binary file into memory |
| `save` | `save "out.bin" 2000.2FFF` | Save a memory range to a file |
| `trsave` | `trsave "trace.bin"` | Save the current CPU trace ring buffer to a file |
| `sload` | `sload "labels.lbl"` | Load cc65/ca65 symbol labels |
| `slookup` | `slookup C000` | Look up a label for an address |
| `sclear` | `sclear` | Clear loaded symbols |

Label files use ca65 listing format (`al` lines), for example:

```
al C000 .Main
al C010 .Loop
```

Loaded labels appear in the Trace pane’s label column when addresses match.

### Memory map (IIgs / bank-switched systems)

| Command | Example | Description |
| --- | --- | --- |
| `map` | `map` | Show MMU read/write mapping for common pages |
| `map` | `map E0 E1` | Show mapping for a page range |

### Device diagnostic panels (Watch pane)

| Command | Example | Description |
| --- | --- | --- |
| `debug` | `debug "display"` | Enable a named diagnostic panel |
| `debug` | `debug` | List active panels |
| `nodebug` | `nodebug "keyboard"` | Disable a panel |

You can also toggle panels with the buttons at the top of the Watch pane. Available panels depend on the emulated platform and installed devices. Common names include:

| Panel | Typical platform | Shows |
| --- | --- | --- |
| `display` | All | Soft switches, video mode state |
| `iiememory` | Apple IIe | IIe memory configuration |
| `mmugs` | Apple IIgs | IIgs memory map |
| `keyboard` | All | Keyboard strobe / modifier state |
| `diskii` | With Disk II | Drive phase, track, motor |
| `mockingboard` | With Mockingboard | 6522 / AY register snapshot |
| `phasor <slot>` | With Phasor | VIA registers and both speech sockets |
| `softcard` | With Z-80 SoftCard | Z80 speed, registers and the next instructions |
| `scc8530` | Apple IIgs | Serial chip registers |
| `es5503` | Apple IIgs | Ensoniq DOC state |
| `clock` | All | Emulator cycle counters / speed |
| `ss-z180` | With Second Sight (with Z180) | Firmware, Lattice chip, host latches and capture state |
| `z180` | With Second Sight (with Z180) | Registers, MMU, DMA, interrupts and the next instructions |
| `oti087` | With Second Sight (with Z180) | Oak video mode, resolution, display start and raster timing |
| `bt481` | With Second Sight (with Z180) | RAMDAC format, masks, indexed palette and overlay colors |

### Video thumbnails (Video pane)

| Command | Example | Description |
| --- | --- | --- |
| `video` | `video hgr1` | Add a preset thumbnail |
| `video` | `video hires E0/8000 ntsc` | Add with decode mode, address, render mode |
| `video` | `video` | List active views |
| `novideo` | `novideo 2` | Remove view by id |

**Preset names:** `text1`, `text2`, `80text1`, `80text2`, `gr1`, `gr2`, `hgr1`, `hgr2`, `dhgr1`, `dhgr2`, `shr`

**Decode modes:** `text40`, `text80`, `lores40`, `lores80`, `hires`, `hires_ns`, `dhgr`, `shr`

**Render modes:** `mono`, `ntsc`, `rgb` (ignored for SHR)

In the Video pane, each thumbnail has buttons to cycle decode and render mode, an address field (`BB/AAAA`, press Enter to apply), and **x** to remove the view. Thumbnails are static snapshots (not cycle-accurate) and use 1× horizontal by 2× vertical scaling to approximate Apple II pixel aspect ratio.

### Cycle-accurate display (main window)

While you debug, keep in mind that GSSquared gives you **two different ways to see video**:

| View | Where | How it works |
| --- | --- | --- |
| **Main emulator window** | Behind the debugger | Use **Scanner** in the Trace toolbar to inspect the partially scanned frame |
| **Debugger Video pane** | Thumbnails in the debugger | **Memory snapshot** — decodes guest RAM now, ignoring beam timing |

Use the **Video pane** to compare memory pages. Enable **Scanner** to see when a mid-scanline soft switch takes effect.

**Speed setting matters.** Use fixed clock rates (especially 1 MHz), not Ludicrous Speed, when debugging raster effects.


**Beam counters** — enable the Watch pane **`display`** panel (`debug "display"`) for H/V position, soft switches, and VBL/HBL flags.

---

## Typical workflows

### Stop on a known address

1. Open the debugger (**F10**).
2. Open the **Monitor** tab.
3. Enter `bp C000` (or your target address/range).
4. Press **Return** in the Trace pane (or click **>>** then step once) to run at full speed.
5. When the breakpoint hits, inspect registers and the trace, then **Space** to step.

### Watch a variable or buffer

1. `watch 0300.030F` in the Monitor.
2. Open the **Watch** tab to see live hex.
3. Run or step; the dump updates each frame.

### Inspect a hi-res screen page

1. `video hgr1` or click the **hgr1** preset in the **Video** tab.
2. Change decode/render with the per-view buttons if needed.
3. Adjust the base address if the program uses a non-standard page.

### Debug with cc65 symbols

1. Build your project with ca65 so it emits a `.lbl` file.
2. In the Monitor: `sload "MyProject.lbl"`.
3. Trace and disassembly lines show symbol names where addresses match.

---

## Trace file on exit

When **Settings → Debug → Write Trace File on Exit** is enabled (off by default; stored as `debug.save_trace_on_exit` in `system_settings.toml`), quitting emulation or exiting the application while a machine is running saves the instruction trace ring buffer to a binary file named **`gssquared-trace.bin`** in your documents folder. The file contains raw `system_trace_entry_t` records for offline analysis.

To save the trace buffer mid-session, run `trsave "filename"` in the Monitor pane, or use the external debug protocol (`GET_TRACE`) for scripted capture.

---

## External debug protocol (optional)

Launch GSSquared with a Unix domain socket to allow external tools to pause, step, read memory, load a host file into memory (`LOADMEM` / `load_mem`), set breakpoints, inject keystrokes, and more — without using the debugger UI:

```bash
./build/GSSquared --debug /tmp/gs2.sock -p 3
```

On **Windows 10+**, `--debug` uses AF_UNIX sockets the same way (for example `GSSquared --debug C:\Temp\gs2.sock -p 3`).

See [gs2debug.md](gs2debug.md) for the Python client and examples. The UI debugger and the socket protocol can be used at the same time.

---

## Limitations and tips

- **Web build** — The debugger window is not supported in the browser build; use the desktop application for interactive debugging.
- **Performance** — Opening the debugger window or enabling breakpoints adds per-instruction checking during full-speed run. Tracing every instruction also has a cost; turn tracing off (**T**) if you only need breakpoints.
- **Step over / step out** — Only work while already in single-step mode (after **Space** or a breakpoint stop).
- **Forward disassembly** — Shown only in single-step mode; does not follow branches.
- **Video pane** — Thumbnails decode guest RAM in place (instant memory snapshot). For cycle-timed effects, see [Main-window display while stepping](#main-window-display-while-stepping).
- **Audio** — Stepping mutes audio output for that frame; Mockingboard-heavy titles may behave differently with the debugger open.
