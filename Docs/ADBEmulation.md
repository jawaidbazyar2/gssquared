# Firmware-driven Apple IIgs ADB emulation

**Design proposal.** Run the Apple ADB controller firmware in a dedicated, batched Mitsubishi M50740/M50741 interpreter. Model the signals the firmware observes at its pins. Keep keyboard and mouse behavior at the ADB transaction level.

[ADB.md](ADB.md) describes the original high-level approach. Today the [KeyGloo class](../src/devices/adb/ADB_Micro.hpp) combines the register interface, controller behavior, input devices and emulator conveniences. Keep that implementation available as a selectable fallback and regression reference during development. Only one implementation should consume input and drive host interrupts at a time.

## Hardware boundaries

```text
65816  <-->  IIgs MMU  <-->  KeyGloo (KeyGLU registers and IRQs)
                                    |
                            P0 data, P2 select/strobe
                                    |
IIgs VBL  ------> /INT   M50740 or M50741
                          P3.3 out   P2.7 in   /CNTR in
                              |         |         |
                         -----+---------+---------+----- ADB data
                                      |
                          ADB command decoder and
                          timed response generator
                               |             |
                          ADB_Keyboard   ADB_Mouse
                               |             |
                           Emulator input events
```

The firmware handles device discovery, polling, keyboard translation, modifiers, repeat, mouse processing and IIgs commands such as SendInfo and ReadMicroMem. KeyGloo implements the hardware effects of register accesses. The ADB bus converts pulses to device transactions and responses back to pulses. Neither input device needs a CPU or its own serial decoder.

## Microcontroller

Use one self-contained object for the M740 interpreter, RAM, ROM, ports, timers, interrupt controller and local cycle count. Keep IIgs wiring outside it so tests can supply pin transitions without starting the emulator.

| IIgs | Chip | Physical ROM | Firmware image |
|---|---|---|---|
| ROM 00/01 | M50740 | 3 KiB at \$1400–\$1FFF | [ROM 01](../assets/roms/cards/keyglu/rom01-adb-341s0345.bin) |
| ROM 03 | M50741 | 4 KiB at \$1000–\$1FFF | [ROM 03](../assets/roms/cards/keyglu/rom03-adb-341s0632-2.bin) |

Keep a 16-bit PC and mask physical accesses with `address & 0x1FFF`. The ROM 03 reset vector contains `$F000`, mapping to physical `$1000`. ROM 01 starts at `$1400`. Both images begin with `LDX #$5F` and `TXS`, placing the stack at the top of the 96 bytes of RAM.

| Physical address | Contents |
|---|---|
| `$0000–$005F` | RAM, including the page-zero stack |
| `$00D0–$00DF` | Four-bit R ports |
| `$00E0/$E1`, `$00E2/$E3`, `$00E4/$E5`, `$00E8/$E9` | P0 through P3 data and direction register pairs |
| `$00F9–$00FB` | Shared prescaler for timers 1 and 2, then their counters |
| `$00FC–$00FD` | Timer X prescaler and counter |
| `$00FE–$00FF` | Interrupt and timer control |
| `$1FF4–$1FFF` | Six little-endian vectors in ROM |

Leave unimplemented regions distinct from RAM. Verify unmapped reads, port pull-ups and reset defaults against chip documentation or hardware traces.

### Interpreter and interrupts

Use [base_6502.cpp](../src/cpus/base_6502.cpp) as a reference for common operations. Its CPU templates assume an Apple II MMU, host clock advancement, caches and host interrupt sampling. A dedicated opcode dispatcher avoids introducing those dependencies into the controller. Share arithmetic helpers only where flags and results agree.

- Implement M740 opcode assignments and documented cycle counts. For example, `$12` is CLT, `$32` is SET and `$3C` is LDM immediate to zero page. Include accumulator and zero-page bit operations, special-page calls and indirect calls.
- Preserve status bit 5 (T) across stack operations. With T set, ADC, AND, CMP, EOR, LDA, ORA and SBC use the zero-page byte at X in place of A. Charge the extra cycles for each operation. Indexed loads also have different timings from the 6502.
- Model timer reload, interrupt enables, pending requests and priority independently of the 65816 IRQ line. Timer X can count external pulses. Check stop/wake behavior and interrupt flag readback timing.
- Treat power-on, host warm reset and an ADB bus reset as separate events. The IIgs asserts MCU reset at power-on. Preserve MCU state across a host warm reset and test the firmware's use of RAM byte `$51`.

