#include "M5074x.hpp"
#include "M740Opcodes.hpp"
#include <algorithm>

namespace m740 {

bool M5074x::load_rom(const uint8_t *image, size_t size) {
    if (!image || (size != 3072 && size != 4096)) return false;
    rom.fill(0xFF);
    std::copy_n(image, size, rom.end() - size);
    status = State::Running;
    power_on();
    return true;
}

void M5074x::power_on() {
    if (status == State::NoRom) return;
    ram.fill(0);
    for (auto &port : ports) port.latch = port.direction = 0;
    irq = control = stale_irq = stale_x = 0;
    pre12 = timer1 = timer2 = {};
    pre_x.load(0xFF);
    timer_x.load(1);
    until_tick = 4;
    pulse_high = true;
    restarting = false;
    r = {};
    r.pc = word(0x1FFE);
    elapsed = 0;
    status = State::Running;
    connect(pins);
}

void M5074x::connect(Pins *sink) {
    pins = sink;
    if (!pins) return;
    for (size_t i = 0; i < ports.size(); ++i) notify_port(i);
    pins->cntr_changed(pulse_high, mode() == Pulse, elapsed);
}

void M5074x::notify_port(size_t i) {
    const auto &port = ports[i];
    if (pins) pins->port_changed(Port(i), port.driven(), port.direction, elapsed);
}

static int port_index(uint16_t addr) {
    if (addr >= 0xE0 && addr <= 0xE5) return (addr - 0xE0) / 2;
    return addr == 0xE8 || addr == 0xE9 ? 3 : -1;
}

uint8_t M5074x::read(uint16_t addr) const {
    addr &= 0x1FFF;
    if (addr < ram.size()) return ram[addr];
    if (addr >= 0x1000) return rom[addr - 0x1000];
    int i = port_index(addr);
    if (i >= 0) return addr & 1 ? ports[i].direction : ports[i].read();
    switch (addr) {
        case 0xF9: return pre12.value;
        case 0xFA: return timer1.value;
        case 0xFB: return timer2.value;
        case 0xFC: return pre_x.value;
        case 0xFD: return timer_x.value;
        case 0xFE: return irq;
        case 0xFF: return control;
        default: return 0xFF; // Includes unconnected R pins.
    }
}

void M5074x::write(uint16_t addr, uint8_t value) {
    addr &= 0x1FFF;
    if (addr < ram.size()) {
        ram[addr] = value;
        return;
    }
    int i = port_index(addr);
    if (i >= 0) {
        auto &port = ports[i];
        const auto old = port;
        if (addr & 1) port.direction = value;
        else port.latch = value;
        if (old.direction != port.direction || old.driven() != port.driven()) notify_port(i);
        return;
    }
    // Request flags are hardware-set, software-clear. A following BBC/BBS
    // still sees the old request for one instruction (Mitsubishi, section 2).
    switch (addr) {
        case 0xF9: pre12.load(value); break;
        case 0xFA: timer1.load(value); break;
        case 0xFB: timer2.load(value); break;
        case 0xFC: pre_x.load(value); break;
        case 0xFD: timer_x.load(value); break;
        case 0xFE:
            stale_irq = irq & ~value & 0xAA;
            irq = value & (irq | 0x55);
            break;
        case 0xFF: {
            bool driving = mode() == Pulse;
            stale_x = control & ~value & 0x80;
            control = value & (control | 0x6F);
            if (pins && driving != (mode() == Pulse))
                pins->cntr_changed(pulse_high, mode() == Pulse, elapsed);
            break;
        }
    }
}

void M5074x::set_int(bool high) {
    if (int_high && !high) irq |= 0x02;
    int_high = high;
}

void M5074x::set_cntr(bool high) {
    if (high == cntr_high) return;
    cntr_high = high;
    if (mode() == Pulse) return;
    if (!high) irq |= 0x80;
    else if (mode() == Events && status == State::Running) tick_x();
}

// Prescaler divides by n+2. Timers request on the input pulse following
// the zero count. Treat the undocumented zero reload setting as disabled.
bool M5074x::Counter::tick(bool prescaler) {
    if (!reload) return false;
    if (value) {
        --value;
        return false;
    }
    if (prescaler && !delay) {
        delay = true;
        return false;
    }
    load(reload);
    return true;
}

void M5074x::tick_x() {
    if ((control & 0x20) || !pre_x.tick(true) || !timer_x.tick()) return;
    control |= 0x80;
    if (restarting) {
        restarting = false;
        status = State::Running;
    } else if (mode() == Pulse) {
        pulse_high = !pulse_high;
        if (pins) pins->cntr_changed(pulse_high, true, elapsed);
    }
}

void M5074x::advance(unsigned cycles) {
    // CREF/16 is one timer input per four execution cycles. Preserve phase
    // across instructions and batches, including pulses inside an instruction.
    while (cycles >= until_tick) {
        elapsed += until_tick;
        cycles -= until_tick;
        until_tick = 4;
        if (pre12.tick(true)) {
            if (timer1.tick()) irq |= 0x20;
            if (timer2.tick()) irq |= 0x08;
        }
        if (restarting || mode() == Timer || mode() == Pulse || (mode() == Width && !cntr_high))
            tick_x();
    }
    until_tick -= cycles;
    elapsed += cycles;
}

uint16_t M5074x::pending_vector() const {
    if (r.p & I) return 0;
    const uint8_t pending = irq & (irq << 1) & 0xAA;
    if (pending & 0x80) return 0x1FFC;
    if ((control & 0xC0) == 0xC0) return 0x1FFA;
    if (pending & 0x20) return 0x1FF8;
    if (pending & 0x08) return 0x1FF6;
    if (pending & 0x02) return 0x1FF4;
    return 0;
}

unsigned M5074x::interrupt(uint16_t vector) {
    switch (vector) {
        case 0x1FFC: irq &= ~0x80; break;
        case 0x1FFA: control &= ~0x80; break;
        case 0x1FF8: irq &= ~0x20; break;
        case 0x1FF6: irq &= ~0x08; break;
        case 0x1FF4: irq &= ~0x02; break;
    }
    push(r.pc >> 8);
    push(r.pc);
    push(r.p & ~B);
    r.p |= I;
    r.pc = word(vector);
    stale_irq = stale_x = 0;
    advance(7);
    return 7;
}

uint16_t M5074x::word(uint16_t addr) const {
    return read(addr) | (read(addr + 1) << 8);
}

void M5074x::flag(Flag bit, bool set) {
    if (set) r.p |= bit;
    else r.p &= ~bit;
}

uint8_t M5074x::nz(uint8_t value) {
    flag(N, value & 0x80);
    flag(Z, value == 0);
    return value;
}

uint8_t M5074x::arithmetic(uint8_t lhs, uint8_t rhs, bool subtract) {
    const int carry = r.p & C;
    const int addend = subtract ? (rhs ^ 0xFF) : rhs;
    int sum = lhs + addend + carry;
    flag(V, (~(lhs ^ addend) & (lhs ^ sum) & 0x80) != 0);
    flag(C, sum > 255);
    // Use adjusted N/Z and binary V pending verification on Mitsubishi silicon.
    if (r.p & D) {
        if (subtract) {
            if ((lhs & 15) < (rhs & 15) + 1 - carry) sum -= 6;
            if (!(r.p & C)) sum -= 0x60;
        } else {
            if ((lhs & 15) + (rhs & 15) + carry > 9) sum += 6;
            if (sum > 0x99) sum += 0x60;
            flag(C, sum > 255);
        }
    }
    return nz(sum);
}

M5074x::State M5074x::run_until(uint64_t target) {
    yield_requested = false;
    while (elapsed < target && !yield_requested) {
        if (status == State::Stopped) {
            if (!restarting && pending_vector() && !(control & 0x20)) restarting = true;
            if (!restarting) {
                elapsed = target; // Time passes with the oscillator and divider frozen.
                break;
            }
            advance(std::min<uint64_t>(target - elapsed, until_tick));
        } else if (!step()) break;
    }
    return status;
}

// Inline into run_until() while keeping an external entry point for single stepping.
#if defined(__OPTIMIZE__) && (defined(__clang__) || defined(__GNUC__))
__attribute__((always_inline))
#endif
unsigned M5074x::step() {
    if (status != State::Running) return 0;
    if (auto vector = pending_vector()) return interrupt(vector);
    const uint8_t code = read(r.pc);
    const Opcode op = opcodes[code];
    if (op.operation == Op::Invalid) {
        status = State::InvalidOpcode; // Keep PC on the offending byte.
        return 0;
    }
    ++r.pc;
    unsigned cost = op.cycles;
    auto fetch = [&]() { return read(r.pc++); };
    auto pointer = [&](uint8_t zp) {
        return read(zp) | (read(uint8_t(zp + 1)) << 8);
    };
    uint16_t addr = 0;
    uint8_t offset = 0;
    switch (op.mode) {
        case Zp: case BitZp: addr = fetch(); break;
        case ZpX: addr = uint8_t(fetch() + r.x); break;
        case ZpY: addr = uint8_t(fetch() + r.y); break;
        case Immediate: addr = r.pc++; break;
        case Abs: case AbsX: case AbsY: case IndAbs:
            addr = word(r.pc);
            r.pc += 2;
            if (op.mode == AbsX) addr += r.x;
            if (op.mode == AbsY) addr += r.y;
            if (op.mode == IndAbs) addr = word(addr);
            break;
        case IndZp: addr = pointer(fetch()); break;
        case IndX: addr = pointer(fetch() + r.x); break;
        case IndY: addr = pointer(fetch()) + r.y; break;
        case Special: addr = 0x1F00 | fetch(); break;
        case BranchZp: addr = fetch(); [[fallthrough]];
        case BranchA: case Relative: offset = fetch(); break;
        case LoadMem: addr = r.pc++; break; // Immediate followed by destination.
        case Acc: case BitA: case Implied: case Unknown: break;
    }

    auto branch = [&](bool take) {
        if (take) {
            r.pc += offset < 128 ? int(offset) : int(offset) - 256;
            cost += 2;
        }
    };
    auto compare = [&](uint8_t lhs, uint8_t rhs) {
        flag(C, lhs >= rhs);
        nz(lhs - rhs);
    };
    auto save_pc = [&](uint16_t pc) { push(pc >> 8); push(pc); };
    auto restore_pc = [&]() {
        uint8_t lo = pop();
        return lo | (pop() << 8);
    };

    // Ordinary instructions have at most one destination. Commit it after
    // charging the old timer configuration through the instruction boundary.
    int destination = -1;
    uint8_t result = 0;
    auto store = [&](uint16_t dest, uint8_t value) {
        destination = dest;
        result = value;
    };

    switch (op.operation) {
        case Op::ADC: case Op::SBC: case Op::AND: case Op::ORA:
        case Op::EOR: case Op::CMP: case Op::LDA: {
            const bool indexed = r.p & T;
            const uint8_t rhs = read(addr);
            uint8_t lhs = indexed && op.operation != Op::LDA ? read(r.x) : r.a;
            if (op.operation == Op::CMP) {
                compare(lhs, rhs);
                if (indexed) ++cost;
                break;
            }
            switch (op.operation) {
                case Op::ADC: lhs = arithmetic(lhs, rhs, false); break;
                case Op::SBC: lhs = arithmetic(lhs, rhs, true); break;
                case Op::AND: lhs = nz(lhs & rhs); break;
                case Op::ORA: lhs = nz(lhs | rhs); break;
                case Op::EOR: lhs = nz(lhs ^ rhs); break;
                default: lhs = nz(rhs); break; // LDA
            }
            if (indexed) {
                store(r.x, lhs);
                cost += op.operation == Op::LDA ? 2 : 3;
            } else r.a = lhs;
            break;
        }
        case Op::LDX: r.x = nz(read(addr)); break;
        case Op::LDY: r.y = nz(read(addr)); break;
        case Op::STA: store(addr, r.a); break;
        case Op::STX: store(addr, r.x); break;
        case Op::STY: store(addr, r.y); break;
        case Op::LDM: store(fetch(), read(addr)); break;
        case Op::CPX: compare(r.x, read(addr)); break;
        case Op::CPY: compare(r.y, read(addr)); break;
        case Op::BIT: {
            uint8_t value = read(addr);
            flag(Z, !(r.a & value));
            flag(N, value & N);
            flag(V, value & V);
            break;
        }
        case Op::TST: nz(read(addr)); break;
        case Op::COM: store(addr, nz(~read(addr))); break;
        case Op::RRF: {
            uint8_t value = read(addr);
            store(addr, (value >> 4) | (value << 4));
            break;
        }
        case Op::SEB: case Op::CLB: case Op::BBC: case Op::BBS: {
            const uint8_t mask = 1u << (code >> 5);
            const bool acc = op.mode == BitA || op.mode == BranchA;
            uint8_t value = acc ? r.a : read(addr);
            if (op.operation == Op::BBC || op.operation == Op::BBS) {
                if (!acc && addr == 0xFE) value |= stale_irq;
                if (!acc && addr == 0xFF) value |= stale_x;
                branch(bool(value & mask) == (op.operation == Op::BBS));
            } else {
                if (op.operation == Op::SEB) value |= mask;
                else value &= ~mask;
                if (acc) r.a = value;
                else store(addr, value);
            }
            break;
        }
        case Op::INC: case Op::DEC: case Op::ASL: case Op::ROL: case Op::LSR: case Op::ROR: {
            uint8_t value = op.mode == Acc ? r.a : read(addr);
            const uint8_t carry = r.p & C;
            if (op.operation == Op::INC) ++value;
            else if (op.operation == Op::DEC) --value;
            else if (op.operation == Op::ASL || op.operation == Op::ROL) {
                flag(C, value & 0x80);
                value = (value << 1) | (op.operation == Op::ROL ? carry : 0);
            } else {
                flag(C, value & 1);
                value = (value >> 1) | (op.operation == Op::ROR ? carry << 7 : 0);
            }
            if (op.mode == Acc) r.a = nz(value);
            else store(addr, nz(value));
            break;
        }
        case Op::INX: nz(++r.x); break;
        case Op::INY: nz(++r.y); break;
        case Op::DEX: nz(--r.x); break;
        case Op::DEY: nz(--r.y); break;
        case Op::TAX: r.x = nz(r.a); break;
        case Op::TAY: r.y = nz(r.a); break;
        case Op::TXA: r.a = nz(r.x); break;
        case Op::TYA: r.a = nz(r.y); break;
        case Op::TXS: r.s = r.x; break;
        case Op::TSX: r.x = nz(r.s); break;
        case Op::BPL: branch(!(r.p & N)); break;
        case Op::BMI: branch(r.p & N); break;
        case Op::BCC: branch(!(r.p & C)); break;
        case Op::BCS: branch(r.p & C); break;
        case Op::BNE: branch(!(r.p & Z)); break;
        case Op::BEQ: branch(r.p & Z); break;
        case Op::BVC: branch(!(r.p & V)); break;
        case Op::BVS: branch(r.p & V); break;
        case Op::BRA: branch(true); break;
        case Op::JSR: save_pc(r.pc - 1); [[fallthrough]];
        case Op::JMP: r.pc = addr; break;
        case Op::RTS: r.pc = restore_pc() + 1; break;
        case Op::BRK:
            save_pc(r.pc + 1);
            push(r.p | B);
            r.p |= I;
            r.pc = word(0x1FF4);
            break;
        case Op::RTI: r.p = pop(); r.pc = restore_pc(); break;
        case Op::PHP: push(r.p); break;
        case Op::PLP: r.p = pop(); break;
        case Op::PHA: push(r.a); break;
        case Op::PLA: r.a = nz(pop()); break;
        case Op::CLC: r.p &= ~C; break;
        case Op::SEC: r.p |= C; break;
        case Op::CLD: r.p &= ~D; break;
        case Op::SED: r.p |= D; break;
        case Op::CLI: r.p &= ~I; break;
        case Op::SEI: r.p |= I; break;
        case Op::CLT: r.p &= ~T; break;
        case Op::SET: r.p |= T; break;
        case Op::CLV: r.p &= ~V; break;
        case Op::STP: break; // Stop after charging the instruction.
        case Op::NOP: case Op::FST: case Op::SLW: break;
        case Op::Invalid: break; // Trapped before operand fetch.
    }
    advance(cost);
    stale_irq = stale_x = 0;
    if (destination >= 0) write(destination, result);
    if (op.operation == Op::STP) {
        pre_x.load(0xFF);
        timer_x.load(1);
        status = State::Stopped;
    }
    return cost;
}

} // namespace m740
