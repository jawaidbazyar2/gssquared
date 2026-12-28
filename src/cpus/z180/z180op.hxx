// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Instructions without a prefix (UM0050 pp. 211-236; pp. 251-280 for bus
 *   cycle order). Each comment is Zilog's mnemonic: n is a byte, nn a word, e a
 *   relative jump displacement. Clocks come from the decoder, so loading a
 *   register from itself needs no code.
 */

// NOP
OP(op, 00) {}
// LD BC,nn
OP(op, 01) {
    bc16 = ARG16();
}
// LD (BC),A
OP(op, 02) {
    WM(bc16, a8);
}
// INC BC
OP(op, 03) {
    bc16++;
}
// INC B
OP(op, 04) {
    b8 = INC(b8);
}
// DEC B
OP(op, 05) {
    b8 = DEC(b8);
}
// LD B,n
OP(op, 06) {
    b8 = ARG();
}
// RLCA
OP(op, 07) {
    RLCA;
}

// EX AF,AF'
OP(op, 08) {
    EX_AF;
}
// ADD HL,BC
OP(op, 09) {
    ADD16(HL, BC);
}
// LD A,(BC)
OP(op, 0a) {
    a8 = RM(bc16);
}
// DEC BC
OP(op, 0b) {
    bc16--;
}
// INC C
OP(op, 0c) {
    c8 = INC(c8);
}
// DEC C
OP(op, 0d) {
    c8 = DEC(c8);
}
// LD C,n
OP(op, 0e) {
    c8 = ARG();
}
// RRCA
OP(op, 0f) {
    RRCA;
}

// DJNZ e
OP(op, 10) {
    b8--;
    JR_COND(b8, 0x10);
}
// LD DE,nn
OP(op, 11) {
    de16 = ARG16();
}
// LD (DE),A
OP(op, 12) {
    WM(de16, a8);
}
// INC DE
OP(op, 13) {
    de16++;
}
// INC D
OP(op, 14) {
    d8 = INC(d8);
}
// DEC D
OP(op, 15) {
    d8 = DEC(d8);
}
// LD D,n
OP(op, 16) {
    d8 = ARG();
}
// RLA
OP(op, 17) {
    RLA;
}

// JR e
OP(op, 18) {
    JR();
}
// ADD HL,DE
OP(op, 19) {
    ADD16(HL, DE);
}
// LD A,(DE)
OP(op, 1a) {
    a8 = RM(de16);
}
// DEC DE
OP(op, 1b) {
    de16--;
}
// INC E
OP(op, 1c) {
    e8 = INC(e8);
}
// DEC E
OP(op, 1d) {
    e8 = DEC(e8);
}
// LD E,n
OP(op, 1e) {
    e8 = ARG();
}
// RRA
OP(op, 1f) {
    RRA;
}

// JR NZ,e
OP(op, 20) {
    JR_COND(!(f8 & ZF), 0x20);
}
// LD HL,nn
OP(op, 21) {
    hl16 = ARG16();
}
// LD (nn),HL
OP(op, 22) {
    ea = ARG16();
    WM16(ea, &HL);
}
// INC HL
OP(op, 23) {
    hl16++;
}
// INC H
OP(op, 24) {
    h8 = INC(h8);
}
// DEC H
OP(op, 25) {
    h8 = DEC(h8);
}
// LD H,n
OP(op, 26) {
    h8 = ARG();
}
// DAA
OP(op, 27) {
    DAA;
}

// JR Z,e
OP(op, 28) {
    JR_COND(f8 & ZF, 0x28);
}
// ADD HL,HL
OP(op, 29) {
    ADD16(HL, HL);
}
// LD HL,(nn)
OP(op, 2a) {
    ea = ARG16();
    RM16(ea, &HL);
}
// DEC HL
OP(op, 2b) {
    hl16--;
}
// INC L
OP(op, 2c) {
    l8 = INC(l8);
}
// DEC L
OP(op, 2d) {
    l8 = DEC(l8);
}
// LD L,n
OP(op, 2e) {
    l8 = ARG();
}
// CPL
OP(op, 2f) {
    a8 ^= 0xff;
    f8 = (f8 & (SF | ZF | PF | CF)) | HF | NF | (a8 & (YF | XF));
}