| Priority, highest first | Vector | Source |
|---|---|---|
| 1 | `$1FFE` | Power-on reset |
| 2 | `$1FFC` | /CNTR, ADB data |
| 3 | `$1FFA` | Timer X |
| 4 | `$1FF8` | Timer 1 |
| 5 | `$1FF6` | Timer 2 |
| 6 | `$1FF4` | /INT, IIgs VBL |

Both supplied images point all five non-reset vectors at a common handler, `$14DC` on ROM 01 and `$F13E` on ROM 03. Check vector selection with a synthetic ROM that gives each source a distinct target.

## Timing and batching

Use [NClock](../src/NClock.hpp)'s C14M rail as elapsed system time. Only the host advances it. The ADB subsystem catches up to a supplied timestamp on the same thread, independently of 65816 speed.

| Signal | Nominal NTSC rate | C14M ticks per period |
|---|---:|---:|
| C14M | 14.31818 MHz | 1 |
| CREF at MCU clock input | 3.579545 MHz | 4 |
| M740 execution cycle | 894.886 kHz | 16 |
| Timer prescaler input in internal clock mode | 223.722 kHz | 64 |

One 912-tick scanline spans exactly 57 MCU cycles. Keep timestamps in C14M ticks and charge 16 ticks per CPU cycle. Preserve the clock phase across calls. With a common epoch, the cumulative cycle target is `(now - epoch) >> 4`. Rounding each batch independently would lose time during frequent polling.

Run whole instructions with documented timing. Start with instruction-boundary I/O and refine individual accesses only if traces show a need. Keep timer and ADB edge deadlines local, avoiding a global event for every serial transition.

1. Advance local peripherals in timestamp order up to the next instruction boundary or synchronization target, whichever comes first. Latch intervening edges even if the line returns to its original level.
2. At an instruction boundary, sample eligible interrupts, then execute an interrupt entry or instruction. Recompute deadlines when a port or timer write changes them. A stopped core can skip to the next relevant wake event.
3. Carry instruction overshoot into the next call. If an instruction finishes beyond the target, defer externally visible effects until their timestamp. Cycle debt alone cannot prevent an early KeyGloo write.
4. Use a deterministic order for simultaneous events. Initially process pending local effects through tick T before applying an incoming host access at T. Test that repeated synchronization at T is idempotent.

### Host synchronization points

- In [keygloo.cpp](../src/devices/adb/keygloo.cpp), catch up **before both reads and writes**. For a command written at T, run the firmware through T with the old latch contents, then publish the command. A later status read sees only work completed by that read.
- Catch up before changing VBL, reset or external input state. This prevents the firmware from seeing a newly queued key during earlier polling.
- Start with one recurring C14M event per scanline for background progress. The [host batch loop](../src/gs2.cpp) dispatches events between batches.
- Measure host IRQ latency. An IRQ first discovered during catch-up cannot interrupt instructions the host has already executed. One scanline is an initial performance experiment, not an accuracy guarantee. Schedule predictable deadlines earlier and shorten the quantum where measurements require it. The conservative batch calculation budgets 128 C14M ticks per worst-case instruction. A 912-tick timer therefore caps a batch at seven instructions, even in fast RAM.

In IIgs Ludicrous mode, [the clock](../src/NClock.hpp) retains the conservative frame, video and CPU limits. [The CPU](../src/cpus/base_6502.cpp) checks C14M timers whenever a clock tick advances C14M, including slow accesses. It finishes the current instruction and returns to the dispatcher if a timer is due. Fast RAM can use a full 128-instruction batch without postponing the MCU callback. The [65816 cycle harness](../tests/harnesses/cycletest/main816.cpp) checks long batches, deadline crossings and a simultaneous register-width change.

