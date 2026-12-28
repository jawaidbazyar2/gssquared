// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Instructions with the ED prefix (UM0050 pp. 211-236; pp. 251-280 for bus
 *   cycle order).
 */

// IN0 B,(n). IN0 sets flags like IN r,(C) (UM0050 p. 231).
OP(ed, 00) {
    unsigned n = ARG();
    b8 = IN(n);
    f8 = (f8 & CF) | SZP[b8];
}
// OUT0 (n),B
OP(ed, 01) {
    unsigned n = ARG();
    OUT(n, b8);
}
// TST B
OP(ed, 04) {
    TST(b8);
}

// IN0 C,(n)
OP(ed, 08) {
    unsigned n = ARG();
    c8 = IN(n);
    f8 = (f8 & CF) | SZP[c8];
}
// OUT0 (n),C
OP(ed, 09) {
    unsigned n = ARG();
    OUT(n, c8);
}
// TST C
OP(ed, 0c) {
    TST(c8);
}

// IN0 D,(n)
OP(ed, 10) {
    unsigned n = ARG();
    d8 = IN(n);
    f8 = (f8 & CF) | SZP[d8];
}
// OUT0 (n),D
OP(ed, 11) {
    unsigned n = ARG();
    OUT(n, d8);
}
// TST D
OP(ed, 14) {
    TST(d8);
}

// IN0 E,(n)
OP(ed, 18) {
    unsigned n = ARG();
    e8 = IN(n);
    f8 = (f8 & CF) | SZP[e8];
}
// OUT0 (n),E
OP(ed, 19) {
    unsigned n = ARG();
    OUT(n, e8);
}
// TST E
OP(ed, 1c) {
    TST(e8);
}

// IN0 H,(n)
OP(ed, 20) {
    unsigned n = ARG();
    h8 = IN(n);
    f8 = (f8 & CF) | SZP[h8];
}
// OUT0 (n),H
OP(ed, 21) {
    unsigned n = ARG();
    OUT(n, h8);
}
// TST H
OP(ed, 24) {
    TST(h8);
}

// IN0 L,(n)
OP(ed, 28) {
    unsigned n = ARG();
    l8 = IN(n);
    f8 = (f8 & CF) | SZP[l8];
}
// OUT0 (n),L
OP(ed, 29) {
    unsigned n = ARG();
    OUT(n, l8);
}
// TST L
OP(ed, 2c) {
    TST(l8);
}

// IN0 F,(n)
OP(ed, 30) {
    unsigned n = ARG();
    uint8_t res = IN(n);
    f8 = (f8 & CF) | SZP[res];
}
// TST (HL)
OP(ed, 34) {
    TST(RM(hl16));
}

// IN0 A,(n)
OP(ed, 38) {
    unsigned n = ARG();
    a8 = IN(n);
    f8 = (f8 & CF) | SZP[a8];
}
// OUT0 (n),A
OP(ed, 39) {
    unsigned n = ARG();
    OUT(n, a8);
}
// TST A
OP(ed, 3c) {
    TST(a8);
}

// IN B,(C)
OP(ed, 40) {
    b8 = IN(bc16);
    f8 = (f8 & CF) | SZP[b8];
}
// OUT (C),B
OP(ed, 41) {
    OUT(bc16, b8);
}
// SBC HL,BC
OP(ed, 42) {
    SBC16(BC);
}
// LD (nn),BC
OP(ed, 43) {
    ea = ARG16();
    WM16(ea, &BC);
}
// NEG
OP(ed, 44) {
    NEG;
}
// RETN
OP(ed, 45) {
    RETN;
}
// IM 0
OP(ed, 46) {
    IM = 0;
}
// LD I,A
OP(ed, 47) {
    LD_I_A;
}

// IN C,(C)
OP(ed, 48) {
    c8 = IN(bc16);
    f8 = (f8 & CF) | SZP[c8];
}
// OUT (C),C
OP(ed, 49) {
    OUT(bc16, c8);
}
// ADC HL,BC
OP(ed, 4a) {
    ADC16(BC);
}
// LD BC,(nn)
OP(ed, 4b) {
    ea = ARG16();
    RM16(ea, &BC);
}
// MLT BC
OP(ed, 4c) {
    MLT(BC);
}
// RETI
OP(ed, 4d) {
    RETI;
}
// LD R,A
OP(ed, 4f) {
    LD_R_A;
}

