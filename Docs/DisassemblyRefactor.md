# Disassembly and CPU tracing

**Design decision.** Each CPU family owns its instruction decoding, assembly syntax and trace record layout. The debugger consumes a common decoded instruction and reads history through a common interface. Each CPU instance writes to its own typed trace buffer. A standalone tool can disassemble recorded instructions without constructing a CPU.

This document describes the intended refactor. Class names and new record layouts are proposals. The existing 65xx wire format remains fixed.

## Why change this?

The 65xx execution core, disassembler and trace formatter used to have separate sources for opcode names, sizes and validity. Phase 1 moves the [opcode constants](../src/cpus/mos65xx/opcodes.hpp) and [model-specific instruction metadata](../src/cpus/mos65xx/InstructionSet.cpp) into the CPU family. The [disassembler](../src/cpus/mos65xx/Disassembler.cpp) and [trace formatter](../src/debugger/TraceFormatter.cpp) now use the same lookup.

Opcode `$22` illustrates why model selection precedes length calculation. Our 6502 consumes one byte, the 65C02 consumes two bytes for an invalid NOP and the 65816 executes a four-byte `JSL`. The former shared table used the 65816 length for all three models and suppressed the mnemonic afterward, skipping bytes in 6502 and 65C02 listings.

Two existing consumers help define the boundary.

- [gstrace](../apps/gstrace/main.cpp) decodes saved history without a running machine.
- The [SoftCard](../src/devices/softcard/softcard_z80.cpp) translates logical Z80 addresses and supplies a side-effect-free `peek()`. The [Z80/Z180 disassembler](../src/cpus/z180/Z180Disassembler.hpp) already accepts instruction bytes independently of the bus.

## Responsibilities

| Component | Owns |
|---|---|
| CPU core | Execution, live registers, timing, interrupts and bus operations |
| InstructionSet | Immutable model-specific encoding rules, instruction lengths, validity and control-flow semantics |
| Disassembler | Decoding bytes and producing the family's assembly syntax |
| Listing cursor | Logical address and assumed decode state while walking forward |
| DebugTarget | A particular processor in a machine, its current PC and decode state, register display, logical memory peeks and trace source |
| TraceSource | Read access to one processor's retained history, including timestamps and family-specific interpretation of recorded state |
| Debugger | Target selection, columns, byte visibility, labels, scrolling and presentation of live and historical information |

A live CPU exposes its instruction set and a snapshot of its decode context. An offline tool selects the same instruction set by model and supplies recorded context and bytes. Neither path requires the decoder to know about SDL, the debugger window, an MMU or a trace buffer.

Keep the family implementations under `src/cpus/`. The standalone `gs2_isa` library supplies decoding. The offline `gstrace` tool links through `gs2_trace` to `gs2_isa` without the emulator, debugger window or SDL. Keep the specialized execution cores and direct trace writes on the hot path. Sharing definitions with execution can be evaluated separately.

## Completed and speculative execution share one display path

Both paths supply the same family-specific trace record type to one row formatter. Only speculative execution needs a cursor. For a forward listing, the cursor simulates just the state needed to decode subsequent instructions, including the logical PC and the 65816 E/M/X bits. It leaves the live CPU, memory, devices and clock untouched.

| Context | Source of records | State needed to display a row |
|---|---|---|
| Completed instruction | Trace ring or saved file | The selected record and CPU model. No reads from live memory or earlier records. |
| Speculative instruction | Temporary batch returned by the disassembler | The generated record and CPU model. The cursor has already resolved the assumed instruction width. |

The caller requests as many records as it needs, for example ten for the trace pane or thirty for the monitor. Phase 3 implements the 65xx producer in [Speculation.cpp](../src/cpus/mos65xx/Speculation.cpp). Phase 4 moves row and header formatting out of the history ring into [TraceFormatter](../src/debugger/TraceFormatter.hpp). The trace pane, monitor and gstrace supply a model, byte visibility and optional labels. Each caller owns its output buffer. The monitor starts at the PC column of the formatted row.