To compare throughput, switch the IWM motor off via `$C0E8`, select status with `$C0ED` and wait for bit 5 of `$C0EE` to clear. Enable fast CPU with bit 7 of `$C036`, preserving the motor-detect bits. Run `JML $02:0800` at `$00:0800` and `JMP $0800` at `$02:0800`. Compare steady Ludicrous rates with firmware enabled and disabled after calibration. Leave ADB tracing disabled during measurement.

## KeyGloo and IIgs wiring

Retain the IIgs MMU handlers for `$C000`, `$C010`, `$C024`, `$C025`, `$C026` and `$C027`. Expose a second, MCU-facing interface for the 16 internal KeyGLU register selects. Model shared latches, status changes, acknowledgement sequences and keyboard, mouse and data interrupt conditions. Keep host integration such as paste, on-screen keys and enhanced mouse tracking outside the firmware interpreter.

| MCU connection | IIgs function |
|---|---|
| P0 bits 7–0 | Bidirectional KeyGLU data |
| P2 bits 3–0 | KeyGLU register select |
| P2 bit 4 | Active-low KeyGLU strobe |
| P2 bit 7 | Resolved ADB line input |
| P3 bit 3 | ADB output through the board driver |
| /CNTR | Resolved ADB line for interrupts and counting |
| /INT | VBL input |

Track output latches, external inputs and direction masks separately. Re-evaluate pins on direction changes as well as data writes. With P0 configured for input, present the selected register during the read strobe. With P0 configured for output, latch one write per strobe. Verify the precise sampling edge and board polarity with traces. Handle any additional board inputs, including the ROM 01 keyboard connector, separately.

The existing delayed keycode callback approximates firmware latency. Disable that approximation on the firmware path so it cannot inject a second result.

## ADB bus and devices

Model a pulled-up, open-collector data line. Each participant can pull low or release. A bit mask of low drivers is sufficient. The line is high exactly when the mask is zero. Notify P2.7, /CNTR and the decoder only when the **resolved** level changes. Releasing one driver while another holds low must produce no rising edge.

Use one protocol state machine for attached peripherals. Track the phase, last edge time, command, bit count, payload and next response transition.

- Recognize reset, attention, sync, command bits and stop. Decode the address and operation once. Distinguish reset and flush using the complete command encoding.
- For Listen, receive the data packet before dispatch. For Talk, obtain the register contents and schedule the turnaround, start bit, payload and stop. An absent device or empty report leaves the line released. Keep generated replies out of the command decoder.
- Allow an eligible device to request service by extending the low part of the stop bit. Decide this before the host releases the line. A service-request query must leave queued input intact.
- Recover to idle on malformed packets and timeouts. Test bus reset during a reply and cancel stale transitions.

Nominal timings for initial traces are 800 µs attention, 70 µs sync and 100 µs per bit. A zero holds low for about 65 µs and a one for about 35 µs. Decode with protocol tolerance windows. Generate replies from cumulative deadlines to avoid rounding drift. Verify turnaround and service-request timing against the references below.

The firmware path reuses the keyboard and mouse input queues through [ADBEndpoint](../src/devices/adb/ADB_Endpoint.hpp). The bus looks up the wire address directly. The high-level [ADB_Host](../src/devices/adb/ADB_Host.hpp) broadcasts Flush and Reset and uses different command and register conventions. Keeping its dispatch separate preserves the fallback controller's behavior. Only report bytes go onto the wire.

## Implementation and verification

### Phase 0. Firmware disassembly

The [native listing generator](../utils/adb-disasm.cpp) uses a [standalone M740 decoder](../src/cpus/m740/M740Disassembler.hpp). It follows the shared `DecodedInstruction` control targets and fall-through paths from the six vectors. The decoder stops at the supplied byte limit so instructions cannot consume vector bytes. The address column uses the firmware's logical PC for debugger lookup. The special-page JSR operand uses Parker's `\1Fxx` notation with the corresponding listing address in the comment.

| Listing | Address range | Reset | Common IRQ | ADB signal sequence | KeyGLU write |
|---|---|---|---|---|---|
| [ROM 01](adb/rom01.lst) | `$1400–$1FFF` | `$1400` | `$14DC` | `$16E7` | `$1F15` |
| [ROM 03](adb/rom03.lst) | `$F000–$FFFF` | `$F000` | `$F13E` | `$F451` | `$FF15` |