// JR NC,e
OP(op, 30) {
    JR_COND(!(f8 & CF), 0x30);
}
// LD SP,nn
OP(op, 31) {
    sp16 = ARG16();
}
// LD (nn),A
OP(op, 32) {
    ea = ARG16();
    WM(ea, a8);
}
// INC SP
OP(op, 33) {
    sp16++;
}
// INC (HL)
OP(op, 34) {
    WM(hl16, INC(RM(hl16)));
}
// DEC (HL)
OP(op, 35) {
    WM(hl16, DEC(RM(hl16)));
}
// LD (HL),n
OP(op, 36) {
    WM(hl16, ARG());
}
// SCF
OP(op, 37) {
    f8 = (f8 & (SF | ZF | PF | (CPUTraits::z80 ? YF | XF : 0))) | CF | (a8 & (YF | XF));
}

// JR C,e
OP(op, 38) {
    JR_COND(f8 & CF, 0x38);
}
// ADD HL,SP
OP(op, 39) {
    ADD16(HL, SP);
}
// LD A,(nn)
OP(op, 3a) {
    ea = ARG16();
    a8 = RM(ea);
}
// DEC SP
OP(op, 3b) {
    sp16--;
}
// INC A
OP(op, 3c) {
    a8 = INC(a8);
}
// DEC A
OP(op, 3d) {
    a8 = DEC(a8);
}
// LD A,n
OP(op, 3e) {
    a8 = ARG();
}
// CCF. A Z180 clears H (UM0050 p. 235).
OP(op, 3f) {
    uint8_t const half = CPUTraits::z80 && (f8 & CF) ? HF : 0; // UM0080: a Z80 copies the old carry to H.
    f8 = (((f8 & (SF | ZF | PF | CF | (CPUTraits::z80 ? YF | XF : 0))) | (a8 & (YF | XF))) ^ CF) | half;
}

// LD B,B
OP(op, 40) {}
// LD B,C
OP(op, 41) {
    b8 = c8;
}
// LD B,D
OP(op, 42) {
    b8 = d8;
}
// LD B,E
OP(op, 43) {
    b8 = e8;
}
// LD B,H
OP(op, 44) {
    b8 = h8;
}
// LD B,L
OP(op, 45) {
    b8 = l8;
}
// LD B,(HL)
OP(op, 46) {
    b8 = RM(hl16);
}
// LD B,A
OP(op, 47) {
    b8 = a8;
}

// LD C,B
OP(op, 48) {
    c8 = b8;
}
// LD C,C
OP(op, 49) {}
// LD C,D
OP(op, 4a) {
    c8 = d8;
}
// LD C,E
OP(op, 4b) {
    c8 = e8;
}
// LD C,H
OP(op, 4c) {
    c8 = h8;
}
// LD C,L
OP(op, 4d) {
    c8 = l8;
}
// LD C,(HL)
OP(op, 4e) {
    c8 = RM(hl16);
}
// LD C,A
OP(op, 4f) {
    c8 = a8;
}

// LD D,B
OP(op, 50) {
    d8 = b8;
}
// LD D,C
OP(op, 51) {
    d8 = c8;
}
// LD D,D
OP(op, 52) {}
// LD D,E
OP(op, 53) {
    d8 = e8;
}
// LD D,H
OP(op, 54) {
    d8 = h8;
}
// LD D,L
OP(op, 55) {
    d8 = l8;
}
// LD D,(HL)
OP(op, 56) {
    d8 = RM(hl16);
}
// LD D,A
OP(op, 57) {
    d8 = a8;
}

// LD E,B
OP(op, 58) {
    e8 = b8;
}
// LD E,C
OP(op, 59) {
    e8 = c8;
}
// LD E,D
OP(op, 5a) {
    e8 = d8;
}
// LD E,E
OP(op, 5b) {}
// LD E,H
OP(op, 5c) {
    e8 = h8;
}
// LD E,L
OP(op, 5d) {
    e8 = l8;
}
// LD E,(HL)
OP(op, 5e) {
    e8 = RM(hl16);
}
// LD E,A
OP(op, 5f) {
    e8 = a8;
}