Phase 5 routes both kinds of records through the [trace pane](../src/debugger/debugwindow.cpp) with the same column colors. The live PC has a medium gray background. Subsequent speculative rows have a darker gray background. Scrolling into history reduces the visible preview count, and a fully historical page requires no live snapshot or peeks. The [live cursor adapter](../src/debugger/disasm.cpp) copies the PC and, for the 65816, E/M/X and carry. The monitor keeps its own cursor.

```cpp
enum class RowKind { Completed, Speculative };

std::vector<TraceEntry> speculate(processor_type model, ListingCursor& cursor,
                                  size_t count, const Peek& peek);
const char *TraceFormatter::format_row(const mos65xx::TraceEntry &entry,
                                       RowKind kind, line_buffer &out) const;
```

For each speculative instruction, peek at the logical PC and fill a temporary record with the address, encoding and resolved size in the family's trace representation. For 65xx this includes PB/PC, opcode, operand and the immediate width in `f_op_sz`. Advance the cursor to the next sequential address and update its assumptions for the next record. This is a linear listing, so a branch does not redirect the cursor. The monitor retains the cursor across bare `L` commands. An explicit address starts a new walk with the monitor's M/X settings. The trace pane starts a fresh cursor at the live PC on each refresh.

The [debugger adapter](../src/debugger/disasm.cpp) uses `MMU::read_raw` with a stable `$EE` fallback for locations that would require a device read. The IIgs reads the interrupt ROM at `$C071–$C07F` directly when mapped, including ROMBANK selection. The paddle strobe at `$C070` remains untouched. With I/O shadowing disabled, banks 00 and 01 show RAM there. The [interrupt listing test](../tests/harnesses/isa65test/interrupt_rom.cpp) compares the preview at `$C074` with actual 65816 execution on ROM 01 and ROM 03.

Keep the row kind outside the record. Speculative records never enter the history ring or saved trace. Zero-initialize unused fields and leave columns that require observed execution blank for speculative rows. A zero cycle count, register, effective address or data value can be genuine in a completed record.

The shared formatter produces the PC, instruction bytes, mnemonic, operands and labels using the same layout and display options for both contexts. Resolve speculative labels from the PC or a statically known target, skipping the unused effective address. Use the same drawing code for both sets of rows. Highlighting the current instruction is a view decision. The monitor and gstrace can use the same formatter with their own column choices.

## Common decoding contract

Phase 2 implements this contract in [mos65xx::Disassembler](../src/cpus/mos65xx/Disassembler.hpp). Given a logical PC, a bounded sequence of bytes in memory order and an E/M/X context, it returns a [DecodedInstruction](../src/cpus/DecodedInstruction.hpp). The decoder owns no cursor and has no dependency on a CPU instance, MMU, trace buffer or window. The debugger and gstrace share the decoder and instruction columns. The speculative producer emits [temporary trace records](../src/cpus/mos65xx/TraceEntry.hpp) in memory order. Both paths use the same decoder when displaying a record.

| Result | Purpose |
|---|---|
| Logical address and next address | Apply the architecture's PC wrapping rules once |
| Bytes consumed and length | Display the original encoding and advance through a saved byte stream |
| Mnemonic and operand text | Allow separate display columns without parsing assembly text |
| Decode status | Distinguish a valid instruction, an unsupported encoding and incomplete input |
| Control-flow kind and optional `control_target` | Support stepping, branch highlighting and following known destinations |
| Optional `data_reference` | Identify a data operand, indexed base or pointer independently of the control target |

An unsupported encoding with a known length still advances by that length. Incomplete input consumes only the supplied prefix and reports `Incomplete`. Stop the walk on this status, including when the input is empty. An indirect destination may be unknown. Calls, returns, branches, interrupts and halts can be classified by the family decoder so the debugger needn't recognize individual mnemonics.