#### Editing symbols

Edit [rom01.sym](adb/rom01.sym) or [rom03.sym](adb/rom03.sym) for firmware-specific names, including RAM locations. [m5074x.sym](adb/m5074x.sym) supplies shared I/O names. Regeneration replaces the listings, so make annotations in the symbol files.

```text
47        layout_index
1B8E      translate_key
1C93-1CA2 modifier_map    # inclusive data range
1F15      keyglu_write
```

Addresses are hexadecimal with an optional `$`. Use the logical addresses shown in the listing. A single address adds a label without changing code discovery. A range identifies data and adds an ASCII preview. The generator rejects duplicate names, overlapping ranges and data that conflicts with decoded instructions. Numeric operands stay visible alongside symbolic comments. Indirect accesses identify the pointer when named, without assuming its runtime destination.

Search for `keyglu_read_command`, `keyglu_mask_status` or `adb_long_pulse` to compare corresponding routines. Names are provisional. In ROM 01, the loop at `$1C48` builds a lookup offset in steps of `$35` before the indirect read at `$1C58`. Five such blocks span `$1D00–$1E08`. The same bytes occur at `$FD00–$FE08` in ROM 03. The labels `layout_0` through `layout_4` indicate block order. A generated `table_` label marks an indexed reference whose extent is unknown. Unclassified bytes outside statically followed paths may include code.

Run the [verification script](../utils/adb-listings.py) from the repository root with Python 3 and a C++17 compiler. It builds the utility in a temporary directory, checks addresses and vectors, reconstructs the ROMs from the raw byte columns and compares regenerated text with the reference files.

```sh
python3 utils/adb-listings.py          # check without modifying files
python3 utils/adb-listings.py --exe build/adb-disasm  # check the CMake build
python3 utils/adb-listings.py --write  # regenerate both listings
```

All 256 instruction lengths were cross-checked against Neil Parker's `ADB.DISASM.TXT` from the ProDOS disk linked in [his article](https://llx.com/Neil/a2/adb.html). One addressing-mode discrepancy surfaced. The archive's packed format table selects X for opcode `$96`. The decoder follows the article's `STX zp,Y`. Neither listing reaches this opcode. No copy of the archive is required to regenerate the listings.

### Phase 1. Standalone interpreter

The [M5074x core](../src/cpus/m740/M5074x.cpp) shares its [opcode table](../src/cpus/m740/M740Opcodes.hpp) with the disassembler. It runs independently of the IIgs. The [test harness](../tests/harnesses/adbtest/m740test.cpp) compares instruction stepping with cumulative 57-cycle deadlines, including the complete page-zero contents at main-loop entry.

| Firmware | First initialization return | Timeout path | Main loop | MCU cycles at loop entry |
|---|---|---|---|---:|
| ROM 01 | `$140A` | `$1457` | `$146C` | 2,104,445 |
| ROM 03 | `$F010` | `$F056` | `$F06C` | 2,104,523 |

These are interpreter checkpoints starting at the reset vector with zeroed RAM and external input pins held low in the standalone core test. Neither firmware receives a KeyGLU reply during this test. Both time out, set defaults and enter the main loop. The totals exclude reset entry cycles and are not hardware measurements.

```sh
cmake --build build --target m740test adb_layouts adb_firmware adb_bus osktest --parallel
ctest --test-dir build -R '^(m740_|adb_|osk)' --output-on-failure
python3 utils/adb-listings.py
```

The interpreter stops at unknown instructions with the PC on the offending byte. Unmapped reads return `$FF`. Decimal arithmetic uses adjusted N/Z and binary overflow, and indirect JMP reads consecutive addresses. These choices still need hardware confirmation.

### Phase 2. Ports, timers and interrupts

The standalone [pin interface](../src/cpus/m740/M5074x.hpp) accepts P0–P3 input levels and physical /INT and /CNTR levels. A connected observer receives driven bits, direction masks and MCU timestamps when outputs change. A direction change can expose a value previously latched in input mode. Board wiring must feed the resolved ADB line to both P2.7 and /CNTR. The unused R pins currently read as open bus.

