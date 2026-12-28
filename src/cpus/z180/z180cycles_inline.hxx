/*
 *   Instruction-access helpers for the Zilog Z8S180 processor.
 *   Z180.cpp includes these definitions after its private member declarations.
 *   They turn logical reads/writes into recorded bus operations and return
 *   sampled bytes to opcode handlers.
 *
 *   PHI is the processor clock; half-PHI is one clock edge interval. Ti means
 *   an internal clock with no memory/port transfer. MMU means memory management
 *   unit, translating logical addresses to physical memory. For direct reads,
 *   the board supplies a stable pointer with no read side effect; its byte
 *   still drives the emulated data bus. FRC is the free-running divider;
 *   PRTs are programmable reload timers. OMCR is the operation-mode control
 *   register, including the RETI (return from interrupt) bus-sequence choice.
 *
 *   Source: Zilog UM005004-0918 pp. 19-30 and Tables 51-52, pp. 251-280.
 *   Deferring clocks and bypassing callbacks are implementation choices, valid
 *   only within the next board deadline and with unchanged pins.
 */

// Counter arithmetic can wait until a timeout, a refresh or a register observation.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::advance_dividers() {
    if (half_phi >= divider_deadline)
        divider_event();
}

template <typename CPUTraits>
inline void Z180Core<CPUTraits>::cycle_clock_step(uint64_t ticks) {
    half_phi += ticks;
    advance_dividers();
}

// Encode the UM0050 Tables 51-52 Ti rules once. The fixed rules can be
// tabulated; trap entry and the OMCR-dependent RETI sequence remain dynamic.
// family/op select the opcode table and byte; n counts completed bus accesses.
// Return whole internal clocks before this access, with write distinguishing
// read/modify/write instructions and reti_mode selecting the longer RETI bus form.
static constexpr unsigned z180_prelude_rule(unsigned family, unsigned op, unsigned n, bool write, bool reti_mode) {
    if (family == Z180_TABLE_op) {
        if (op == 0x10 && n == 1)
            return 1; // UM p256: its following boundary is inhibited.
        if ((op == 0x02 || op == 0x12 || (op >= 0x70 && op <= 0x77 && op != 0x76)) && n == 1)
            return 1;
        if ((op == 0x22 || op == 0x32 || op == 0xcd || (op & 0xc7) == 0xc4) && n == 3)
            return 1;
        if ((op == 0x34 || op == 0x35) && n == 2)
            return 1;
        if (((op & 0xcf) == 0xc5 || (op & 0xc7) == 0xc7) && n == 1)
            return 2;
        if ((op & 0xc7) == 0xc0 && n == 1)
            return 1;
        if (op == 0xe3 && n == 3)
            return 1;
        if (op == 0xd3 && n == 2)
            return 1;
    } else if (family == Z180_TABLE_xy) {
        if (op == 0x22 && n == 4)
            return 1;
        if (op == 0xe3 && n == 4)
            return 1;
        if (op == 0xe5 && n == 2)
            return 2;
        if ((op == 0x34 || op == 0x35) && n == 4)
            return 1;
        if (n == 3 && (op == 0x34 || op == 0x35 || (op >= 0x40 && op < 0xc0 && (op & 7) == 6)))
            return 2;
        if (n == 3 && op >= 0x70 && op <= 0x77 && op != 0x76)
            return 3;
    } else if (family == Z180_TABLE_ed) {
        if (op < 0x40 && (op & 7) == 1 && n == 3)
            return 1;
        if (op >= 0x40 && op < 0x80 && (op & 7) == 1 && n == 2)
            return 1;
        if ((op == 0x34 || op == 0x83 || op == 0x8b || op == 0x93 || op == 0x9b) && n == 2)
            return 1;
        if ((op & 0xcf) == 0x43 && n == 4)
            return 1;
        if ((op == 0x67 || op == 0x6f) && n == 3)
            return 4;
        if (op == 0x4d && reti_mode) {
            if (n == 2)
                return 3;
            if (n == 3)
                return 1;
        }
    } else if (family == Z180_TABLE_cb && write && n == 3)
        return 1;
    else if (family == Z180_TABLE_xycb && write && n == 5)
        return 1;
    return 0;
}