// LD H,B
OP(op, 60) {
    h8 = b8;
}
// LD H,C
OP(op, 61) {
    h8 = c8;
}
// LD H,D
OP(op, 62) {
    h8 = d8;
}
// LD H,E
OP(op, 63) {
    h8 = e8;
}
// LD H,H
OP(op, 64) {}
// LD H,L
OP(op, 65) {
    h8 = l8;
}
// LD H,(HL)
OP(op, 66) {
    h8 = RM(hl16);
}
// LD H,A
OP(op, 67) {
    h8 = a8;
}

// LD L,B
OP(op, 68) {
    l8 = b8;
}
// LD L,C
OP(op, 69) {
    l8 = c8;
}
// LD L,D
OP(op, 6a) {
    l8 = d8;
}
// LD L,E
OP(op, 6b) {
    l8 = e8;
}
// LD L,H
OP(op, 6c) {
    l8 = h8;
}
// LD L,L
OP(op, 6d) {}
// LD L,(HL)
OP(op, 6e) {
    l8 = RM(hl16);
}
// LD L,A
OP(op, 6f) {
    l8 = a8;
}

// LD (HL),B
OP(op, 70) {
    WM(hl16, b8);
}
// LD (HL),C
OP(op, 71) {
    WM(hl16, c8);
}
// LD (HL),D
OP(op, 72) {
    WM(hl16, d8);
}
// LD (HL),E
OP(op, 73) {
    WM(hl16, e8);
}
// LD (HL),H
OP(op, 74) {
    WM(hl16, h8);
}
// LD (HL),L
OP(op, 75) {
    WM(hl16, l8);
}
// HALT. Bus and refresh continue until an interrupt (UM0050 p. 33).
OP(op, 76) {
    ENTER_HALT();
}
// LD (HL),A
OP(op, 77) {
    WM(hl16, a8);
}

// LD A,B
OP(op, 78) {
    a8 = b8;
}
// LD A,C
OP(op, 79) {
    a8 = c8;
}
// LD A,D
OP(op, 7a) {
    a8 = d8;
}
// LD A,E
OP(op, 7b) {
    a8 = e8;
}
// LD A,H
OP(op, 7c) {
    a8 = h8;
}
// LD A,L
OP(op, 7d) {
    a8 = l8;
}
// LD A,(HL)
OP(op, 7e) {
    a8 = RM(hl16);
}
// LD A,A
OP(op, 7f) {}

// ADD A,B
OP(op, 80) {
    ADD(b8);
}
// ADD A,C
OP(op, 81) {
    ADD(c8);
}
// ADD A,D
OP(op, 82) {
    ADD(d8);
}
// ADD A,E
OP(op, 83) {
    ADD(e8);
}
// ADD A,H
OP(op, 84) {
    ADD(h8);
}
// ADD A,L
OP(op, 85) {
    ADD(l8);
}
// ADD A,(HL)
OP(op, 86) {
    ADD(RM(hl16));
}
// ADD A,A
OP(op, 87) {
    ADD(a8);
}

// ADC A,B
OP(op, 88) {
    ADC(b8);
}
// ADC A,C
OP(op, 89) {
    ADC(c8);
}
// ADC A,D
OP(op, 8a) {
    ADC(d8);
}
// ADC A,E
OP(op, 8b) {
    ADC(e8);
}
// ADC A,H
OP(op, 8c) {
    ADC(h8);
}
// ADC A,L
OP(op, 8d) {
    ADC(l8);
}
// ADC A,(HL)
OP(op, 8e) {
    ADC(RM(hl16));
}
// ADC A,A
OP(op, 8f) {
    ADC(a8);
}

// SUB B
OP(op, 90) {
    SUB(b8);
}
// SUB C
OP(op, 91) {
    SUB(c8);
}
// SUB D
OP(op, 92) {
    SUB(d8);
}
// SUB E
OP(op, 93) {
    SUB(e8);
}
// SUB H
OP(op, 94) {
    SUB(h8);
}
// SUB L
OP(op, 95) {
    SUB(l8);
}
// SUB (HL)
OP(op, 96) {
    SUB(RM(hl16));
}
// SUB A
OP(op, 97) {
    SUB(a8);
}