- The divider advances once per four MCU cycles and retains phase across batches. Timers 1 and 2 share a prescaler. Timer X supports internal clock, pulse output, rising-edge event counting and low-level width measurement. Prescalers divide by n+2. The timer requests service on the input pulse following zero, then reloads. The model treats the prohibited zero reload value as disabled.
- Falling edges latch /INT and /CNTR requests even while masked. Software can clear requests. Acceptance clears the highest-priority enabled request, saves the PC and status with B clear, sets I and takes seven cycles. An immediately following BBC or BBS still sees a software-cleared request for one instruction.
- STP freezes the oscillator. With interrupts enabled and Timer X counting permitted, an eligible interrupt restarts it. Timer X runs from the internal clock with prescaler `$FF` and count `$01` during startup. Use `run_until` to advance through this delay.
- Instruction writes commit at completion. Callbacks use that timestamp, which can exceed a batch deadline by the remainder of one instruction. The Phase 3 bridge holds KeyGLU strobes until their timestamps. Exact I/O bus phases and silicon timing remain unverified.

The synthetic test uses five distinct RTI handlers to check simultaneous requests. Each ROM test also shortens the watchdog period after main-loop entry and checks the interrupt stack. The handler writes KeyGLU register 7 and polls status. The fixture asserts P0 bit 5 after the write and verifies the return to reset code. The standalone test supplies this status directly. The Phase 3 tests exercise the register interface.

### Phase 3. Firmware and KeyGLU

Firmware emulation is the default on ROM 01 and ROM 03. Run either IIgs platform from the repository root after building GSSquared.

```sh
./build/GSSquared -p 5  # ROM 01
./build/GSSquared -p 6  # ROM 03
```

Leave the variable unset for normal use. Firmware mode connects the ADB keyboard and mouse and leaves the IIe keyboard connector inactive. Physical SDL keyboard and mouse events enter the device queues after synchronization. Phase 6 connects the on-screen keyboard, paste, control-panel shortcut and Event Manager mouse tracking. The existing high-level input handlers and delayed keycode callback stay disabled. Use the `adb` debug display to inspect MCU registers, cycles and host status.

[ADBFirmware](../src/devices/adb/ADBFirmware.hpp) samples P0 and the low four P2 bits on the falling edge of P2.4. A fully driven P0 writes the selected register. Otherwise the register supplies P0 input. A strobe beyond a host deadline is deferred until its completion time, including the side effects of a read. The [IIgs adapter](../src/devices/adb/keygloo.cpp) synchronizes on every MMU access and schedules background catch-up every 912 C14M ticks. VBL is sampled at those synchronization points, so asynchronous IRQ delivery can lag by roughly one scanline.

P2.5 drives motherboard `/RESET` through `RST_ID_KEYMICRO`. The firmware recognizes Control–Reset from keyboard reports and drives the pin low. Returning P2.5 to input releases the line. Pin changes follow the same instruction deadlines as KeyGLU strobes. The adapter publishes the level from its scanline callback between 65816 batches. An MMU access can synchronize the MCU in the middle of a 65816 instruction. Calling the motherboard reset handlers there would let the CPU write its pre-reset registers back at batch exit. The MCU continues polling while the 65816 is held in reset, so it can receive the power-key release.

[KeyGLU](../src/devices/adb/KeyGLU.hpp) maintains separate command and response latches. The MCU acknowledges a command by reading status then command. The host acknowledges a response by reading `$C027` then `$C026`. A new byte cancels a previous acknowledgement sequence. Accessing `$C010` clears the key strobe. Mouse reads alternate X then Y, releasing the pair on Y. The model gates mouse IRQs with VBL. Warm reset clears the interface while preserving MCU execution and RAM. Cold reset restarts the MCU with a new clock epoch.