The common result need not be stored in the trace ring. Produce it when reading or displaying instructions. Keep opcode descriptors, operand representations, address modes and decode state private to each family.

### 6502, 65C02 and 65816

A 256-entry table per model, built from shared definitions and overrides, is a natural fit here. Resolve model-specific invalid opcodes as well as documented instructions. Keep M/X-dependent immediate widths and E-mode constraints inside the family implementation.

For example, `A9 34 12` is `LDA #$1234` with a 16-bit accumulator, but only `A9 34` belongs to the instruction with an 8-bit accumulator. A live listing starts from the CPU's E/M/X state. A cursor tracks the effects of `SEP` and `REP` on subsequent instructions, respecting emulation mode. The cursor also handles `XCE` when carry is known from the live CPU or an explicit change such as `CLC` or `SEC`. Outside those modeled flag changes it discards the carry assumption. An `XCE` with unknown carry retains the assumed E mode. The cursor does not simulate stack contents for `PLP` or `RTI`.

History uses the width recorded for each executed instruction. The frozen 65xx record contains operand-size information and omits E. The trace adapter uses that recorded width independently of the live CPU. For `MVN` and `MVP` the core packs the source bank in the low byte and the destination in the high byte. The adapter restores the original destination-first encoding before decoding. Both paths display the assembly operands source first. See [CPU follow-ups](CPUFollowups.md) for the block-move and invalid NOP recording fixes.

### M740

The [M740 instruction set](../src/cpus/m740/InstructionSet.cpp) derives length, mnemonic, validity and control flow from the M5074x execution table. The [decoder](../src/cpus/m740/M740Disassembler.cpp) takes a PC and a bounded byte sequence. Lengths depend only on the opcode, so it needs no width context.

A zero-page `BBS` or `BBC` reports both the tested byte in `data_reference` and the branch destination in `control_target`. An indirect jump can report a pointer address while leaving the destination unknown. The [ADB listing generator](../utils/adb-disasm.cpp) follows known targets and uses `falls_through()` to decide whether to visit the next sequential instruction. It owns firmware address mapping, labels and table discovery. The [ROM listing checks](../utils/adb-listings.py) cover both firmware versions.

### Z80 and Z180

Keep the existing prefix tables and model-specific decoding. In `DD CB 05 46` (`BIT 0,(IX+5)`), the displacement comes between opcode bytes. A single opcode byte, a packed integer operand and a shared 65xx addressing-mode enum would obscure that encoding. Adapt the existing decoder to return the common result before formatting listing columns.

The SoftCard Z80 and Second Sight Z180 can share decoding machinery while providing different memory views. The board owns logical-to-physical translation. Listing reads must avoid device side effects. Historical disassembly uses captured bytes even if the memory mapping or contents have since changed.

## One typed trace ring per CPU instance

Phase 6 implements [TraceBuffer<Entry>](../src/debugger/TraceBuffer.hpp). The 65xx CPU writes directly to its typed ring using an inline masked store and counter increment. The ring rounds capacity up to a power of two and retains the newest records. Index zero is the oldest retained entry. The debugger protocol and file writer read chronological ranges in at most two contiguous spans, even across wrap.

The CPU owns the model selection. The debugger owns [TraceDisplayOptions](../src/debugger/TraceDisplayOptions.hpp), shared by its trace pane and monitor. Labels and byte visibility are independent of trace capture. The monitor can list memory without a history ring. The offline reader has its own labels and streams saved records directly to the formatter.

Each family chooses a fixed-size entry. A future machine with a SoftCard might use both of these buffers.

```cpp
TraceBuffer<mos65xx::TraceEntry> main_trace(main_capacity);
TraceBuffer<Z80TraceEntry> softcard_trace(card_capacity);
```

Each producer appends directly to its concrete ring. Each ring has its own enable switch, capacity and retention window. The target identifies the source, so individual records need no CPU identifier. A second instance of the same model gets its own ring.

