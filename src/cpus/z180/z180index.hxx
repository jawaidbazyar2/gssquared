// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   DD- and FD-prefixed index-register instructions for the Zilog Z8S180.
 *   Z180.cpp includes this file once for each prefix. XY is IX with the DD
 *   prefix and IY with FD, and XY_OP(hex-byte) names the handler of that
 *   prefix: a void member with no C++ parameters. Operands come
 *   from CPU registers or instruction bytes at PC. Results change those
 *   registers, flags or board memory; the handler returns no C++ value.
 *   Memory and port helpers pass through the bus scheduler before the board.
 *
 *   A is the accumulator; F holds arithmetic flags. B/C, D/E and H/L form
 *   16-bit pairs BC, DE and HL. IX/IY are index registers, SP the stack pointer,
 *   and PC the next instruction address. HX/LX and HY/LY mean the high/low
 *   bytes of IX and IY. I supplies the interrupt-vector high byte; R counts
 *   opcode fetches. A prime denotes the alternate register set. In mnemonic
 *   notation, parentheses mean memory or a port; n/m are immediate bytes,
 *   w/a an immediate word/address, and o a signed 8-bit displacement; ea holds
 *   the computed address.
 *
 *   Flags record sign, zero, half-carry (carry across bit 3), parity/overflow,
 *   subtraction and carry. PHI is the processor clock; a T-state is one PHI.
 *   The decoder supplies base timing; helpers add conditional/repeat timing.
 *   Empty self-load handlers still consume clocks. A trap is the processor's
 *   entry to address zero for an undefined instruction. The decoder traps
 *   every encoding the Z180 rejects before a handler runs, so this file has
 *   handlers only for the encodings it accepts.
 *
 *   Sources: Zilog UM005004-0918 pp. 68-72 for traps, 173-183 for registers,
 *   pp. 211-236 for operations, pp. 247-250 for valid encodings, and
 *   pp. 251-280 for bus ordering. Page citations below use printed pages.
 */

// Add BC to XY. Store the wrapped result and update 16-bit arithmetic flags. (UM0050 p. 221).
XY_OP(09) {
    ADD16(XY, BC);
}

// Add DE to XY. Store the wrapped result and update 16-bit arithmetic flags. (UM0050 p. 221).
XY_OP(19) {
    ADD16(XY, DE);
}

// Copy the next immediate word to XY. (UM0050 pp. 222-224).
XY_OP(21) {
    XY.w = ARG16();
}
// Copy XY to memory at the encoded address. (UM0050 pp. 222-224).
XY_OP(22) {
    ea = ARG16();
    WM16(ea, &XY);
}
// Increment XY with 16-bit wrap; flags stay unchanged. (UM0050 p. 221).
XY_OP(23) {
    XY.w++;
}

// Add XY to XY. Store the wrapped result and update 16-bit arithmetic flags. (UM0050 p. 221).
XY_OP(29) {
    ADD16(XY, XY);
}
// Copy memory at the encoded address to XY. (UM0050 pp. 222-224).
XY_OP(2a) {
    ea = ARG16();
    RM16(ea, &XY);
}
// Decrement XY with 16-bit wrap; flags stay unchanged. (UM0050 p. 221).
XY_OP(2b) {
    XY.w--;
}

// Increment memory at XY plus the signed displacement with 8-bit wrap; update arithmetic flags
// and preserve carry. (UM0050 p. 213).
XY_OP(34) {
    XY_EA();
    WM(ea, INC(RM(ea)));
}
// Decrement memory at XY plus the signed displacement with 8-bit wrap; update arithmetic flags
// and preserve carry. (UM0050 p. 213).
XY_OP(35) {
    XY_EA();
    WM(ea, DEC(RM(ea)));
}
// Copy the next immediate byte to memory at XY plus the signed displacement. (UM0050 pp.
// 222-224).
XY_OP(36) {
    XY_EA();
    WM(ea, ARG());
}

// Add SP to XY. Store the wrapped result and update 16-bit arithmetic flags. (UM0050 p. 221).
XY_OP(39) {
    ADD16(XY, SP);
}

// Copy memory at XY plus the signed displacement to B. (UM0050 pp. 222-224).
XY_OP(46) {
    XY_EA();
    b8 = RM(ea);
}

// Copy memory at XY plus the signed displacement to C. (UM0050 pp. 222-224).
XY_OP(4e) {
    XY_EA();
    c8 = RM(ea);
}