// The same for a Z80 (UM0080, the clocks of each machine cycle). The clocks
// after the last access follow from the counts in z80.hxx.
static constexpr unsigned z80_prelude_rule(unsigned family, unsigned op, unsigned n) {
    if (family == Z180_TABLE_op) {
        if (n == 1 && (op == 0x10 || (op & 0xcf) == 0xc5 || (op & 0xc7) == 0xc7 || (op & 0xc7) == 0xc0))
            return 1; // DJNZ; PUSH; RST; RET cc
        if (n == 2 && (op == 0x34 || op == 0x35))
            return 1; // INC (HL); DEC (HL)
        if (n == 3 && (op == 0xcd || (op & 0xc7) == 0xc4 || op == 0xe3))
            return 1; // CALL; EX (SP),HL
    } else if (family == Z180_TABLE_xy) {
        if (n == 2 && op == 0xe5)
            return 1; // PUSH IX
        if (n == 3 && (op == 0x34 || op == 0x35 || (op >= 0x40 && op < 0xc0)))
            return 5; // The addition of IX and d
        if (n == 4 && op == 0x36)
            return 2; // LD (IX+d),n reads n during the addition.
        if (n == 4 && (op == 0x34 || op == 0x35 || op == 0xe3))
            return 1; // INC (IX+d); DEC (IX+d); EX (SP),IX
    } else if (family == Z180_TABLE_ed) {
        if (n == 2 && (op & 0xe6) == 0xa2)
            return 1; // INI; OUTI and the like
        if (n == 3 && (op == 0x67 || op == 0x6f))
            return 4; // RRD; RLD
    } else if (family == Z180_TABLE_cb && n == 3)
        return 1;
    else if (family == Z180_TABLE_xycb)
        return n == 4 ? 2 : n == 5 ? 1 : 0;
    return 0;
}

// Pack eight bus-position counts into one word per opcode. Each three-bit
// field stores 0..7 internal clocks; state-dependent exceptions are applied
// by cycle_prelude after lookup. The table is shared, immutable host data.
static constexpr auto z180_prelude_table(bool z80) {
    std::array<std::array<uint32_t, 256>, 5> table{};
    for (unsigned f = 0; f != table.size(); ++f)
        for (unsigned op = 0; op != 256; ++op)
            for (unsigned n = 0; n != 8; ++n)
                table[f][op] |= (z80 ? z80_prelude_rule(f, op, n) : z180_prelude_rule(f, op, n, true, true)) << (3 * n);
    return table;
}
static constexpr auto z180_ti_preludes = z180_prelude_table(false);
static constexpr auto z80_ti_preludes = z180_prelude_table(true);

// The sum of the Ti clocks up to each access, in four bits for each. RETI has
// none here: with its longer bus form the instruction does not stay whole.
static constexpr auto z180_prelude_sums(bool z80) {
    std::array<std::array<uint32_t, 256>, 5> table{};
    for (unsigned f = 0; f != table.size(); ++f)
        for (unsigned op = 0; op != 256; ++op)
            for (unsigned n = 0, sum = 0; n != 8; ++n) {
                sum += z80 ? z80_prelude_rule(f, op, n) : z180_prelude_rule(f, op, n, true, false);
                table[f][op] |= sum << (4 * n);
            }
    return table;
}
static constexpr auto z180_ti_sums = z180_prelude_sums(false);
static constexpr auto z80_ti_sums = z180_prelude_sums(true);

template <typename CPUTraits>
inline unsigned Z180Core<CPUTraits>::cycle_nominal_before(bool with_ti) const {
    unsigned const sums = (CPUTraits::z80 ? z80_ti_sums : z180_ti_sums)[family][opcode];
    unsigned const ti = (sums >> (4 * (with_ti ? bus_number : bus_number - 1))) & 15;
    // Each access takes three clocks, and a Z80 opcode fetch one more.
    unsigned const fetches = std::min(bus_number, family == Z180_TABLE_op ? 1U : 2U);
    return 3 * bus_number + ti + (memory_clocks(cycle_kind::fetch) - 3) * fetches;
}

