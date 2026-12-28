// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Rotate, shift and bit instructions with the CB prefix (UM0050 pp. 216-220).
 */

// RLC B
OP(cb, 00) {
    b8 = RLC(b8);
}
// RLC C
OP(cb, 01) {
    c8 = RLC(c8);
}
// RLC D
OP(cb, 02) {
    d8 = RLC(d8);
}
// RLC E
OP(cb, 03) {
    e8 = RLC(e8);
}
// RLC H
OP(cb, 04) {
    h8 = RLC(h8);
}
// RLC L
OP(cb, 05) {
    l8 = RLC(l8);
}
// RLC (HL)
OP(cb, 06) {
    WM(hl16, RLC(RM(hl16)));
}
// RLC A
OP(cb, 07) {
    a8 = RLC(a8);
}

// RRC B
OP(cb, 08) {
    b8 = RRC(b8);
}
// RRC C
OP(cb, 09) {
    c8 = RRC(c8);
}
// RRC D
OP(cb, 0a) {
    d8 = RRC(d8);
}
// RRC E
OP(cb, 0b) {
    e8 = RRC(e8);
}
// RRC H
OP(cb, 0c) {
    h8 = RRC(h8);
}
// RRC L
OP(cb, 0d) {
    l8 = RRC(l8);
}
// RRC (HL)
OP(cb, 0e) {
    WM(hl16, RRC(RM(hl16)));
}
// RRC A
OP(cb, 0f) {
    a8 = RRC(a8);
}

// RL B
OP(cb, 10) {
    b8 = RL(b8);
}
// RL C
OP(cb, 11) {
    c8 = RL(c8);
}
// RL D
OP(cb, 12) {
    d8 = RL(d8);
}
// RL E
OP(cb, 13) {
    e8 = RL(e8);
}
// RL H
OP(cb, 14) {
    h8 = RL(h8);
}
// RL L
OP(cb, 15) {
    l8 = RL(l8);
}
// RL (HL)
OP(cb, 16) {
    WM(hl16, RL(RM(hl16)));
}
// RL A
OP(cb, 17) {
    a8 = RL(a8);
}

// RR B
OP(cb, 18) {
    b8 = RR(b8);
}
// RR C
OP(cb, 19) {
    c8 = RR(c8);
}
// RR D
OP(cb, 1a) {
    d8 = RR(d8);
}
// RR E
OP(cb, 1b) {
    e8 = RR(e8);
}
// RR H
OP(cb, 1c) {
    h8 = RR(h8);
}
// RR L
OP(cb, 1d) {
    l8 = RR(l8);
}
// RR (HL)
OP(cb, 1e) {
    WM(hl16, RR(RM(hl16)));
}
// RR A
OP(cb, 1f) {
    a8 = RR(a8);
}

// SLA B
OP(cb, 20) {
    b8 = SLA(b8);
}
// SLA C
OP(cb, 21) {
    c8 = SLA(c8);
}
// SLA D
OP(cb, 22) {
    d8 = SLA(d8);
}
// SLA E
OP(cb, 23) {
    e8 = SLA(e8);
}
// SLA H
OP(cb, 24) {
    h8 = SLA(h8);
}
// SLA L
OP(cb, 25) {
    l8 = SLA(l8);
}
// SLA (HL)
OP(cb, 26) {
    WM(hl16, SLA(RM(hl16)));
}
// SLA A
OP(cb, 27) {
    a8 = SLA(a8);
}

// SRA B
OP(cb, 28) {
    b8 = SRA(b8);
}
// SRA C
OP(cb, 29) {
    c8 = SRA(c8);
}
// SRA D
OP(cb, 2a) {
    d8 = SRA(d8);
}
// SRA E
OP(cb, 2b) {
    e8 = SRA(e8);
}
// SRA H
OP(cb, 2c) {
    h8 = SRA(h8);
}
// SRA L
OP(cb, 2d) {
    l8 = SRA(l8);
}
// SRA (HL)
OP(cb, 2e) {
    WM(hl16, SRA(RM(hl16)));
}
// SRA A
OP(cb, 2f) {
    a8 = SRA(a8);
}

// SRL B
OP(cb, 38) {
    b8 = SRL(b8);
}
// SRL C
OP(cb, 39) {
    c8 = SRL(c8);
}
// SRL D
OP(cb, 3a) {
    d8 = SRL(d8);
}
// SRL E
OP(cb, 3b) {
    e8 = SRL(e8);
}
// SRL H
OP(cb, 3c) {
    h8 = SRL(h8);
}
// SRL L
OP(cb, 3d) {
    l8 = SRL(l8);
}
// SRL (HL)
OP(cb, 3e) {
    WM(hl16, SRL(RM(hl16)));
}
// SRL A
OP(cb, 3f) {
    a8 = SRL(a8);
}

