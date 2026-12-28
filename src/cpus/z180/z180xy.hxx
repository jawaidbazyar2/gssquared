// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   DD CB and FD CB bit instructions (UM0050 pp. 216-220). ea is the address
 *   IX+d or IY+d, set by the decoder.
 */

// RLC (XY+d)
OP(xycb, 06) {
    WM(ea, RLC(RM(ea)));
}

// RRC (XY+d)
OP(xycb, 0e) {
    WM(ea, RRC(RM(ea)));
}

// RL (XY+d)
OP(xycb, 16) {
    WM(ea, RL(RM(ea)));
}

// RR (XY+d)
OP(xycb, 1e) {
    WM(ea, RR(RM(ea)));
}

// SLA (XY+d)
OP(xycb, 26) {
    WM(ea, SLA(RM(ea)));
}

// SRA (XY+d)
OP(xycb, 2e) {
    WM(ea, SRA(RM(ea)));
}

// SRL (XY+d)
OP(xycb, 3e) {
    WM(ea, SRL(RM(ea)));
}

// BIT 0,(XY+d)
OP(xycb, 46) {
    BIT_XY(0, RM(ea));
}

// BIT 1,(XY+d)
OP(xycb, 4e) {
    BIT_XY(1, RM(ea));
}

// BIT 2,(XY+d)
OP(xycb, 56) {
    BIT_XY(2, RM(ea));
}

// BIT 3,(XY+d)
OP(xycb, 5e) {
    BIT_XY(3, RM(ea));
}

// BIT 4,(XY+d)
OP(xycb, 66) {
    BIT_XY(4, RM(ea));
}

// BIT 5,(XY+d)
OP(xycb, 6e) {
    BIT_XY(5, RM(ea));
}

// BIT 6,(XY+d)
OP(xycb, 76) {
    BIT_XY(6, RM(ea));
}

// BIT 7,(XY+d)
OP(xycb, 7e) {
    BIT_XY(7, RM(ea));
}

// RES 0,(XY+d)
OP(xycb, 86) {
    WM(ea, RES(0, RM(ea)));
}

// RES 1,(XY+d)
OP(xycb, 8e) {
    WM(ea, RES(1, RM(ea)));
}

// RES 2,(XY+d)
OP(xycb, 96) {
    WM(ea, RES(2, RM(ea)));
}

// RES 3,(XY+d)
OP(xycb, 9e) {
    WM(ea, RES(3, RM(ea)));
}

// RES 4,(XY+d)
OP(xycb, a6) {
    WM(ea, RES(4, RM(ea)));
}

// RES 5,(XY+d)
OP(xycb, ae) {
    WM(ea, RES(5, RM(ea)));
}

// RES 6,(XY+d)
OP(xycb, b6) {
    WM(ea, RES(6, RM(ea)));
}

// RES 7,(XY+d)
OP(xycb, be) {
    WM(ea, RES(7, RM(ea)));
}

// SET 0,(XY+d)
OP(xycb, c6) {
    WM(ea, SET(0, RM(ea)));
}

// SET 1,(XY+d)
OP(xycb, ce) {
    WM(ea, SET(1, RM(ea)));
}

// SET 2,(XY+d)
OP(xycb, d6) {
    WM(ea, SET(2, RM(ea)));
}

// SET 3,(XY+d)
OP(xycb, de) {
    WM(ea, SET(3, RM(ea)));
}

// SET 4,(XY+d)
OP(xycb, e6) {
    WM(ea, SET(4, RM(ea)));
}

// SET 5,(XY+d)
OP(xycb, ee) {
    WM(ea, SET(5, RM(ea)));
}

// SET 6,(XY+d)
OP(xycb, f6) {
    WM(ea, SET(6, RM(ea)));
}

// SET 7,(XY+d)
OP(xycb, fe) {
    WM(ea, SET(7, RM(ea)));
}