The [bridge tests](../tests/harnesses/adbtest/firmware.cpp) run each firmware with 16-, 113- and 912-tick polling intervals. They exercise Sync, GetVersion, RAM and ROM reads, a write to RAM byte `$51`, SendInfo, IRQ acknowledgement and reset. The ROM 01 and ROM 03 GetVersion responses are `$F5` and `$F6` respectively. The same bytes were observed with a 65816 polling program in the emulator. Synthetic cases check deferred strobe timing, register mirrors, mouse ordering and VBL gating.

In firmware mode the IIgs clock limits Ludicrous acceleration to 14.3 MHz for the first 32 video frame boundaries after startup or reset. For Control–Reset the countdown starts on release. ROM 03 performs a second Sync (`$07`) around frame 13 and continues configuring ADB through roughly frame 26. At full acceleration the host can exhaust its polling loop while the MCU resets the bus, causing `$0911`. After the window the calibrated multiplier resumes. ADB commands and status reads never start or extend the window. Standard clock speeds and ADB timing are unchanged.

### Phase 4. ADB line and packet capture

[ADBBus](../src/devices/adb/ADB_Bus.hpp) resolves the active low drivers. A high output on P3.3 pulls ADB low through the board inverter. An input or low output releases it. Only changes in the resolved level propagate to P2.7 and /CNTR. Like KeyGLU transfers, a P3 change from an instruction that overshoots the host deadline waits until its completion timestamp.