// BIT 0,B
OP(cb, 40) {
    BIT_TEST(0, b8);
}
// BIT 0,C
OP(cb, 41) {
    BIT_TEST(0, c8);
}
// BIT 0,D
OP(cb, 42) {
    BIT_TEST(0, d8);
}
// BIT 0,E
OP(cb, 43) {
    BIT_TEST(0, e8);
}
// BIT 0,H
OP(cb, 44) {
    BIT_TEST(0, h8);
}
// BIT 0,L
OP(cb, 45) {
    BIT_TEST(0, l8);
}
// BIT 0,(HL)
OP(cb, 46) {
    BIT_TEST(0, RM(hl16));
}
// BIT 0,A
OP(cb, 47) {
    BIT_TEST(0, a8);
}

// BIT 1,B
OP(cb, 48) {
    BIT_TEST(1, b8);
}
// BIT 1,C
OP(cb, 49) {
    BIT_TEST(1, c8);
}
// BIT 1,D
OP(cb, 4a) {
    BIT_TEST(1, d8);
}
// BIT 1,E
OP(cb, 4b) {
    BIT_TEST(1, e8);
}
// BIT 1,H
OP(cb, 4c) {
    BIT_TEST(1, h8);
}
// BIT 1,L
OP(cb, 4d) {
    BIT_TEST(1, l8);
}
// BIT 1,(HL)
OP(cb, 4e) {
    BIT_TEST(1, RM(hl16));
}
// BIT 1,A
OP(cb, 4f) {
    BIT_TEST(1, a8);
}

// BIT 2,B
OP(cb, 50) {
    BIT_TEST(2, b8);
}
// BIT 2,C
OP(cb, 51) {
    BIT_TEST(2, c8);
}
// BIT 2,D
OP(cb, 52) {
    BIT_TEST(2, d8);
}
// BIT 2,E
OP(cb, 53) {
    BIT_TEST(2, e8);
}
// BIT 2,H
OP(cb, 54) {
    BIT_TEST(2, h8);
}
// BIT 2,L
OP(cb, 55) {
    BIT_TEST(2, l8);
}
// BIT 2,(HL)
OP(cb, 56) {
    BIT_TEST(2, RM(hl16));
}
// BIT 2,A
OP(cb, 57) {
    BIT_TEST(2, a8);
}

// BIT 3,B
OP(cb, 58) {
    BIT_TEST(3, b8);
}
// BIT 3,C
OP(cb, 59) {
    BIT_TEST(3, c8);
}
// BIT 3,D
OP(cb, 5a) {
    BIT_TEST(3, d8);
}
// BIT 3,E
OP(cb, 5b) {
    BIT_TEST(3, e8);
}
// BIT 3,H
OP(cb, 5c) {
    BIT_TEST(3, h8);
}
// BIT 3,L
OP(cb, 5d) {
    BIT_TEST(3, l8);
}
// BIT 3,(HL)
OP(cb, 5e) {
    BIT_TEST(3, RM(hl16));
}
// BIT 3,A
OP(cb, 5f) {
    BIT_TEST(3, a8);
}

// BIT 4,B
OP(cb, 60) {
    BIT_TEST(4, b8);
}
// BIT 4,C
OP(cb, 61) {
    BIT_TEST(4, c8);
}
// BIT 4,D
OP(cb, 62) {
    BIT_TEST(4, d8);
}
// BIT 4,E
OP(cb, 63) {
    BIT_TEST(4, e8);
}
// BIT 4,H
OP(cb, 64) {
    BIT_TEST(4, h8);
}
// BIT 4,L
OP(cb, 65) {
    BIT_TEST(4, l8);
}
// BIT 4,(HL)
OP(cb, 66) {
    BIT_TEST(4, RM(hl16));
}
// BIT 4,A
OP(cb, 67) {
    BIT_TEST(4, a8);
}

// BIT 5,B
OP(cb, 68) {
    BIT_TEST(5, b8);
}
// BIT 5,C
OP(cb, 69) {
    BIT_TEST(5, c8);
}
// BIT 5,D
OP(cb, 6a) {
    BIT_TEST(5, d8);
}
// BIT 5,E
OP(cb, 6b) {
    BIT_TEST(5, e8);
}
// BIT 5,H
OP(cb, 6c) {
    BIT_TEST(5, h8);
}
// BIT 5,L
OP(cb, 6d) {
    BIT_TEST(5, l8);
}
// BIT 5,(HL)
OP(cb, 6e) {
    BIT_TEST(5, RM(hl16));
}
// BIT 5,A
OP(cb, 6f) {
    BIT_TEST(5, a8);
}