// SBC A,B
OP(op, 98) {
    SBC(b8);
}
// SBC A,C
OP(op, 99) {
    SBC(c8);
}
// SBC A,D
OP(op, 9a) {
    SBC(d8);
}
// SBC A,E
OP(op, 9b) {
    SBC(e8);
}
// SBC A,H
OP(op, 9c) {
    SBC(h8);
}
// SBC A,L
OP(op, 9d) {
    SBC(l8);
}
// SBC A,(HL)
OP(op, 9e) {
    SBC(RM(hl16));
}
// SBC A,A
OP(op, 9f) {
    SBC(a8);
}

// AND B
OP(op, a0) {
    AND(b8);
}
// AND C
OP(op, a1) {
    AND(c8);
}
// AND D
OP(op, a2) {
    AND(d8);
}
// AND E
OP(op, a3) {
    AND(e8);
}
// AND H
OP(op, a4) {
    AND(h8);
}
// AND L
OP(op, a5) {
    AND(l8);
}
// AND (HL)
OP(op, a6) {
    AND(RM(hl16));
}
// AND A
OP(op, a7) {
    AND(a8);
}

// XOR B
OP(op, a8) {
    XOR(b8);
}
// XOR C
OP(op, a9) {
    XOR(c8);
}
// XOR D
OP(op, aa) {
    XOR(d8);
}
// XOR E
OP(op, ab) {
    XOR(e8);
}
// XOR H
OP(op, ac) {
    XOR(h8);
}
// XOR L
OP(op, ad) {
    XOR(l8);
}
// XOR (HL)
OP(op, ae) {
    XOR(RM(hl16));
}
// XOR A
OP(op, af) {
    XOR(a8);
}

// OR B
OP(op, b0) {
    OR(b8);
}
// OR C
OP(op, b1) {
    OR(c8);
}
// OR D
OP(op, b2) {
    OR(d8);
}
// OR E
OP(op, b3) {
    OR(e8);
}
// OR H
OP(op, b4) {
    OR(h8);
}
// OR L
OP(op, b5) {
    OR(l8);
}
// OR (HL)
OP(op, b6) {
    OR(RM(hl16));
}
// OR A
OP(op, b7) {
    OR(a8);
}

// CP B
OP(op, b8) {
    CP(b8);
}
// CP C
OP(op, b9) {
    CP(c8);
}
// CP D
OP(op, ba) {
    CP(d8);
}
// CP E
OP(op, bb) {
    CP(e8);
}
// CP H
OP(op, bc) {
    CP(h8);
}
// CP L
OP(op, bd) {
    CP(l8);
}
// CP (HL)
OP(op, be) {
    CP(RM(hl16));
}
// CP A
OP(op, bf) {
    CP(a8);
}

// RET NZ
OP(op, c0) {
    RET_COND(!(f8 & ZF), 0xc0);
}
// POP BC
OP(op, c1) {
    POP(BC);
}
// JP NZ,nn
OP(op, c2) {
    JP_COND(!(f8 & ZF));
}
// JP nn
OP(op, c3) {
    JP;
}
// CALL NZ,nn
OP(op, c4) {
    CALL_COND(!(f8 & ZF), 0xc4);
}
// PUSH BC
OP(op, c5) {
    PUSH(BC);
}
// ADD A,n
OP(op, c6) {
    ADD(ARG());
}
// RST $00
OP(op, c7) {
    RST(0x00);
}

// RET Z
OP(op, c8) {
    RET_COND(f8 & ZF, 0xc8);
}
// RET
OP(op, c9) {
    POP(PC);
}
// JP Z,nn
OP(op, ca) {
    JP_COND(f8 & ZF);
}
// CB prefix
OP(op, cb) {
    extra_cycles += exec_cb(ROP());
}
// CALL Z,nn
OP(op, cc) {
    CALL_COND(f8 & ZF, 0xcc);
}
// CALL nn
OP(op, cd) {
    CALL();
}
// ADC A,n
OP(op, ce) {
    ADC(ARG());
}
// RST $08
OP(op, cf) {
    RST(0x08);
}