// Copy memory at XY plus the signed displacement to D. (UM0050 pp. 222-224).
XY_OP(56) {
    XY_EA();
    d8 = RM(ea);
}

// Copy memory at XY plus the signed displacement to E. (UM0050 pp. 222-224).
XY_OP(5e) {
    XY_EA();
    e8 = RM(ea);
}

// Copy memory at XY plus the signed displacement to H. (UM0050 pp. 222-224).
XY_OP(66) {
    XY_EA();
    h8 = RM(ea);
}

// Copy memory at XY plus the signed displacement to L. (UM0050 pp. 222-224).
XY_OP(6e) {
    XY_EA();
    l8 = RM(ea);
}

// Copy B to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(70) {
    XY_EA();
    WM(ea, b8);
}
// Copy C to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(71) {
    XY_EA();
    WM(ea, c8);
}
// Copy D to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(72) {
    XY_EA();
    WM(ea, d8);
}
// Copy E to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(73) {
    XY_EA();
    WM(ea, e8);
}
// Copy H to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(74) {
    XY_EA();
    WM(ea, h8);
}
// Copy L to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(75) {
    XY_EA();
    WM(ea, l8);
}
// Copy A to memory at XY plus the signed displacement. (UM0050 pp. 222-224).
XY_OP(77) {
    XY_EA();
    WM(ea, a8);
}

// Copy memory at XY plus the signed displacement to A. (UM0050 pp. 222-224).
XY_OP(7e) {
    XY_EA();
    a8 = RM(ea);
}

// Add memory at XY plus the signed displacement to A. Store the wrapped result and update 8-bit
// arithmetic flags. (UM0050 pp. 211-212).
XY_OP(86) {
    XY_EA();
    ADD(RM(ea));
}

// Add memory at XY plus the signed displacement and carry to A. Store the wrapped result and
// update 8-bit arithmetic flags. (UM0050 pp. 211-212).
XY_OP(8e) {
    XY_EA();
    ADC(RM(ea));
}

// Subtract memory at XY plus the signed displacement from A. Store the wrapped result and
// update 8-bit arithmetic flags. (UM0050 pp. 211-212).
XY_OP(96) {
    XY_EA();
    SUB(RM(ea));
}

// Subtract memory at XY plus the signed displacement and carry from A. Store the wrapped result
// and update 8-bit arithmetic flags. (UM0050 pp. 211-212).
XY_OP(9e) {
    XY_EA();
    SBC(RM(ea));
}

// Combine A with memory at XY plus the signed displacement using bitwise AND. Store A and set
// logical-result flags. (UM0050 p. 214).
XY_OP(a6) {
    XY_EA();
    AND(RM(ea));
}

// Combine A with memory at XY plus the signed displacement using bitwise exclusive OR. Store A
// and set logical-result flags. (UM0050 p. 214).
XY_OP(ae) {
    XY_EA();
    XOR(RM(ea));
}

// Combine A with memory at XY plus the signed displacement using bitwise OR. Store A and set
// logical-result flags. (UM0050 p. 214).
XY_OP(b6) {
    XY_EA();
    OR(RM(ea));
}

// Compare A with memory at XY plus the signed displacement by setting subtraction flags; leave
// A unchanged. (UM0050 p. 213).
XY_OP(be) {
    XY_EA();
    CP(RM(ea));
}

// Read the signed index displacement, save its effective address, then fetch and dispatch the
// CB bit-operation byte (UM0050 pp. 182, 249, 267-271).
XY_OP(cb) {
    XY_EA();
    extra_cycles += exec_xycb(CPUTraits::z80 ? ARG() : ROP()); // Not an opcode fetch on a Z80
}

// Read the low then high stack bytes into XY and advance SP. (UM0050 p. 227).
XY_OP(e1) {
    POP(XY);
}
// Exchange the word at SP and XY without changing arithmetic flags. (UM0050 p. 228).
XY_OP(e3) {
    EXSP(XY);
}
// Store XY on the descending stack, high byte first. (UM0050 p. 227).
XY_OP(e5) {
    PUSH(XY);
}

// Set PC to XY (the register value, without a memory read). (UM0050 pp. 229-230).
XY_OP(e9) {
    pc16 = XY.w;
}

// Copy XY to SP. (UM0050 pp. 222-224).
XY_OP(f9) {
    sp16 = XY.w;
}