// BIT 6,B
OP(cb, 70) {
    BIT_TEST(6, b8);
}
// BIT 6,C
OP(cb, 71) {
    BIT_TEST(6, c8);
}
// BIT 6,D
OP(cb, 72) {
    BIT_TEST(6, d8);
}
// BIT 6,E
OP(cb, 73) {
    BIT_TEST(6, e8);
}
// BIT 6,H
OP(cb, 74) {
    BIT_TEST(6, h8);
}
// BIT 6,L
OP(cb, 75) {
    BIT_TEST(6, l8);
}
// BIT 6,(HL)
OP(cb, 76) {
    BIT_TEST(6, RM(hl16));
}
// BIT 6,A
OP(cb, 77) {
    BIT_TEST(6, a8);
}

// BIT 7,B
OP(cb, 78) {
    BIT_TEST(7, b8);
}
// BIT 7,C
OP(cb, 79) {
    BIT_TEST(7, c8);
}
// BIT 7,D
OP(cb, 7a) {
    BIT_TEST(7, d8);
}
// BIT 7,E
OP(cb, 7b) {
    BIT_TEST(7, e8);
}
// BIT 7,H
OP(cb, 7c) {
    BIT_TEST(7, h8);
}
// BIT 7,L
OP(cb, 7d) {
    BIT_TEST(7, l8);
}
// BIT 7,(HL)
OP(cb, 7e) {
    BIT_TEST(7, RM(hl16));
}
// BIT 7,A
OP(cb, 7f) {
    BIT_TEST(7, a8);
}

// RES 0,B
OP(cb, 80) {
    b8 = RES(0, b8);
}
// RES 0,C
OP(cb, 81) {
    c8 = RES(0, c8);
}
// RES 0,D
OP(cb, 82) {
    d8 = RES(0, d8);
}
// RES 0,E
OP(cb, 83) {
    e8 = RES(0, e8);
}
// RES 0,H
OP(cb, 84) {
    h8 = RES(0, h8);
}
// RES 0,L
OP(cb, 85) {
    l8 = RES(0, l8);
}
// RES 0,(HL)
OP(cb, 86) {
    WM(hl16, RES(0, RM(hl16)));
}
// RES 0,A
OP(cb, 87) {
    a8 = RES(0, a8);
}

// RES 1,B
OP(cb, 88) {
    b8 = RES(1, b8);
}
// RES 1,C
OP(cb, 89) {
    c8 = RES(1, c8);
}
// RES 1,D
OP(cb, 8a) {
    d8 = RES(1, d8);
}
// RES 1,E
OP(cb, 8b) {
    e8 = RES(1, e8);
}
// RES 1,H
OP(cb, 8c) {
    h8 = RES(1, h8);
}
// RES 1,L
OP(cb, 8d) {
    l8 = RES(1, l8);
}
// RES 1,(HL)
OP(cb, 8e) {
    WM(hl16, RES(1, RM(hl16)));
}
// RES 1,A
OP(cb, 8f) {
    a8 = RES(1, a8);
}

// RES 2,B
OP(cb, 90) {
    b8 = RES(2, b8);
}
// RES 2,C
OP(cb, 91) {
    c8 = RES(2, c8);
}
// RES 2,D
OP(cb, 92) {
    d8 = RES(2, d8);
}
// RES 2,E
OP(cb, 93) {
    e8 = RES(2, e8);
}
// RES 2,H
OP(cb, 94) {
    h8 = RES(2, h8);
}
// RES 2,L
OP(cb, 95) {
    l8 = RES(2, l8);
}
// RES 2,(HL)
OP(cb, 96) {
    WM(hl16, RES(2, RM(hl16)));
}
// RES 2,A
OP(cb, 97) {
    a8 = RES(2, a8);
}

// RES 3,B
OP(cb, 98) {
    b8 = RES(3, b8);
}
// RES 3,C
OP(cb, 99) {
    c8 = RES(3, c8);
}
// RES 3,D
OP(cb, 9a) {
    d8 = RES(3, d8);
}
// RES 3,E
OP(cb, 9b) {
    e8 = RES(3, e8);
}
// RES 3,H
OP(cb, 9c) {
    h8 = RES(3, h8);
}
// RES 3,L
OP(cb, 9d) {
    l8 = RES(3, l8);
}
// RES 3,(HL)
OP(cb, 9e) {
    WM(hl16, RES(3, RM(hl16)));
}
// RES 3,A
OP(cb, 9f) {
    a8 = RES(3, a8);
}