// IN D,(C)
OP(ed, 50) {
    d8 = IN(bc16);
    f8 = (f8 & CF) | SZP[d8];
}
// OUT (C),D
OP(ed, 51) {
    OUT(bc16, d8);
}
// SBC HL,DE
OP(ed, 52) {
    SBC16(DE);
}
// LD (nn),DE
OP(ed, 53) {
    ea = ARG16();
    WM16(ea, &DE);
}
// IM 1
OP(ed, 56) {
    IM = 1;
}
// LD A,I
OP(ed, 57) {
    LD_A_I;
}

// IN E,(C)
OP(ed, 58) {
    e8 = IN(bc16);
    f8 = (f8 & CF) | SZP[e8];
}
// OUT (C),E
OP(ed, 59) {
    OUT(bc16, e8);
}
// ADC HL,DE
OP(ed, 5a) {
    ADC16(DE);
}
// LD DE,(nn)
OP(ed, 5b) {
    ea = ARG16();
    RM16(ea, &DE);
}
// MLT DE
OP(ed, 5c) {
    MLT(DE);
}
// IM 2
OP(ed, 5e) {
    IM = 2;
}
// LD A,R
OP(ed, 5f) {
    LD_A_R;
}

// IN H,(C)
OP(ed, 60) {
    h8 = IN(bc16);
    f8 = (f8 & CF) | SZP[h8];
}
// OUT (C),H
OP(ed, 61) {
    OUT(bc16, h8);
}
// SBC HL,HL
OP(ed, 62) {
    SBC16(HL);
}
// LD (nn),HL
OP(ed, 63) {
    ea = ARG16();
    WM16(ea, &HL);
}
// TST n
OP(ed, 64) {
    unsigned m = ARG();
    TST(m);
}
// RRD
OP(ed, 67) {
    RRD;
}

// IN L,(C)
OP(ed, 68) {
    l8 = IN(bc16);
    f8 = (f8 & CF) | SZP[l8];
}
// OUT (C),L
OP(ed, 69) {
    OUT(bc16, l8);
}
// ADC HL,HL
OP(ed, 6a) {
    ADC16(HL);
}
// LD HL,(nn)
OP(ed, 6b) {
    ea = ARG16();
    RM16(ea, &HL);
}
// MLT HL
OP(ed, 6c) {
    MLT(HL);
}
// RLD
OP(ed, 6f) {
    RLD;
}

// IN F,(C)
OP(ed, 70) {
    uint8_t res = IN(bc16);
    f8 = (f8 & CF) | SZP[res];
}
// SBC HL,SP
OP(ed, 72) {
    SBC16(SP);
}
// LD (nn),SP
OP(ed, 73) {
    ea = ARG16();
    WM16(ea, &SP);
}
// TSTIO n. Tests port C with a mask: sets H and clears C (UM0050 pp. 233-234).
OP(ed, 74) {
    unsigned m = ARG();
    f8 = HF | SZP[IN(c8) & m];
}
// SLP. What stops and how long wakeup takes depends on IOCR, CCR and silicon
// revision (UM0050 pp. 34-41).
OP(ed, 76) {
    SLP;
}

// IN A,(C)
OP(ed, 78) {
    a8 = IN(bc16);
    f8 = (f8 & CF) | SZP[a8];
}
// OUT (C),A
OP(ed, 79) {
    OUT(bc16, a8);
}
// ADC HL,SP
OP(ed, 7a) {
    ADC16(SP);
}
// LD SP,(nn)
OP(ed, 7b) {
    ea = ARG16();
    RM16(ea, &SP);
}
// MLT SP
OP(ed, 7c) {
    MLT(SP);
}

// OTIM
OP(ed, 83) {
    OTIM;
}

// OTDM
OP(ed, 8b) {
    OTDM;
}

// OTIMR
OP(ed, 93) {
    OTIMR;
}

// OTDMR
OP(ed, 9b) {
    OTDMR;
}

// LDI
OP(ed, a0) {
    LDI;
}
// CPI
OP(ed, a1) {
    CPI;
}
// INI
OP(ed, a2) {
    INI;
}
// OUTI
OP(ed, a3) {
    OUTI;
}

// LDD
OP(ed, a8) {
    LDD;
}
// CPD
OP(ed, a9) {
    CPD;
}
// IND
OP(ed, aa) {
    IND;
}
// OUTD
OP(ed, ab) {
    OUTD;
}

// LDIR
OP(ed, b0) {
    LDIR;
}
// CPIR
OP(ed, b1) {
    CPIR;
}
// INIR
OP(ed, b2) {
    INIR;
}
// OTIR
OP(ed, b3) {
    OTIR;
}

// LDDR
OP(ed, b8) {
    LDDR;
}
// CPDR
OP(ed, b9) {
    CPDR;
}
// INDR
OP(ed, ba) {
    INDR;
}
// OTDR
OP(ed, bb) {
    OTDR;
}