template <typename CPUTraits>
inline void Z180Core<CPUTraits>::cycle_settle(unsigned elapsed) {
    half_phi = instruction_start + 2 * elapsed;
    advance_dividers();
    if (direct_byte >= 0) {
        drive_direct_read(direct_byte);
        direct_byte = -1;
    }
}

// Look up the shared timing rules, retaining the state-dependent bus cases.
template <typename CPUTraits>
inline unsigned Z180Core<CPUTraits>::cycle_prelude(cycle_kind kind) const {
    if constexpr (CPUTraits::z80)
        return bus_number < 8 ? (z80_ti_preludes[family][opcode] >> (3 * bus_number)) & 7 : 0;
    if (trapping || family >= z180_ti_preludes.size() || bus_number >= 8)
        return cycle_prelude_slow(kind);
    unsigned value = (z180_ti_preludes[family][opcode] >> (3 * bus_number)) & 7;
    if ((family == Z180_TABLE_cb || family == Z180_TABLE_xycb) && kind != cycle_kind::write)
        value = 0;
    if (family == Z180_TABLE_ed && opcode == 0x4d && (omcr & 0x80))
        value = 0;
    return value;
}

// Copy current pins and interrupt priority once for a span guaranteed to have no input changes.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::cycle_sample_stable_inputs() {
    cycle_sample_dma_inputs();
    sampled_bus_request = bus_released;
    cycle_sample_interrupts();
    fast_irq_valid = true;
}

// Read the board-approved byte and drive the bus once.
template <typename CPUTraits>
inline uint8_t Z180Core<CPUTraits>::cycle_certified_read(cycle_kind kind, uint8_t const *direct) {
    // Inputs stay fixed until the deadline, and the page needs no
    // device callback or external WAIT. Include programmed memory waits,
    // and drive the bus once.
    if (!fast_irq_valid)
        cycle_sample_stable_inputs();
    uint8_t const data = *direct;
    drive_direct_read(data);
    cycle_clock_step(2 * (memory_clocks(kind) + memory_wait_states()));
    cycle_finish_access(memory_clocks(kind), false);
    cycle_record(data, memory_clocks(kind));
    return data;
}

// Perform a complete logical access after prelude Ti clocks when the deadline permits it.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::cycle_whole_access(cycle_kind kind, uint32_t address, uint8_t data, unsigned prelude) {
    if (prelude) {
        if (rcr & 0x80) {
            // Each Ti boundary may take a due refresh cycle; the access then
            // uses the fast path only if it still fits and no refresh is due.
            for (unsigned n = 0; n < prelude; ++n)
                cycle_transaction(cycle_kind::internal, 0, 0, family == Z180_TABLE_op && opcode == 0x10);
            ++bus_number;
            if (refresh_pending || !grant_has(2 * (3 + memory_wait_states())))
                return cycle_transaction(kind, address, data);
        } else {
            cycle_whole_internal(prelude, family == Z180_TABLE_op && opcode == 0x10);
            ++bus_number;
        }
    } else
        ++bus_number;
    if (kind != cycle_kind::write) {
        if (auto const page = direct_logical[(address >> 12) & 15])
            return cycle_certified_read(kind, page + (address & 4095));
    }
    return cycle_mapped_access(kind, MMU_REMAP_ADDR(address), data);
}

// Perform a logical CPU access. data is used for writes.
template <typename CPUTraits>
inline uint8_t Z180Core<CPUTraits>::cycle_access(cycle_kind kind, uint32_t address, uint8_t data) {
    if (instruction_whole && kind < cycle_kind::write) {
        if (auto const page = direct_logical[(address >> 12) & 15]) {
            uint8_t const byte = page[address & 4095];
            access[bus_number++].data = byte;
            direct_byte = byte;
            return byte;
        }
    }
    return cycle_access_slow(kind, address, data);
}
