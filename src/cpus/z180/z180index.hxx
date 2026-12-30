// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Instructions with DD and FD prefixes (UM0050 pp. 211-236; pp. 251-280 for
 *   bus cycle order). Z180.cpp includes this file once per prefix, with XY as
 *   IX or IY and XY_OP as the handler name.
 */

// ADD XY,BC
XY_OP(09) {
    ADD16(XY, BC);
}

// ADD XY,DE
XY_OP(19) {
    ADD16(XY, DE);
}

// LD XY,nn
XY_OP(21) {
    XY.w = ARG16();
}
// LD (nn),XY
XY_OP(22) {
    ea = ARG16();
    WM16(ea, &XY);
}
// INC XY
XY_OP(23) {
    XY.w++;
}

// ADD XY,XY
XY_OP(29) {
    ADD16(XY, XY);
}
// LD XY,(nn)
XY_OP(2a) {
    ea = ARG16();
    RM16(ea, &XY);
}
// DEC XY
XY_OP(2b) {
    XY.w--;
}

// INC (XY+d)
XY_OP(34) {
    XY_EA();
    WM(ea, INC(RM(ea)));
}
// DEC (XY+d)
XY_OP(35) {
    XY_EA();
    WM(ea, DEC(RM(ea)));
}
// LD (XY+d),n
XY_OP(36) {
    XY_EA();
    WM(ea, ARG());
}

// ADD XY,SP
XY_OP(39) {
    ADD16(XY, SP);
}

// LD B,(XY+d)
XY_OP(46) {
    XY_EA();
    b8 = RM(ea);
}

// LD C,(XY+d)
XY_OP(4e) {
    XY_EA();
    c8 = RM(ea);
}

// LD D,(XY+d)
XY_OP(56) {
    XY_EA();
    d8 = RM(ea);
}

// LD E,(XY+d)
XY_OP(5e) {
    XY_EA();
    e8 = RM(ea);
}

// LD H,(XY+d)
XY_OP(66) {
    XY_EA();
    h8 = RM(ea);
}

// LD L,(XY+d)
XY_OP(6e) {
    XY_EA();
    l8 = RM(ea);
}

// LD (XY+d),B
XY_OP(70) {
    XY_EA();
    WM(ea, b8);
}
// LD (XY+d),C
XY_OP(71) {
    XY_EA();
    WM(ea, c8);
}
// LD (XY+d),D
XY_OP(72) {
    XY_EA();
    WM(ea, d8);
}
// LD (XY+d),E
XY_OP(73) {
    XY_EA();
    WM(ea, e8);
}
// LD (XY+d),H
XY_OP(74) {
    XY_EA();
    WM(ea, h8);
}
// LD (XY+d),L
XY_OP(75) {
    XY_EA();
    WM(ea, l8);
}
// LD (XY+d),A
XY_OP(77) {
    XY_EA();
    WM(ea, a8);
}

// LD A,(XY+d)
XY_OP(7e) {
    XY_EA();
    a8 = RM(ea);
}

// ADD A,(XY+d)
XY_OP(86) {
    XY_EA();
    ADD(RM(ea));
}

// ADC A,(XY+d)
XY_OP(8e) {
    XY_EA();
    ADC(RM(ea));
}

// SUB (XY+d)
XY_OP(96) {
    XY_EA();
    SUB(RM(ea));
}

// SBC A,(XY+d)
XY_OP(9e) {
    XY_EA();
    SBC(RM(ea));
}

// AND (XY+d)
XY_OP(a6) {
    XY_EA();
    AND(RM(ea));
}

// XOR (XY+d)
XY_OP(ae) {
    XY_EA();
    XOR(RM(ea));
}

// OR (XY+d)
XY_OP(b6) {
    XY_EA();
    OR(RM(ea));
}

// CP (XY+d)
XY_OP(be) {
    XY_EA();
    CP(RM(ea));
}

// DD CB or FD CB prefix: displacement comes before the opcode (UM0050 pp. 182,
// 249).
XY_OP(cb) {
    XY_EA();
    extra_cycles += exec_xycb(CPUTraits::z80 ? ARG() : ROP()); // a Z80 reads this opcode as an operand
}

// POP XY
XY_OP(e1) {
    POP(XY);
}
// EX (SP),XY
XY_OP(e3) {
    EXSP(XY);
}
// PUSH XY
XY_OP(e5) {
    PUSH(XY);
}

// JP (XY)
XY_OP(e9) {
    pc16 = XY.w;
}

// LD SP,XY
XY_OP(f9) {
    sp16 = XY.w;
}