The [decoder](../src/devices/adb/ADB_Bus.cpp) measures absolute C14M timestamps using the nominal 14.31818 MHz clock. It follows [Apple IIgs Hardware Reference, chapter 6, table 6-8](https://www.applelogic.org/files/GSHARDWAREREF.pdf#page=80). It checks the low fraction of each complete bit cell with two MCU cycles of tolerance. It recognizes global reset after 2.8 ms low and allows 140–260 µs for turnaround. A Listen stop pulse resembles a zero data bit, so the decoder waits until the maximum 91 µs high interval has passed before reporting a complete 2–8 byte payload. Timeout timestamps are the first tick outside the window, independent of polling frequency.

Enable the optional stderr trace with GS2_ADB_TRACE. Use platform 6 for ROM 03.

```sh
GS2_ADB_TRACE=1 ./build/GSSquared -p 5 2>adb.log
grep '^ADB ' adb.log | grep -vE ' (low|high)$'
```

For intermittent reset failures use `GS2_ADB_TRACE=host` with firmware enabled. This records host writes to `$C026`, reads while data is full and transitions of the MCU's `/RESET` output. Each record includes the pre-access `$C027` status and MCU PC. The full trace includes these records too.

Each line begins with `ADB` and an absolute C14M timestamp. Remove the second filter to see individual edges. The `adb` debug display also reports the current level, last command, and counts of resets, commands, replies, service requests, missing responses and framing errors.

| Both ROMs, no devices attached | Interpretation |
|---|---|
| Global reset | Host holds the line low for 4,380 MCU cycles, about 4.9 ms |
| `$21` | Flush address 2 |
| `$3B`, payload `$03 $00` | Listen to mouse register 3, bytes shown in transmission order |
| `$2E` | Talk to keyboard register 2, then timeout |
| Repeated `$2C` | Poll keyboard register 0, then timeout |

[Bus tests](../tests/harnesses/adbtest/bus.cpp) compare the complete startup trace at 113-tick, 912-tick and single-batch synchronization. They also check overlapping drivers, deferred pin transitions, invalid packets, reset during a transfer and recovery. Timeouts are expected on an empty bus and when a device has no pending report.

### Phase 5. Peripheral responses

The bus starts a reply 200 µs after command stop release. It sends a one start bit, 2–8 bytes most significant bit first and a zero stop bit. Each 100 µs cell holds the line low for 35 µs for a one or 65 µs for a zero. Deadlines are relative to the same stop edge. An enabled device with pending input can extend another address's command stop low to 200 µs without consuming its report.

The bus holds only the next transition. When a port write schedules one, the MCU yields after that instruction. The bridge runs to each edge using the same whole-cycle conversion as a host synchronization, then updates P2.7 and /CNTR before continuing. A host assertion during a reply cancels its remaining edges.

[Register 3](https://downloads.reactivemicro.com/Apple%20II%20Items/Documentation/Manuals/IIgs/IIgs%20Hardware%20Reference.pdf#page=85) carries the address and service enable in the first byte and the handler ID in the second. Startup Listen $3B with bytes $03 $00 disables mouse service requests and preserves handler 1. Flush discards pending reports. Reset also restores the default address, service enable and handler. The model assumes unique device addresses and omits collision arbitration and self-test. Keyboard register 2 currently reports Command and Option.

| Test on ROM 01 and ROM 03 | Wire reply | Host result |
|---|---|---|
| Keyboard identification | `$22 $01` | `$C026` returns `$81 $01 $22` |
| Mouse identification after startup | `$03 $01` | `$C026` returns `$81 $01 $03` |
| A down | `$00 $FF` | `$C000` returns `$E1` |
| Mouse X +5, Y −3 | `$FD $85` | `$C024` returns `$85 $FD` |

The [response tests](../tests/harnesses/adbtest/bus.cpp) check a single mouse's identification waveform, reassignment, Flush and reset during transmission. With both devices attached they compare timestamped traces across 16-, 113- and 912-tick synchronization and a run with no intermediate synchronization between host actions. The keyboard requests service during a mouse poll, then both reports reach KeyGLU through the firmware.

#### Reset in SRQ mode

With keyboard autopoll disabled, software can service SRQ, read keyboard register 0 with `$C2`, forward selected keys via `$11` and issue ResetSys (`$10`). [The Wolf 3D presentation](https://www.kansasfest.org/wp-content/uploads/2004-sheppy-wolf3d.pdf#page=54) describes a separate reset handler. ResetSys produces a timed pulse through P2.5. In a synthetic run on both ROMs, a pending key release produced SRQ status `$08` after the pulse. The motherboard ROM drained the status during synchronization (`$07`) and continued startup. The bus tests exercise this sequence, including GetVersion after Sync. They do not reproduce the intermittent in-game `$0911` error.

### Phase 6. Host input integration

[ADBFirmwareInput](../src/devices/adb/ADBFirmwareInput.hpp) attaches the keyboard and mouse to the firmware bus. Set `GS2_ADB_FIRMWARE=0` to use the original C++ controller on either IIgs model.

- The on-screen keyboard uses the same validated input events and keyboard-state message as the fallback controller. The snapshot combines physical and on-screen ownership with the firmware layout (RAM `$00`, low nibble) and KeyGLU modifier latch. The ROM handles repeat.
- Firmware mode models a locking Caps Lock switch. Each completed physical or on-screen press alternates the ADB make and break codes. The fallback controller retains its existing toggle on release.
- Sync clears the MCU modifier state and resets the bus. The keyboard re-reports still-held modifiers on the first register 0 poll after the startup Flush. A release before the poll cancels the corresponding pending press. This allows repeated Control–Reset without releasing Control.
- The control-panel menu action queues Control–Open Apple–Escape. It releases only the modifiers it added. The firmware signals Desk Accessories with `$20` at `$C026`.
- Menu paste, Shift–Insert and debug paste use the original IIgs layout to generate key presses and releases. Paste waits for held keys, queued reports and the `$C000` strobe to clear. It sends at most one character per frame, treats CRLF as one Return and skips bytes without a supported key mapping. A new paste replaces the remaining text. Reset cancels the remaining text.
- [Event Manager tracking](../src/devices/adb/keygloo_mouse_sync.hpp) shares cursor targeting and button filtering with the high-level controller. In firmware mode relative steps enter mouse register 0. The tracker waits for the mouse queue and the KeyGLU pair to drain. The mouse combines motion with unchanged buttons when the result fits one report. The queue holds up to 64 reports to preserve quick clicks between polls.

[Integration tests](../tests/harnesses/adbtest/bus.cpp) exercise both ROMs with on-screen Shift and repeat, the control-panel shortcut with and without a held modifier, unread strobes, US and French paste, motion and a press/release between polls. In emulator checks, both models reached Applesoft after Control–Reset and opened Desk Accessories. A guest RAM program read the pasted bytes and received X `$A9`, Y `$97` for a synthetic Event Manager target of (41, 23) from (0, 0). That test uses a fixed cursor and a synthetic tool table. Manual checks passed for mouse tracking, on-screen Caps Lock, Wolf 3D and both IIgs built-in self-tests.

For a ROM 03 reset regression check, wait for Check Startup Device, press Control–Reset, release, press Return at the Applesoft prompt and repeat. Check for a new prompt each time, including when holding Control between resets. With `GS2_ADB_TRACE=host` each reset should produce a low and high transition and the following Sync should proceed past the mouse and keyboard address byte.

#### ROM 03 accessibility shortcuts

The [ROM 03 firmware](adb/rom03.lst) handles both shortcuts. The emulator delivers ordinary ADB key transitions. The [bus tests](../tests/harnesses/adbtest/bus.cpp) check the results through the IIgs registers.

- **Sticky Keys.** With Caps Lock off, tap and release Shift five times, then tap and release Shift once more. Type A twice without holding Shift. The first letter should be uppercase and the second lowercase (`$C1`, `$E1` at `$C000`). Five more Shift taps toggle the feature off. At `$F756` the firmware counts ten Shift transitions and toggles bit 4 of MCU RAM `$12`.
- **Mouse Keys.** Hold Shift and Open-Apple, press keypad Clear, then release all three. Keypad 6 should move the pointer right. The first mouse pair at `$C024` in the test is `$81`, `$80`. The firmware checks the modifiers at `$F8DD` and sets bit 3 of MCU RAM `$12`. Clear alone turns Mouse Keys off. The physical keypad Clear/Num Lock key and on-screen Clear both send ADB `$47`.

### Emulation stages

| Stage | Checkpoint |
|---|---|
| 1. Standalone MCU | Boot both supplied images. Trace reset PC, stack, CLT, calls and RAM writes. Test T mode and cycle counts independently. |
| 2. Ports and timers | Inject VBL and /CNTR edges. Check timer reload, pending flags, interrupt priority and wake-up. |
| 3. KeyGloo | Exercise both sides of the latches, status reads, IRQ acknowledgement and command responses. Check warm reset and ReadMicroMem. |
| 4. Bus decoder | With no peripherals attached, trace firmware-generated pulses, decoded commands, timeouts and retries. |
| 5. Responses | Attach one device, verify identification and register byte order, then add the second device and test service requests. |
| 6. Integration | Test boot, control panel, modifiers, repeat, mouse movement and buttons, paste, on-screen input and enhanced mouse behavior. |

Record C14M timestamps, MCU PC, pin changes, decoded packets, KeyGloo strobes and IRQ edges. Replay identical timestamped input with host batch limits of 1, 8, 32 and 128. Compare command ordering, reports and interrupt latency against a fine-grained run. Use the high-level implementation for user-visible regression checks and hardware traces for timing questions.

## References

- [Mitsubishi Single-Chip 8-Bit Microcomputers, 1989](https://bitsavers.trailing-edge.com/components/mitsubishi/melps/1989_Mitsubishi_Single-Chip_8-Bit_Microcomputers.pdf#page=53), M50740A/M50741 section, covers interrupt acknowledgement, timer modes, port direction, oscillator restart and request readback timing.

- [Neil Parker, Inside the IIGS ADB Controller](https://llx.com/Neil/a2/adb.html) covers the M5074x memory map, vectors, ports, KeyGLU interface and opcode timings.
- [MAME IIgs driver](https://github.com/mamedev/mame/blob/master/src/mame/apple/apple2gs.cpp), [M5074x clock conversion](https://github.com/mamedev/mame/blob/master/src/devices/cpu/m6502/m5074x.h) and [timer implementation](https://github.com/mamedev/mame/blob/master/src/devices/cpu/m6502/m5074x.cpp) provide independent implementation comparisons.
- Apple's [Guide to the Macintosh Family Hardware](https://vintageapple.org/inside_o/pdf/Guide_to_Macintosh_Family_Hardware_2nd_Edition_1990.pdf#page=354) and [ADB Manager](https://developer.apple.com/library/archive/documentation/mac/pdf/Devices/ADB_Manager.pdf#page=18) describe ADB transactions, pulse timing and service requests.