The debugger reads through `TraceSource`. It can show a single target or merge histories by common system time, preserving each source's order. This allows inspection of SoftCard handoffs without requiring a single heterogeneous ring. Raw CPU cycle counts at different clock rates are not directly comparable. Define the conversion to system time, including clock changes and resets, before enabling a merged view. Equal timestamps alone cannot establish bus order.

### 65xx compatibility

Preserve the 40-byte [system_trace_entry_t](../src/debugger/trace.hpp) layout and existing saved traces. [DebugProtocol.md](DebugProtocol.md) freezes the byte offsets used by `GET_TRACE`, `GET_REGS` and `EVT_STOPPED`. Keep the existing size checks and verify offsets or serialize explicitly. Equal record sizes do not imply compatible formats.

New file and protocol support must identify the target, record format/version and timebase outside the individual records. Keep legacy readers working for 65xx data. The precise extension is still open.

### Proposed Z80 record

Use pre-instruction register values and capture the instruction bytes and memory or I/O access information for that instruction. The following fits the current four-byte Z80/Z180 disassembler input.

```cpp
struct Z80TraceEntry {
    uint64_t cycle;
    uint8_t  bytes[4];
    uint16_t pc, sp, af, bc, de, hl, ix, iy;
    uint16_t af2, bc2, de2, hl2;
    uint32_t eaddr;
    uint16_t data;
    uint8_t  i, r;
    uint16_t flags;
    uint16_t reserved;
};

static_assert(sizeof(Z80TraceEntry) == 48);
```

Budget flags for instruction length, interrupt mode, IFF1/IFF2, HALT/SLP, IRQ/NMI and access metadata (present, read/write, width and memory/I/O). Keep the final two bytes reserved. Specify which access is recorded for multi-access instructions and whether the address is logical or physical. The 32-bit field can accommodate a Z180 physical address. Define how to indicate truncated encodings if a prefix sequence exceeds the capture budget.

The 48-byte record captures both register banks before each instruction. The fields `af2`, `bc2`, `de2` and `hl2` hold AF', BC', DE' and HL', matching the core's naming. The debugger can display both banks even for the oldest retained entry, without searching earlier history for `EX AF,AF'` or `EXX`.

### Why 40 bytes is not universal

A future 8086 or 8088 needs 28 bytes for AX, BX, CX, DX, SI, DI, BP, SP, CS, DS, ES, SS, IP and FLAGS. An eight-byte timestamp leaves only four bytes in a 40-byte record. An illustrative budget with eight instruction bytes, a four-byte address, two bytes of data and two bytes of flags totals 52 bytes before alignment. Eight instruction bytes are a budgeting example, not a guaranteed prefix limit.

At the current default of 131,072 entries, the 40-byte 65xx ring costs 5 MiB and the 48-byte Z80 ring costs 6 MiB. A 56-byte ring would cost 7 MiB and a 64-byte ring 8 MiB. Choose the x86 capture policy and size when implementing that family. The 65xx and Z80 paths incur no extra cost for it.

## Migration and verification

1. Extract 65xx model metadata and decoding. Test all 256 opcode lengths per model, including the `$22` divergence, M/X combinations, emulation mode and PC wrapping.
2. Return temporary trace records from speculative execution and share the row formatter across monitor listings, debugger previews, trace display and gstrace. Compare instruction columns for identical bytes and widths with the Bytes toggle on and off. Verify that preview rows leave execution fields blank, preserve the ring and carry width changes across batches. Render completed records out of order without a cursor.
3. Adapt the existing Z80/Z180 decoder and SoftCard target. Test indexed prefixes, model-specific ED instructions, incomplete input and side-effect-free peeks.
4. Generalize the ring while preserving the 65xx binary layout. Check old trace files and protocol snapshots, then add Z80 capture and verify both register banks before and after `EXX` and `EX AF,AF'`, including at ring wrap.
5. Add target selection and a merged history view once timestamp semantics are defined. Verify ordering across processor handoffs and differing clock rates.