// RES 4,B
OP(cb, a0) {
    b8 = RES(4, b8);
}
// RES 4,C
OP(cb, a1) {
    c8 = RES(4, c8);
}
// RES 4,D
OP(cb, a2) {
    d8 = RES(4, d8);
}
// RES 4,E
OP(cb, a3) {
    e8 = RES(4, e8);
}
// RES 4,H
OP(cb, a4) {
    h8 = RES(4, h8);
}
// RES 4,L
OP(cb, a5) {
    l8 = RES(4, l8);
}
// RES 4,(HL)
OP(cb, a6) {
    WM(hl16, RES(4, RM(hl16)));
}
// RES 4,A
OP(cb, a7) {
    a8 = RES(4, a8);
}

// RES 5,B
OP(cb, a8) {
    b8 = RES(5, b8);
}
// RES 5,C
OP(cb, a9) {
    c8 = RES(5, c8);
}
// RES 5,D
OP(cb, aa) {
    d8 = RES(5, d8);
}
// RES 5,E
OP(cb, ab) {
    e8 = RES(5, e8);
}
// RES 5,H
OP(cb, ac) {
    h8 = RES(5, h8);
}
// RES 5,L
OP(cb, ad) {
    l8 = RES(5, l8);
}
// RES 5,(HL)
OP(cb, ae) {
    WM(hl16, RES(5, RM(hl16)));
}
// RES 5,A
OP(cb, af) {
    a8 = RES(5, a8);
}

// RES 6,B
OP(cb, b0) {
    b8 = RES(6, b8);
}
// RES 6,C
OP(cb, b1) {
    c8 = RES(6, c8);
}
// RES 6,D
OP(cb, b2) {
    d8 = RES(6, d8);
}
// RES 6,E
OP(cb, b3) {
    e8 = RES(6, e8);
}
// RES 6,H
OP(cb, b4) {
    h8 = RES(6, h8);
}
// RES 6,L
OP(cb, b5) {
    l8 = RES(6, l8);
}
// RES 6,(HL)
OP(cb, b6) {
    WM(hl16, RES(6, RM(hl16)));
}
// RES 6,A
OP(cb, b7) {
    a8 = RES(6, a8);
}

// RES 7,B
OP(cb, b8) {
    b8 = RES(7, b8);
}
// RES 7,C
OP(cb, b9) {
    c8 = RES(7, c8);
}
// RES 7,D
OP(cb, ba) {
    d8 = RES(7, d8);
}
// RES 7,E
OP(cb, bb) {
    e8 = RES(7, e8);
}
// RES 7,H
OP(cb, bc) {
    h8 = RES(7, h8);
}
// RES 7,L
OP(cb, bd) {
    l8 = RES(7, l8);
}
// RES 7,(HL)
OP(cb, be) {
    WM(hl16, RES(7, RM(hl16)));
}
// RES 7,A
OP(cb, bf) {
    a8 = RES(7, a8);
}

// SET 0,B
OP(cb, c0) {
    b8 = SET(0, b8);
}
// SET 0,C
OP(cb, c1) {
    c8 = SET(0, c8);
}
// SET 0,D
OP(cb, c2) {
    d8 = SET(0, d8);
}
// SET 0,E
OP(cb, c3) {
    e8 = SET(0, e8);
}
// SET 0,H
OP(cb, c4) {
    h8 = SET(0, h8);
}
// SET 0,L
OP(cb, c5) {
    l8 = SET(0, l8);
}
// SET 0,(HL)
OP(cb, c6) {
    WM(hl16, SET(0, RM(hl16)));
}
// SET 0,A
OP(cb, c7) {
    a8 = SET(0, a8);
}

// SET 1,B
OP(cb, c8) {
    b8 = SET(1, b8);
}
// SET 1,C
OP(cb, c9) {
    c8 = SET(1, c8);
}
// SET 1,D
OP(cb, ca) {
    d8 = SET(1, d8);
}
// SET 1,E
OP(cb, cb) {
    e8 = SET(1, e8);
}
// SET 1,H
OP(cb, cc) {
    h8 = SET(1, h8);
}
// SET 1,L
OP(cb, cd) {
    l8 = SET(1, l8);
}
// SET 1,(HL)
OP(cb, ce) {
    WM(hl16, SET(1, RM(hl16)));
}
// SET 1,A
OP(cb, cf) {
    a8 = SET(1, a8);
}

