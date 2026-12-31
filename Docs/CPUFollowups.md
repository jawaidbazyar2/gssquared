# CPU follow-ups

Open issues found during the [disassembly refactor](DisassemblyRefactor.md). Both originate in the [65xx core](../src/cpus/base_6502.cpp) and currently require workarounds in the [trace reader](../src/debugger/TraceFormatter.cpp).

The core should record instruction operands in **memory order**. The first byte after the opcode belongs in bits 0–7 of `operand`, the second in bits 8–15 and the third in bits 16–23. The disassembler owns assembly syntax.

## 65816 block moves — MVN and MVP

`move_memory()` fetches destination bank first and source bank second, then records `(DBA << 8) | SBA`. This reverses the encoded bytes. The trace reader currently swaps them back before decoding.

- [ ] Record `DBA | (SBA << 8)` with `f_op_sz = 2`. Keep the existing execution semantics.
- [ ] Verify that `54 34 12` records `operand = $1234`, displays bytes `54 34 12` and disassembles as `MVN $12,$34`. Repeat with `44` for `MVP`.

## 65C02 invalid NOPs

`invalid_nop()` advances the PC over any remaining bytes and charges cycles. It clears `data` but leaves `operand` untouched and the operand length at zero. A multi-byte NOP can therefore inherit stale operand bytes from the previous instruction. The trace reader currently displays only the opcode, while a live listing can show the full encoding.

- [ ] Capture the skipped bytes in memory order and set `f_op_sz` to the number of operand bytes. Clear unused operand bits. Preserve cycle counts and bus side effects, including near I/O addresses.
- [ ] Execute one-, two- and three-byte cases after an instruction with a nonzero operand. Verify that `03` records zero operand bytes, `22 AB` records `$AB` and `5C AB CD` records `$CDAB`. Check PC advancement and compare the displayed bytes with a listing of the same code.

## Compatibility

Keep the [40-byte wire layout](DebugProtocol.md). Existing saved records lack a format marker for block-move byte order, so the reader cannot infer it from bank values. Define how to distinguish old and corrected records before changing the producer. For legacy invalid NOPs, continue suppressing unrecorded bytes. Update the [consumer tests](../tests/harnesses/isa65test/consumers.cpp) to cover both formats and verify actual core output as well as synthetic records.