// RET NC
OP(op, d0) {
    RET_COND(!(f8 & CF), 0xd0);
}
// POP DE
OP(op, d1) {
    POP(DE);
}
// JP NC,nn
OP(op, d2) {
    JP_COND(!(f8 & CF));
}
// OUT (n),A. A is the high byte of the port address.
OP(op, d3) {
    unsigned n = ARG() | (a8 << 8);
    OUT(n, a8);
}
// CALL NC,nn
OP(op, d4) {
    CALL_COND(!(f8 & CF), 0xd4);
}
// PUSH DE
OP(op, d5) {
    PUSH(DE);
}
// SUB n
OP(op, d6) {
    SUB(ARG());
}
// RST $10
OP(op, d7) {
    RST(0x10);
}

// RET C
OP(op, d8) {
    RET_COND(f8 & CF, 0xd8);
}
// EXX
OP(op, d9) {
    EXX;
}
// JP C,nn
OP(op, da) {
    JP_COND(f8 & CF);
}
// IN A,(n). A is the high byte of the port address.
OP(op, db) {
    unsigned n = ARG() | (a8 << 8);
    a8 = IN(n);
}
// CALL C,nn
OP(op, dc) {
    CALL_COND(f8 & CF, 0xdc);
}
// DD prefix
OP(op, dd) {
    extra_cycles += exec_dd(ROP());
}
// SBC A,n
OP(op, de) {
    SBC(ARG());
}
// RST $18
OP(op, df) {
    RST(0x18);
}

// RET PO
OP(op, e0) {
    RET_COND(!(f8 & PF), 0xe0);
}
// POP HL
OP(op, e1) {
    POP(HL);
}
// JP PO,nn
OP(op, e2) {
    JP_COND(!(f8 & PF));
}
// EX (SP),HL
OP(op, e3) {
    EXSP(HL);
}
// CALL PO,nn
OP(op, e4) {
    CALL_COND(!(f8 & PF), 0xe4);
}
// PUSH HL
OP(op, e5) {
    PUSH(HL);
}
// AND n
OP(op, e6) {
    AND(ARG());
}
// RST $20
OP(op, e7) {
    RST(0x20);
}

// RET PE
OP(op, e8) {
    RET_COND(f8 & PF, 0xe8);
}
// JP (HL)
OP(op, e9) {
    pc16 = hl16;
}
// JP PE,nn
OP(op, ea) {
    JP_COND(f8 & PF);
}
// EX DE,HL
OP(op, eb) {
    EX_DE_HL;
}
// CALL PE,nn
OP(op, ec) {
    CALL_COND(f8 & PF, 0xec);
}
// ED prefix
OP(op, ed) {
    extra_cycles += exec_ed(ROP());
}
// XOR n
OP(op, ee) {
    XOR(ARG());
}
// RST $28
OP(op, ef) {
    RST(0x28);
}

// RET P
OP(op, f0) {
    RET_COND(!(f8 & SF), 0xf0);
}
// POP AF
OP(op, f1) {
    POP(AF);
}
// JP P,nn
OP(op, f2) {
    JP_COND(!(f8 & SF));
}
// DI. Interrupts are not sampled at the end of DI (UM0050 p. 236, note 7).
OP(op, f3) {
    IFF1 = IFF2 = 0;
    defer_interrupts();
}
// CALL P,nn
OP(op, f4) {
    CALL_COND(!(f8 & SF), 0xf4);
}
// PUSH AF
OP(op, f5) {
    PUSH(AF);
}
// OR n
OP(op, f6) {
    OR(ARG());
}
// RST $30
OP(op, f7) {
    RST(0x30);
}

// RET M
OP(op, f8) {
    RET_COND(f8 & SF, 0xf8);
}
// LD SP,HL
OP(op, f9) {
    sp16 = hl16;
}
// JP M,nn
OP(op, fa) {
    JP_COND(f8 & SF);
}
// EI. An interrupt waits for the end of the next instruction (UM0050 pp. 68-69).
OP(op, fb) {
    EI;
}
// CALL M,nn
OP(op, fc) {
    CALL_COND(f8 & SF, 0xfc);
}
// FD prefix
OP(op, fd) {
    extra_cycles += exec_fd(ROP());
}
// CP n
OP(op, fe) {
    CP(ARG());
}
// RST $38
OP(op, ff) {
    RST(0x38);
}
