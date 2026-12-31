#pragma once
#include "engine.hpp"
namespace iix::gs2::detail {
// The opcode implementation is derived from src/cpu.cpp. Both execution
// paths share arithmetic, bank wrapping, mode changes and stack ordering.
template <bool Checked, bool Translated>
template <bool E, bool M, bool X>
IIX_INLINE Event Engine<Checked, Translated>::execute(u8 op) {
    unsigned mode = op & 31, group = op >> 5;
    constexpr unsigned am = M ? 255 : 65535, xm = X ? 255 : 65535;
    auto flag = [&](unsigned bit, bool on) IIX_LAMBDA { r.p = (r.p & ~bit) | (on ? bit : 0); };
    auto nz = [&](unsigned v, unsigned mask) IIX_LAMBDA {
        v &= mask;
        flag(Zero, v == 0);
        flag(Negative, v & (mask / 2 + 1));
        return v;
    };
    auto acc = [&](unsigned v) IIX_LAMBDA { r.a = (r.a & ~am) | nz(v, am); };
    auto cmp = [&](unsigned lhs, unsigned rhs, unsigned mask) IIX_LAMBDA {
        flag(Carry, (lhs & mask) >= rhs);
        nz(lhs - rhs, mask);
    };
    auto arithmetic = [&](unsigned b, bool sub) IIX_LAMBDA {
        unsigned a = r.a & am;
        if (sub)
            b ^= am;
        unsigned result = a + b + (r.p & Carry);
        if (r.p & Decimal) {
            // Carry each corrected digit separately, including non-BCD inputs.
            unsigned carry = r.p & Carry;
            result = 0;
            for (unsigned shift = 0; shift < (M ? 8 : 16); shift += 4) {
                unsigned n = ((a >> shift) & 15) + ((b >> shift) & 15) + carry;
                if (shift == (M ? 4 : 12))
                    flag(Overflow, ~(a ^ b) & (a ^ (n << shift)) & (am / 2 + 1));
                if (sub) {
                    carry = n >= 16;
                    if (!carry)
                        n -= 6;
                } else {
                    carry = n >= 10;
                    if (carry)
                        n += 6;
                }
                result |= (n & 15) << shift;
            }
            flag(Carry, carry);
        } else {
            flag(Overflow, ~(a ^ b) & (a ^ result) & (am / 2 + 1));
            flag(Carry, result > am);
        }
        acc(result);
    };
    auto dp = [&](unsigned off) IIX_LAMBDA {
        if (E && !(r.d & 255))
            return u16(r.d | (off & 255));
        return u16(r.d + off);
    };
    auto pointer = [&](u16 a, bool wrap) IIX_LAMBDA {
        if ((a & 15) == 15)
            extra += 3;
        u16 next = wrap ? u16((a & 0xff00) | u8(a + 1)) : u16(a + 1);
        if constexpr (!Checked) {
            if (next == u32(a) + 1)
                return u16(read_fast<2>(a, false));
        }
        u8 lo = read(a, false);
        return word(lo, read(next, false));
    };
    auto longptr = [&](u16 a) IIX_LAMBDA {
        if ((a & 15) >= 14)
            extra += 6;
        if constexpr (!Checked) {
            if (a <= 0xfffd)
                return read_fast<3>(a, false);
        }
        const u8 lo = read(a, false);
        const u8 hi = read(u16(a + 1), false);
        return word(lo, hi) | bank(read(u16(a + 2), false));
    };
    auto absolute = [&]() IIX_LAMBDA { return bank(r.db) | operand(); };
    auto extended = [&]() IIX_LAMBDA {
        u32 v = operand();
        return v | bank(fetch());
    };
    // Direct and stack-relative data stay in bank zero across $FFFF.
    auto second = [&](u32 va) IIX_LAMBDA {
        bool local = (mode == 3 || mode == 5 || mode == 21 || ((op & 0x0c) == 4 && !(op & 1)));
        return local ? u32(u16(va + 1)) : va + 1;
    };
    auto load = [&](u32 va, bool byte, bool rmw = false) IIX_LAMBDA -> unsigned {
        if (!byte && (va & 15) == 15)
            extra += 8;
        if constexpr (!Checked) {
            if (byte)
                return read_fast<1>(va);
            if (second(va) == va + 1)
                return read_fast<2>(va);
            u8 lo = read(va);
            return word(lo, read(second(va)));
        } else {
            const auto lo = physical(va, Access::Read);
            const auto hi = byte ? Translation{} : physical(second(va), Access::Read);
            if (rmw) {
                physical(va, Access::Write);
                if (!byte)
                    physical(second(va), Access::Write);
            }
            unsigned v = checked_read(lo);
            if (!byte)
                v |= u32(checked_read(hi)) << 8;
            trace_data(va, v, byte, false);
            return v;
        }
    };
    auto store = [&](u32 va, unsigned v, bool byte) IIX_LAMBDA {
        if (!byte && (va & 3) == 3)
            ++redirect;
        if constexpr (Checked)
            trace_data(va, v, byte, true);
        if constexpr (!Checked) {
            if (!byte) {
                write_word<false>(va, second(va), v);
                return;
            }
        }
        write(va, v);
        if (!byte)
            write(second(va), v >> 8);
    };
    auto branch = [&](bool take) IIX_LAMBDA {
        int8_t rel = fetch();
        if (take) {
            const u16 next = r.pc + rel;
            if (op == 0x80 || ((next ^ r.pc) & 0xfff0))
                redirect += 2;
            r.pc = next;
        }
    };
    // ORA, AND, EOR, ADC, STA, LDA, CMP and SBC share fifteen encodings.
    if ((((mode & 1) && (mode & 15) != 11) || mode == 0x12) && op != 0x89) {
        u32 va = 0;
        switch (mode) {
        case 1:
            va = bank(r.db) | pointer(dp(fetch() + r.x), E);
            break;
        case 3:
            va = u16(r.s + fetch());
            break;
        case 5:
            va = dp(fetch());
            break;
        case 7:
            va = longptr(dp(fetch()));
            break;
        case 9:
            break;
        case 13:
            va = absolute();
            break;
        case 15:
            va = extended();
            break;
        case 17:
        case 18:
            va = bank(r.db) | pointer(dp(fetch()), E && !(r.d & 255));
            if (mode == 17)
                va = va + r.y;
            break;
        case 19:
            va = (bank(r.db) | pointer(r.s + fetch(), false)) + r.y;
            break;
        case 21:
            va = dp(fetch() + r.x);
            break;
        case 23:
            va = longptr(dp(fetch())) + r.y;
            break;
        case 25:
            va = absolute() + r.y;
            break;
        case 29:
            va = absolute() + r.x;
            break;
        case 31:
            va = extended() + r.x;
            break;
        default:
            assert(false);
        }
        if (group == 4)
            store(va, r.a, M);
        else {
            unsigned v = mode == 9 ? (M ? fetch() : operand()) : load(va, M);
            switch (group) {
            case 0:
                acc(r.a | v);
                break;
            case 1:
                acc(r.a & v);
                break;
            case 2:
                acc(r.a ^ v);
                break;
            case 3:
                arithmetic(v, false);
                break;
            case 5:
                acc(v);
                break;
            case 6:
                cmp(r.a, v, am);
                break;
            case 7:
                arithmetic(v, true);
                break;
            }
        }
        return Event::Instruction;
    }
    auto shift = [&](unsigned v) IIX_LAMBDA {
        unsigned carry = r.p & Carry;
        switch (group) {
        case 0:
        case 1:
            flag(Carry, v & (am / 2 + 1));
            v = (v << 1) | (group ? carry : 0);
            break;
        case 2:
        case 3:
            flag(Carry, v & 1);
            v = (v >> 1) | (group == 3 && carry ? am / 2 + 1 : 0);
            break;
        case 6:
            --v;
            break;
        case 7:
            ++v;
            break;
        }
        return nz(v, am);
    };
    if (mode == 16) {
        constexpr unsigned bits[] = {Negative, Overflow, Carry, Zero};
        auto mask = bits[group / 2];
        if ((prev_flags ^ r.p) & mask)
            redirect++;
        branch(bool(r.p & mask) == bool(group & 1));
    } else if ((group < 4 || group >= 6) && (mode == 6 || mode == 14 || mode == 22 || mode == 30)) {
        unsigned index = mode & 16 ? r.x : 0;
        u32 addr = mode & 8 ? absolute() + index : dp(fetch() + index);
        unsigned result = shift(load(addr, M, true));
        store(addr, result, M);
    } else
        switch (op) {
        case 0x04:
        case 0x0c:
        case 0x14:
        case 0x1c: {
            u32 addr = (op & 8) ? absolute() : dp(fetch());
            unsigned v = load(addr, M, true);
            flag(Zero, !(v & r.a));
            store(addr, op & 16 ? v & ~r.a : v | r.a, M);
            break;
        }
        case 0x08:
            push(r.p);
            break;
        case 0x28:
            r.p = pull();
            break;
        case 0x0a:
        case 0x2a:
        case 0x4a:
        case 0x6a:
            acc(shift(r.a & am));
            break;
        case 0x0b:
            push16(r.d, false);
            break;
        case 0x2b:
            r.d = nz(pull16(false), 65535);
            break;
        case 0x18:
        case 0x38:
            flag(Carry, op & 32);
            break;
        case 0x58:
        case 0x78:
            flag(Irq, op & 32);
            break;
        case 0xb8:
            flag(Overflow, false);
            break;
        case 0xd8:
        case 0xf8:
            flag(Decimal, op & 32);
            break;
        case 0x1a:
            acc(r.a + 1);
            break;
        case 0x3a:
            acc(r.a - 1);
            break;
        case 0x1b:
            r.s = r.a;
            break;
        case 0x3b:
            r.a = nz(r.s, 65535);
            break;
        case 0x20: {
            u16 dest = operand();
            push16(r.pc - 1);
            r.pc = dest;
            break;
        }
        case 0x22: {
            u32 dest = extended();
            if (!(r.s & 3))
                ++redirect;
            push(r.pb, false);
            push16(r.pc - 1, false);
            r.pb = dest >> 16;
            r.pc = dest;
            break;
        }
        case 0x24:
        case 0x2c:
        case 0x34:
        case 0x3c:
        case 0x89: {
            unsigned v;
            if (op == 0x89)
                v = M ? fetch() : operand();
            else {
                unsigned index = op & 16 ? r.x : 0;
                v = load(op & 8 ? absolute() + index : dp(fetch() + index), M);
                flag(Negative, v & (am / 2 + 1));
                flag(Overflow, v & (am / 4 + 1));
            }
            flag(Zero, !(v & r.a));
            break;
        }
        case 0x48:
            if (M)
                push(r.a);
            else
                push16(r.a);
            break;
        case 0x68:
            acc(M ? pull() : pull16());
            break;
        case 0x4b:
            push(r.pb);
            break;
        case 0x4c:
            r.pc = operand();
            break;
        case 0x5a:
            if (X)
                push(r.y);
            else
                push16(r.y);
            break;
        case 0x5b:
            r.d = nz(r.a, 65535);
            break;
        case 0x5c: {
            u32 dest = extended();
            r.pb = dest >> 16;
            r.pc = dest;
            break;
        }
        case 0x60:
            r.pc = pull16() + 1;
            break;
        case 0x62: {
            u16 rel = operand();
            push16(r.pc + rel, false);
            break;
        }
        case 0x64:
            store(dp(fetch()), 0, M);
            break;
        case 0x74:
            store(dp(fetch() + r.x), 0, M);
            break;
        case 0x6b:
            r.pc = pull16(false) + 1;
            r.pb = pull(false);
            break;
        case 0x6c:
            r.pc = pointer(operand(), false);
            break;
        case 0x7a:
            r.y = nz(X ? pull() : pull16(), xm);
            break;
        case 0x7b:
            r.a = nz(r.d, 65535);
            break;
        case 0x7c:
        case 0xfc: {
            u16 idx = operand() + r.x;
            if (op == 0xfc)
                push16(r.pc - 1, false);
            u8 lo = read(bank(r.pb) | idx, false);
            // GSSquared increments the combined address, even for $xx:FFFF.
            r.pc = word(lo, read(bank(r.pb) + idx + 1, false));
            break;
        }
        case 0x80:
            branch(true);
            break;
        case 0x82: {
            u16 rel = operand();
            r.pc += rel;
            break;
        }
        case 0x84:
        case 0x94:
            store(dp(fetch() + (op & 16 ? r.x : 0)), r.y, X);
            break;
        case 0x86:
        case 0x96:
            store(dp(fetch() + (op & 16 ? r.y : 0)), r.x, X);
            break;
        case 0x88:
            r.y = nz(r.y - 1, xm);
            break;
        case 0x8a:
            acc(r.x);
            break;
        case 0x8b:
            push(r.db);
            break;
        case 0x8c:
            store(absolute(), r.y, X);
            break;
        case 0x8e:
            store(absolute(), r.x, X);
            break;
        case 0x98:
            acc(r.y);
            break;
        case 0x9a:
            r.s = r.x;
            break;
        case 0x9b:
            r.y = nz(r.x, xm);
            break;
        case 0x9c:
        case 0x9e:
            store(absolute() + (op & 2 ? r.x : 0), 0, M);
            break;
        case 0xa0:
            r.y = nz(X ? fetch() : operand(), xm);
            break;
        case 0xa2:
            r.x = nz(X ? fetch() : operand(), xm);
            break;
        case 0xa4:
        case 0xb4:
            r.y = nz(load(dp(fetch() + (op & 16 ? r.x : 0)), X), xm);
            break;
        case 0xa6:
        case 0xb6:
            r.x = nz(load(dp(fetch() + (op & 16 ? r.y : 0)), X), xm);
            break;
        case 0xa8:
            r.y = nz(r.a, xm);
            break;
        case 0xaa:
            r.x = nz(r.a, xm);
            break;
        case 0xab:
            r.db = nz(pull(false), 255);
            break;
        case 0xac:
        case 0xbc:
            r.y = nz(load(absolute() + (op & 16 ? r.x : 0), X), xm);
            break;
        case 0xae:
        case 0xbe:
            r.x = nz(load(absolute() + (op & 16 ? r.y : 0), X), xm);
            break;
        case 0xba:
            r.x = nz(r.s, xm);
            break;
        case 0xbb:
            r.x = nz(r.y, xm);
            break;
        case 0xc0:
        case 0xe0:
            cmp(op & 32 ? r.x : r.y, X ? fetch() : operand(), xm);
            break;
        case 0xc2:
            r.p &= ~fetch();
            break;
        case 0xe2:
            r.p |= fetch();
            break;
        case 0xc4:
        case 0xcc:
        case 0xe4:
        case 0xec:
            cmp(op & 32 ? r.x : r.y, load(op & 8 ? absolute() : dp(fetch()), X), xm);
            break;
        case 0xc8:
            r.y = nz(r.y + 1, xm);
            break;
        case 0xca:
            r.x = nz(r.x - 1, xm);
            break;
        case 0xd4:
            push16(pointer(dp(fetch()), false), false);
            break;
        case 0xda:
            if (X)
                push(r.x);
            else
                push16(r.x);
            break;
        case 0xdc: {
            u32 dest = longptr(operand());
            r.pb = dest >> 16;
            r.pc = dest;
            break;
        }
        case 0xe8:
            r.x = nz(r.x + 1, xm);
            break;
        case 0xea:
            break;
        case 0xeb:
            r.a = (r.a >> 8) | (r.a << 8);
            nz(r.a, 255);
            break;
        case 0xf4:
            push16(operand(), false);
            break;
        case 0xfa:
            r.x = nz(X ? pull() : pull16(), xm);
            break;
        default:
            if constexpr (Checked)
                return system_op(op);
            else
                retry();
        }
    return Event::Instruction;
}
} // namespace iix::gs2::detail