// SET 2,B
OP(cb, d0) {
    b8 = SET(2, b8);
}
// SET 2,C
OP(cb, d1) {
    c8 = SET(2, c8);
}
// SET 2,D
OP(cb, d2) {
    d8 = SET(2, d8);
}
// SET 2,E
OP(cb, d3) {
    e8 = SET(2, e8);
}
// SET 2,H
OP(cb, d4) {
    h8 = SET(2, h8);
}
// SET 2,L
OP(cb, d5) {
    l8 = SET(2, l8);
}
// SET 2,(HL)
OP(cb, d6) {
    WM(hl16, SET(2, RM(hl16)));
}
// SET 2,A
OP(cb, d7) {
    a8 = SET(2, a8);
}

// SET 3,B
OP(cb, d8) {
    b8 = SET(3, b8);
}
// SET 3,C
OP(cb, d9) {
    c8 = SET(3, c8);
}
// SET 3,D
OP(cb, da) {
    d8 = SET(3, d8);
}
// SET 3,E
OP(cb, db) {
    e8 = SET(3, e8);
}
// SET 3,H
OP(cb, dc) {
    h8 = SET(3, h8);
}
// SET 3,L
OP(cb, dd) {
    l8 = SET(3, l8);
}
// SET 3,(HL)
OP(cb, de) {
    WM(hl16, SET(3, RM(hl16)));
}
// SET 3,A
OP(cb, df) {
    a8 = SET(3, a8);
}

// SET 4,B
OP(cb, e0) {
    b8 = SET(4, b8);
}
// SET 4,C
OP(cb, e1) {
    c8 = SET(4, c8);
}
// SET 4,D
OP(cb, e2) {
    d8 = SET(4, d8);
}
// SET 4,E
OP(cb, e3) {
    e8 = SET(4, e8);
}
// SET 4,H
OP(cb, e4) {
    h8 = SET(4, h8);
}
// SET 4,L
OP(cb, e5) {
    l8 = SET(4, l8);
}
// SET 4,(HL)
OP(cb, e6) {
    WM(hl16, SET(4, RM(hl16)));
}
// SET 4,A
OP(cb, e7) {
    a8 = SET(4, a8);
}

// SET 5,B
OP(cb, e8) {
    b8 = SET(5, b8);
}
// SET 5,C
OP(cb, e9) {
    c8 = SET(5, c8);
}
// SET 5,D
OP(cb, ea) {
    d8 = SET(5, d8);
}
// SET 5,E
OP(cb, eb) {
    e8 = SET(5, e8);
}
// SET 5,H
OP(cb, ec) {
    h8 = SET(5, h8);
}
// SET 5,L
OP(cb, ed) {
    l8 = SET(5, l8);
}
// SET 5,(HL)
OP(cb, ee) {
    WM(hl16, SET(5, RM(hl16)));
}
// SET 5,A
OP(cb, ef) {
    a8 = SET(5, a8);
}

// SET 6,B
OP(cb, f0) {
    b8 = SET(6, b8);
}
// SET 6,C
OP(cb, f1) {
    c8 = SET(6, c8);
}
// SET 6,D
OP(cb, f2) {
    d8 = SET(6, d8);
}
// SET 6,E
OP(cb, f3) {
    e8 = SET(6, e8);
}
// SET 6,H
OP(cb, f4) {
    h8 = SET(6, h8);
}
// SET 6,L
OP(cb, f5) {
    l8 = SET(6, l8);
}
// SET 6,(HL)
OP(cb, f6) {
    WM(hl16, SET(6, RM(hl16)));
}
// SET 6,A
OP(cb, f7) {
    a8 = SET(6, a8);
}

// SET 7,B
OP(cb, f8) {
    b8 = SET(7, b8);
}
// SET 7,C
OP(cb, f9) {
    c8 = SET(7, c8);
}
// SET 7,D
OP(cb, fa) {
    d8 = SET(7, d8);
}
// SET 7,E
OP(cb, fb) {
    e8 = SET(7, e8);
}
// SET 7,H
OP(cb, fc) {
    h8 = SET(7, h8);
}
// SET 7,L
OP(cb, fd) {
    l8 = SET(7, l8);
}
// SET 7,(HL)
OP(cb, fe) {
    WM(hl16, SET(7, RM(hl16)));
}
// SET 7,A
OP(cb, ff) {
    a8 = SET(7, a8);
}
