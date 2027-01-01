/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */


#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <type_traits>

#include "cpu.hpp"

#include "cpus/mos65xx/opcodes.hpp"

#include "cpu_traits.hpp"
#include "NClock.hpp"


/**
 * This file is 6502 / 65c02 instruction processing.
 * 
 * This file is a template that is used in two places, to instantiate a 6502 or a 65c02, based on 
 * Traits passed into the template. 98% of the architecture is identical.
 * 
 * The end result is two modules, one with the complete 6502 code in it,
 * one with the complete 65c02 code in it. No runtime if-then is done at
 * the instruction level. Only at the CPU module level.
 * 
 * It will eventually be used one more time in this same manner, which is a
 * version for the 65c816 in 8-bit "emulation mode", the 8/8, 8/16, 16/8, and 16/16 modes.
 */

/**
 * References: 
 * Apple Machine Language: Don Inman, Kurt Inman
 * https://www.righto.com/2012/12/the-6502-overflow-flag-explained.html?m=1
 * https://www.masswerk.at/6502/6502_instruction_set.html#USBC
 * 
 */

//#define TRACE(SETTER) { SETTER }
#define TRACE(SETTER) \
    { \
        if constexpr (TraceTraits::trace_enabled) { \
            SETTER \
        } \
    }

#if defined(__clang__) && defined(__has_attribute) && !defined(_WIN32)
#if __has_attribute(preserve_most) && (defined(__aarch64__) || defined(__x86_64__))
#define GS2_PRESERVE_MOST __attribute__((preserve_most))
#endif
#endif
#ifndef GS2_PRESERVE_MOST
#define GS2_PRESERVE_MOST
#endif

#if defined(__GNUC__) || defined(__clang__)
#define GS2_FORCE_INLINE __attribute__((always_inline)) inline
#define GS2_NOINLINE __attribute__((noinline))
// preserve_most keeps the interpreter's registers live across these calls.
// Do not return a value from one: x86-64 Clang before 16 (the Ubuntu 22
// release compiler) treats RAX as callee-saved and restores it in the
// epilogue, so the caller reads a stale RAX. That stale value was landing
// in fast_cycles_rem and the 14 MHz clock stopped advancing.
#define GS2_COLD __attribute__((noinline, cold)) GS2_PRESERVE_MOST
#elif defined(_MSC_VER)
#define GS2_FORCE_INLINE __forceinline
#define GS2_NOINLINE __declspec(noinline)
#define GS2_COLD __declspec(noinline)
#else
#define GS2_FORCE_INLINE inline
#define GS2_NOINLINE
#define GS2_COLD
#endif

// Architectural registers only, one layout per M/X width.
// M8: a is the low byte; b is the hidden high byte; c is the whole word.
// M16: a and c are the same 16-bit word. XBA swaps that word; nothing else
// names b. 8-bit index mode keeps no hidden high byte.
struct Registers_M8_X8 {
    uint32_t pb_24;
    uint32_t db_24;
    uint16_t pc;
    uint16_t sp;
    union {
        uint16_t c;
        struct {
            uint8_t a;
            uint8_t b;
        };
    };
    uint8_t x;
    uint8_t x_dummy;
    uint8_t y;
    uint8_t y_dummy;
    uint16_t d;
    uint8_t p;
};

struct Registers_M8_X16 {
    uint32_t pb_24;
    uint32_t db_24;
    uint16_t pc;
    uint16_t sp;
    union {
        uint16_t c;
        struct {
            uint8_t a;
            uint8_t b;
        };
    };
    uint16_t x;
    uint16_t y;
    uint16_t d;
    uint8_t p;
};

struct Registers_M16_X8 {
    uint32_t pb_24;
    uint32_t db_24;
    uint16_t pc;
    uint16_t sp;
    union {
        uint16_t c;
        uint16_t a;
    };
    uint8_t x;
    uint8_t x_dummy;
    uint8_t y;
    uint8_t y_dummy;
    uint16_t d;
    uint8_t p;
};

struct Registers_M16_X16 {
    uint32_t pb_24;
    uint32_t db_24;
    uint16_t pc;
    uint16_t sp;
    union {
        uint16_t c;
        uint16_t a;
    };
    uint16_t x;
    uint16_t y;
    uint16_t d;
    uint8_t p;
};

static_assert(offsetof(Registers_M8_X8, a) == offsetof(Registers_M8_X8, c));
static_assert(offsetof(Registers_M8_X8, b) == offsetof(Registers_M8_X8, c) + 1);
static_assert(offsetof(Registers_M8_X16, a) == offsetof(Registers_M8_X16, c));
static_assert(offsetof(Registers_M8_X16, b) == offsetof(Registers_M8_X16, c) + 1);
static_assert(offsetof(Registers_M16_X8, a) == offsetof(Registers_M16_X8, c));
static_assert(offsetof(Registers_M16_X16, a) == offsetof(Registers_M16_X16, c));

template<typename CPUTraits, typename TraceTraits = TraceRequested, typename FetchCacheTraits = FetchCacheRequested>
class CPU6502Core : public BaseCPU {
private:
    static constexpr uint8_t FLAG_X_BIT = FLAG_B;       // 0x10 (65816 X / 6502 B)
    static constexpr uint8_t FLAG_M_BIT = FLAG_UNUSED;  // 0x20 (65816 M / 6502 unused)

    using Registers = std::conditional_t<CPUTraits::m_16,
        std::conditional_t<CPUTraits::x_16, Registers_M16_X16, Registers_M16_X8>,
        std::conditional_t<CPUTraits::x_16, Registers_M8_X16, Registers_M8_X8>>;

    // Non-escaping architectural register snapshot. Never pass &r to any
    // non-GS2_FORCE_INLINE function so SROA keeps every field in host registers.
    struct Regs : Registers {
        using Registers::pb_24;
        using Registers::db_24;
        using Registers::pc;
        using Registers::sp;
        using Registers::c;
        using Registers::a;
        using Registers::x;
        using Registers::y;
        using Registers::d;
        using Registers::p;
        uint32_t fast_cycles_rem; // local down-counter synced to clk on slow-path/I/O/exit

        GS2_FORCE_INLINE void load_from(cpu_state *s) {
            pb_24 = static_cast<uint32_t>(s->pb) << 16;
            db_24 = static_cast<uint32_t>(s->db) << 16;
            pc = s->pc;
            sp = s->sp;
            c = s->a;
            x = static_cast<decltype(x)>(s->x);
            y = static_cast<decltype(y)>(s->y);
            d = s->d;
            p = s->p;
        }

        GS2_FORCE_INLINE void store_back(cpu_state *s) const {
            s->full_pc = 0;
            s->pc = pc;
            s->pb = static_cast<uint8_t>(pb_24 >> 16);
            s->full_db = 0;
            s->db = static_cast<uint8_t>(db_24 >> 16);
            s->sp = sp;
            s->a = c;
            s->x = x;
            s->y = y;
            s->d = d;
            s->p = p;
        }

        GS2_FORCE_INLINE Regs(cpu_state *s, NClock *clock)
            : fast_cycles_rem(clock->begin_fast_cycles()) {
            load_from(s);
        }

        GS2_FORCE_INLINE uint8_t get_C() const { return p & FLAG_C; }
        GS2_FORCE_INLINE bool    get_Z() const { return (p & FLAG_Z) != 0; }
        GS2_FORCE_INLINE bool    get_I() const { return (p & FLAG_I) != 0; }
        GS2_FORCE_INLINE bool    get_D() const { return (p & FLAG_D) != 0; }
        GS2_FORCE_INLINE bool    get_V() const { return (p & FLAG_V) != 0; }
        GS2_FORCE_INLINE bool    get_N() const { return (p & FLAG_N) != 0; }
        GS2_FORCE_INLINE bool    get_X_flag() const { return (p & FLAG_X_BIT) != 0; }
        GS2_FORCE_INLINE bool    get_M_flag() const { return (p & FLAG_M_BIT) != 0; }

        GS2_FORCE_INLINE void set_C(bool v) { p = v ? static_cast<uint8_t>(p | FLAG_C) : static_cast<uint8_t>(p & ~FLAG_C); }
        GS2_FORCE_INLINE void set_Z(bool v) { p = v ? static_cast<uint8_t>(p | FLAG_Z) : static_cast<uint8_t>(p & ~FLAG_Z); }
        GS2_FORCE_INLINE void set_I(bool v) { p = v ? static_cast<uint8_t>(p | FLAG_I) : static_cast<uint8_t>(p & ~FLAG_I); }
        GS2_FORCE_INLINE void set_D(bool v) { p = v ? static_cast<uint8_t>(p | FLAG_D) : static_cast<uint8_t>(p & ~FLAG_D); }
        GS2_FORCE_INLINE void set_V(bool v) { p = v ? static_cast<uint8_t>(p | FLAG_V) : static_cast<uint8_t>(p & ~FLAG_V); }
        GS2_FORCE_INLINE void set_N(bool v) { p = v ? static_cast<uint8_t>(p | FLAG_N) : static_cast<uint8_t>(p & ~FLAG_N); }

        GS2_FORCE_INLINE uint8_t get_pb() const { return static_cast<uint8_t>(pb_24 >> 16); }
        GS2_FORCE_INLINE void    set_pb(uint8_t v) { pb_24 = static_cast<uint32_t>(v) << 16; }
        GS2_FORCE_INLINE uint8_t get_db() const { return static_cast<uint8_t>(db_24 >> 16); }
        GS2_FORCE_INLINE void    set_db(uint8_t v) { db_24 = static_cast<uint32_t>(v) << 16; }

        GS2_FORCE_INLINE uint8_t get_a_lo() const { return static_cast<uint8_t>(a); }
        GS2_FORCE_INLINE void    set_a_lo(uint8_t v) {
            if constexpr (CPUTraits::m_16)
                a = static_cast<uint16_t>((a & 0xFF00u) | v);
            else
                a = v;
        }
        GS2_FORCE_INLINE uint8_t get_sp_lo() const { return static_cast<uint8_t>(sp); }
        GS2_FORCE_INLINE void    set_sp_lo(uint8_t v) { sp = static_cast<uint16_t>((sp & 0xFF00u) | v); }
        GS2_FORCE_INLINE void    force_sp_page1() { sp = static_cast<uint16_t>(0x0100u | (sp & 0x00FFu)); }
        GS2_FORCE_INLINE void    clear_xy_hi() { x &= 0x00FFu; y &= 0x00FFu; }
    };

    // Immutable batch bus/cache/clock/trace pointers. Declared const in
    // execute_batch_core and passed as `const BusCtx *` so same-TU GS2_COLD
    // helpers never write through *bus (allowing LLVM to infer readonly
    // nocapture and avoid reloading pointers from the stack on the hot path).
    struct BusCtx {
        MMU *const mmu;
        NClock *const clk;
        cpu_state *const state;
        system_trace_entry_t &trace_entry;
        cpu_state::ReadCaches *const reads;
        BatchExit *const reason;

        GS2_FORCE_INLINE BusCtx(cpu_state *s, NClock *clock, BatchExit *exit_reason)
            : mmu(s->mmu),
              clk(clock),
              state(s),
              trace_entry(s->trace_entry),
              reads(&s->read_caches),
              reason(exit_reason) {}
    };

    struct ColdReadResult {
        uint8_t data;
        uint32_t fast_cycles_rem;
    };

    // A byte served from a read-cache range. In ludicrous this latches FAST_ROM
    // for the batch; every other speed the call is a null check.
    static GS2_FORCE_INLINE ColdReadResult cached_read_byte(const BusCtx *bus, uint8_t data, uint32_t fast_cycles_rem) {
        bus->clk->note_cached_read();
        return {data, fast_cycles_rem};
    }

    GS2_COLD
    static uint32_t clock_slow_tick(const BusCtx *bus) {
        const auto remaining = bus->clk->slow_tick_fast_cycles();
        if (bus->clk->batch_event_due()) *bus->reason = BatchExit::EventChanged;
        return remaining;
    }

    GS2_COLD
    static uint64_t clock_get_cycles(const NClock *clk, uint32_t fast_cycles_rem) {
        return clk->get_cycles_with_rem(fast_cycles_rem);
    }

    GS2_COLD
    static ColdReadResult bus_read_io_slow(const BusCtx *bus, uint32_t addr, uint32_t fast_cycles_rem) {
        NClock *clk = bus->clk;
        clk->commit_fast_cycles(fast_cycles_rem);
        const uint64_t prev_c14m = clk->c14m.next_event().v;
        const uint64_t prev_vid  = clk->vid.next_event().v;
        const uint64_t prev_cpu  = clk->cpu.next_event().v;
        uint8_t data = bus->mmu->read(addr);
        if ((clk->c14m.next_event().v < prev_c14m) ||
            (clk->vid.next_event().v  < prev_vid)  ||
            (clk->cpu.next_event().v  < prev_cpu)) {
            *bus->reason = BatchExit::EventChanged;
        }
        return {data, clk->begin_fast_cycles()};
    }

    GS2_COLD
    static uint32_t bus_write_io_slow(const BusCtx *bus, uint32_t addr, uint8_t data, uint32_t fast_cycles_rem) {
        NClock *clk = bus->clk;
        clk->commit_fast_cycles(fast_cycles_rem);
        const uint64_t prev_c14m = clk->c14m.next_event().v;
        const uint64_t prev_vid  = clk->vid.next_event().v;
        const uint64_t prev_cpu  = clk->cpu.next_event().v;
        bus->mmu->write(addr, data);
        if ((clk->c14m.next_event().v < prev_c14m) ||
            (clk->vid.next_event().v  < prev_vid)  ||
            (clk->cpu.next_event().v  < prev_cpu)) {
            *bus->reason = BatchExit::EventChanged;
        }
        return clk->begin_fast_cycles();
    }

    // Slot-1 and slot-2 lookup (move to MRU), epoch clear, and range refill. `data`
    // selects dread vs icache. Three slots, because IIgs programs take turns reading
    // bank $00, bank $01 and the banks above: with two, each of those reads would
    // scan the memory map again. Takes const BusCtx* only so architectural Regs
    // never escape and *bus stays readonly.
    GS2_COLD
    static ColdReadResult range_cache_miss(const BusCtx *bus, bool data, uint32_t addr, bool epoch_ok, uint32_t fast_cycles_rem) {
        cpu_state::ReadCaches *c = bus->reads;
        ReadRange *slot0 = data ? &c->dread0 : &c->icache0;
        ReadRange *slot1 = data ? &c->dread1 : &c->icache1;
        ReadRange *slot2 = data ? &c->dread2 : &c->icache2;
        uint32_t &epoch = data ? c->dread_epoch : c->icache_epoch;
        if (epoch_ok) {
            const uint32_t off1 = addr - slot1->base;
            if (off1 < slot1->len) {
                ReadRange hit = *slot1;
                *slot1 = *slot0;
                *slot0 = hit;
                return cached_read_byte(bus, hit.ptr[off1], fast_cycles_rem);
            }
            const uint32_t off2 = addr - slot2->base;
            if (off2 < slot2->len) {
                ReadRange hit = *slot2;
                *slot2 = *slot1;
                *slot1 = *slot0;
                *slot0 = hit;
                return cached_read_byte(bus, hit.ptr[off2], fast_cycles_rem);
            }
        } else {
            slot0->len = 0;
            slot1->len = 0;
            slot2->len = 0;
        }
        ReadRange range = bus->mmu->get_read_range(addr);
        if (range.len != 0) {
            *slot2 = *slot1;
            *slot1 = *slot0;
            *slot0 = range;
            if constexpr (FetchCacheTraits::check_epoch) {
                epoch = bus->mmu->get_read_map_epoch();
            }
            return cached_read_byte(bus, range.ptr[addr - range.base], fast_cycles_rem);
        }
        if ((addr & 0xF000u) == 0xC000u) {
            return bus_read_io_slow(bus, addr, fast_cycles_rem);
        }
        bus->clk->commit_fast_cycles(fast_cycles_rem);
        uint8_t b = bus->mmu->read(addr);
        return {b, bus->clk->begin_fast_cycles()};
    }

    static GS2_FORCE_INLINE bool mode_mismatch(const Regs &r) {
        if constexpr (!CPUTraits::has_65816_ops || CPUTraits::e_mode) {
            return false;
        } else {
            constexpr uint8_t expected_mx =
                (CPUTraits::m_16 ? 0 : FLAG_M_BIT) | (CPUTraits::x_16 ? 0 : FLAG_X_BIT);
            return (r.p & (FLAG_M_BIT | FLAG_X_BIT)) != expected_mx;
        }
    }

public:
    CPU6502Core(NClock *clock) : BaseCPU(clock) {
    }

    void reset(cpu_state* cpu) override {
        cpu->clock_stopped = false;
        if constexpr (CPUTraits::has_65816_ops) {
            cpu->d = 0x0000;
            cpu->full_db = 0x00;
            cpu->pb = 0x00;
            cpu->sp_hi = 0x01; // sp forced to page 1
            cpu->x_hi = 0x00; // hi bytes cleared
            cpu->y_hi = 0x00;
            cpu->E = 1; // emul mode
            cpu->_M = 1; // 8 bit M and X
            cpu->_X = 1;
            cpu->D = 0; // disable decimal mode
            //cpu->EFFI = 0;
            cpu->rdy = false;
            cpu->_reset_pending = true;
        } else { // TODO: confirm this is correct for all CPUs and then take out of the if above.
            const bool old_i = (cpu->p & FLAG_I) != 0;
            cpu->I = 1;
            if (!old_i)
                cpu->i_change_cycle = clock->get_cycles();
            cpu->_reset_pending = true;
            //cpu->EFFI = 1;    
        }
        //printf("stack init: %04X\n", r.sp);

        // fill in with register reset logic.
        //r.pc = read_word_bank0(cpu, RESET_VECTOR);
    }
    
    const char *get_name() override { return CPUTraits::name; }

    int execute_next(cpu_state *cpu) override {
        this->CPU6502Core::execute_batch_core(cpu, 1, nullptr);
        return 0;
    }

    int execute_batch(cpu_state *cpu, int max_insns) override {
        return this->CPU6502Core::execute_batch_core(cpu, max_insns, nullptr);
    }

    // TODO(timing) Retire the split/unsplit selector once every clock supplies both phases.
    // Clock mode can change between batches. Specialize the entire opcode
    // loop so even inlined cache hits need no per-access mode check.
    int execute_batch_core(cpu_state *cpu, int max_insns, BatchExit *reason) override {
        if (cpu->dma_asserted) {
            cpu->dma_turn();
            return 1;
        }
        if (clock->uses_phase0())
            return Batch<true>{}.run(cpu, clock, max_insns, reason);
        return Batch<false>{}.run(cpu, clock, max_insns, reason);
    }

private:
    template<bool Split>
    class Batch;
};

template<typename CPUTraits, typename TraceTraits, typename FetchCacheTraits>
template<bool Split>
class CPU6502Core<CPUTraits, TraceTraits, FetchCacheTraits>::Batch {
    // Stamp only a real I edge. The architectural cycle includes uncommitted
    // fast cycles, so a CLI/SEI/PLP write on the last cycle compares equal to
    // `end` and the penultimate still sees the old I.
    GS2_FORCE_INLINE void note_i_edge(Regs &r, const BusCtx *bus, bool old_i) {
        if (r.get_I() == old_i)
            return;
        bus->state->i_change_cycle = bus->clk->get_cycles_with_rem(r.fast_cycles_rem);
        bus->state->irq_active = true;
    }

    // Keep the two calls out of the inlined opcode bodies. Stock clocks
    // advance the CPU rail directly, leaving the fast-cycle remainder intact.
    static GS2_NOINLINE void phase0_low(NClock *clk) { clk->phase0_low(); }
    static GS2_NOINLINE void phase0_high(NClock *clk) { clk->phase0_high(); }

    // TODO(timing) Replace before_access/after_access with clock phase calls at unification.
    // Keep accesses directly in the caller. Wrapping them in lambdas can
    // force Regs onto the stack even when the wrapper itself is inlined.
    GS2_FORCE_INLINE void before_access(const BusCtx *bus) {
        if constexpr (Split) phase0_low(bus->clk);
    }

    GS2_FORCE_INLINE void after_access(Regs &r, const BusCtx *bus) {
        if constexpr (Split) {
            phase0_high(bus->clk);
        } else if (__builtin_expect(--r.fast_cycles_rem == 0, 0)) {
            // Accelerated clocks and the IIgs charge the cycle after the MMU.
            r.fast_cycles_rem = clock_slow_tick(bus);
        }
    }

    // Internal cycles and omitted phantom accesses still run both phases.
    GS2_FORCE_INLINE void incr_cycles(Regs &r, const BusCtx *bus) {
        before_access(bus);
        after_access(r, bus);
    }

    // Type alias for ALU operations that can be either 8-bit or 16-bit based on A register width (m_16 trait)
    using alu_t = std::conditional_t<CPUTraits::m_16, word_t, byte_t>;
    using index_t = std::conditional_t<CPUTraits::x_16, word_t, byte_t>;

    const alu_t zero = 0;

GS2_FORCE_INLINE uint8_t word_lo(word_t w) { return w & 0xFF; }
GS2_FORCE_INLINE uint8_t word_hi(word_t w) { return (w >> 8) & 0xFF; }
GS2_FORCE_INLINE word_t word(uint8_t lo, uint8_t hi) { return lo | (hi << 8); }

/* Memory Bus Routines */
/*
 Raw cache/MMU access depends only on BusCtx* (never Regs) so it can be
 out-of-lined later without escaping Regs. bus_read/bus_write wrap the raw
 access in a single bus_cycle, including cache hits.
*/
static GS2_FORCE_INLINE ColdReadResult bus_read_raw(const BusCtx *bus, uint32_t addr, uint32_t fast_cycles_rem) {
    uint32_t a = addr & 0xFFFFFFu;
    if constexpr (FetchCacheTraits::enabled) {
        cpu_state::ReadCaches *c = bus->reads;
        bool epoch_ok = true;
        if constexpr (FetchCacheTraits::check_epoch) {
            epoch_ok = (bus->mmu->get_read_map_epoch() == c->dread_epoch);
        }
        if (__builtin_expect(epoch_ok, 1)) {
            const uint32_t off0 = a - c->dread0.base;
            if (__builtin_expect(off0 < c->dread0.len, 1)) {
                return cached_read_byte(bus, c->dread0.ptr[off0], fast_cycles_rem);
            }
        }
        return range_cache_miss(bus, true, a, epoch_ok, fast_cycles_rem);
    } else {
        if (__builtin_expect((a & 0xF000u) == 0xC000u, 0)) {
            return bus_read_io_slow(bus, a, fast_cycles_rem);
        }
        return {bus->mmu->read(a), fast_cycles_rem};
    }
}

GS2_FORCE_INLINE uint8_t bus_read(Regs &r, const BusCtx *bus, uint32_t addr) {
    before_access(bus);
    ColdReadResult res = bus_read_raw(bus, addr, r.fast_cycles_rem);
    r.fast_cycles_rem = res.fast_cycles_rem;
    after_access(r, bus);
    return res.data;
}

static GS2_NOINLINE GS2_PRESERVE_MOST uint32_t bus_write_raw(const BusCtx *bus, uint32_t addr, uint8_t data, uint32_t fast_cycles_rem) {
    uint32_t a = addr & 0xFFFFFFu;
    if (__builtin_expect((a & 0xF000u) == 0xC000u, 0)) {
        return bus_write_io_slow(bus, a, data, fast_cycles_rem);
    }
    bus->mmu->write(a, data);
    return fast_cycles_rem;
}

GS2_FORCE_INLINE void bus_write(Regs &r, const BusCtx *bus, uint32_t addr, uint8_t data) {
    before_access(bus);
    r.fast_cycles_rem = bus_write_raw(bus, addr, data, r.fast_cycles_rem);
    after_access(r, bus);
}

GS2_FORCE_INLINE uint8_t vp_read(Regs &r, const BusCtx *bus, uint32_t addr) {
    before_access(bus);
    uint8_t data = bus->mmu->vp_read(addr);
    after_access(r, bus);
    return data;
}

/** Phantom Read Routines */
/*
 these are the same kinds of routines, EXCEPT - they are named this way
 because we may optionally not actually perform the work of the extra bus
 access, if not needed in an Apple II. (typically, a phantom read of the PC).
 */
// Normal phantom read - always performs
GS2_FORCE_INLINE void phantom_read(Regs &r, const BusCtx *bus, uint32_t address) {
    bus_read(r, bus, address);
}

// Phantom read - only performs if full_phantom_reads is true. This is used for PRs that just re-read program counter etc and can't affect I/O in Apple II..
GS2_FORCE_INLINE void phantom_read_ign(Regs &r, const BusCtx *bus, uint32_t address) {
    if constexpr (CPUTraits::full_phantom_reads) {
        bus_read(r, bus, address);
    } else {
        incr_cycles(r, bus);
    }
}

// Phantom write - always performs
GS2_FORCE_INLINE void phantom_write(Regs &r, const BusCtx *bus, uint32_t address, uint8_t value) {
    bus_write(r, bus, address, value);
}

// Ignorable phantom write. (Not sure this ever happens..)
GS2_FORCE_INLINE void phantom_write_ign(Regs &r, const BusCtx *bus, uint32_t address, uint8_t value) {
    if constexpr (CPUTraits::full_phantom_reads) {
        bus_write(r, bus, address, value);
    } else {
        incr_cycles(r, bus);
    }
}

/*** Data Memory Accessors */

// read_byte, read_word, write_byte, write_word - are "absolute" mode memory accessors.
/**
 * byte accessor. 
 * word accessor: in emul mode (or just plain 6502), the address will wrap from FFFF -> 0.
 *   In native mode, does not wrap, FFFF + 1 = 1'0000.
 */

/** word accessor. in emul mode, wraps. In native mode, does not wrap. */

GS2_FORCE_INLINE uint32_t make_direct_long(const Regs &r, uint8_t address) {
    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) {
            if ((r.d & 0xFF) == 0) {
                return (r.d | address) & 0xFFFF;
            }
            return (r.d + address);
        } else return (r.d + address) & 0xFFFF; // wrap if access exceeds 
    } else return address;
}

/** Calculate Data Access address from a 16-bit address */
GS2_FORCE_INLINE uint32_t make_address_long(const Regs &r, uint16_t address) {
    if constexpr (CPUTraits::has_65816_ops && !CPUTraits::e_mode)
        return (r.db_24 | address);
    else return address;
}

/* Used to read a word from a 16-bit address plus data bank */
GS2_FORCE_INLINE word_t read_word(Regs &r, const BusCtx *bus, uint16_t address) {
    uint32_t eaddr = make_address_long(r, address);
    byte_t vl = bus_read(r, bus, eaddr);
    byte_t vh = bus_read(r, bus, make_address_long(r, address + 1));
    word_t value = word(vl, vh);
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = value;)
    return value;
}

/* Used to write a word to a 16-bit address plus data bank */
GS2_FORCE_INLINE void write_word(Regs &r, const BusCtx *bus, uint16_t address, word_t value) {
    uint32_t eaddr = make_address_long(r, address);
    bus_write(r, bus, eaddr, word_lo(value));
    bus_write(r, bus, eaddr + 1, word_hi(value));
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = value;)
}

/*** Program Counter Memory Accessors ***/

/** Calculate Program Fetch address from a 16-bit address */
GS2_FORCE_INLINE uint32_t make_pc_long(const Regs &r, uint16_t address) {
    if constexpr (CPUTraits::has_65816_ops && !CPUTraits::e_mode) {
        return r.pb_24 | address;
    } else return address;
}

/** consume a word value from the program counter, and increment the PC accordingly. */
GS2_FORCE_INLINE uint16_t read_word_from_pc(Regs &r, const BusCtx *bus) {
    // make sure this is read lo-byte first.
    byte_t al = bus_read(r, bus, make_pc_long(r, r.pc));
    r.pc++;
    byte_t ah = bus_read(r, bus, make_pc_long(r, r.pc));
    r.pc++;
    
    return word(al, ah);
}

// Vector pull - read word using vector pull
GS2_FORCE_INLINE word_t read_word_bank0(Regs &r, const BusCtx *bus, uint16_t address) {
    byte_t vl = vp_read(r, bus, (uint16_t)(address));
    byte_t vh = vp_read(r, bus, (uint16_t)(address + 1));
    word_t value = word(vl, vh);
    TRACE(bus->trace_entry.eaddr = address; bus->trace_entry.data = value;)
    return value;
}

/**
ALU Operations

These are "function objects" that can be passed as parameters to the rmw_* functions.
The data operated upon has a width of alu_t (which is determined by the m_16 trait).
*/

struct IncrementOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        N++;
        set_n_z_flags(r, N);
    }
};

struct DecrementOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        N--;
        set_n_z_flags(r, N);
    }
};

struct ArithmeticShiftLeftOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        if constexpr (is_byte<alu_t>) {
            r.set_C((N & 0x80) != 0);
            N = N << 1;
        } else {
            r.set_C((N & 0x8000) != 0);
            N = N << 1;
        }
        set_n_z_flags(r, N);
        //TRACE(bus->trace_entry.data = N;)
    }
};

struct LogicalShiftRightOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        r.set_C((N & 0x01) != 0);
        N = N >> 1;
        set_n_z_flags(r, N);
    }
};

struct RotateLeftOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        if constexpr (is_byte<alu_t>) {
            bool C = ((N & 0x80) != 0);
            N = N << 1;
            N |= r.get_C();
            r.set_C(C);
            set_n_z_flags(r, N);
        } else {
            bool C = ((N & 0x8000) != 0);
            N = N << 1;
            N |= r.get_C();
            r.set_C(C);
            set_n_z_flags(r, N);
        }
    }
};

struct RotateRightOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        bool C = (N & 0x01) != 0;
        N = N >> 1;

        if constexpr (is_byte<alu_t>) N |= (r.get_C() << 7);
        else N |= (static_cast<uint16_t>(r.get_C()) << 15);

        r.set_C(C);
        set_n_z_flags(r, N);
    }
};

struct TestResetBitsOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        alu_t a = get_A(r);
        alu_t T = a & N;
        set_z_flag(r, T);
        N &= ~a;
    }   
};

struct TestSetBitsOp {
    GS2_FORCE_INLINE void operator()(Regs &r, alu_t& N) {
        alu_t a = get_A(r);
        alu_t T = a & N;
        set_z_flag(r, T);
        N |= a;
    }   
};

/**
This is the NEW address mode helper functions / templates / inlines
 */

// Type helper constants
template<typename T>
static constexpr bool is_byte = sizeof(T) == 1;

template<typename T>
static constexpr bool is_word = sizeof(T) == 2;

static GS2_FORCE_INLINE alu_t get_A(const Regs &r) {
    if constexpr (CPUTraits::m_16) return r.a;
    else return static_cast<uint8_t>(r.a);
}


static GS2_FORCE_INLINE index_t get_X(const Regs &r) {
    if constexpr (CPUTraits::x_16) return r.x;
    else return static_cast<uint8_t>(r.x);
}

static GS2_FORCE_INLINE void set_X(Regs &r, index_t v) {
    r.x = v; // In 8-bit X mode (and 6502/65C02), x_hi is always 0
}

static GS2_FORCE_INLINE index_t get_Y(const Regs &r) {
    if constexpr (CPUTraits::x_16) return r.y;
    else return static_cast<uint8_t>(r.y);
}

static GS2_FORCE_INLINE void set_Y(Regs &r, index_t v) {
    r.y = v; // In 8-bit X mode (and 6502/65C02), y_hi is always 0
}

GS2_FORCE_INLINE uint32_t _PC(const Regs &r) {
    if constexpr (CPUTraits::has_65816_ops) {
        return r.pb_24 | r.pc;
    } else {
        return r.pc;
    }
}

static GS2_FORCE_INLINE ColdReadResult fetch_byte_raw(const BusCtx *bus, uint32_t fpc, uint32_t fast_cycles_rem) {
    if constexpr (FetchCacheTraits::enabled) {
        cpu_state::ReadCaches *c = bus->reads;
        bool epoch_ok = true;
        if constexpr (FetchCacheTraits::check_epoch) {
            epoch_ok = (bus->mmu->get_read_map_epoch() == c->icache_epoch);
        }
        if (__builtin_expect(epoch_ok, 1)) {
            const uint32_t off0 = fpc - c->icache0.base;
            if (__builtin_expect(off0 < c->icache0.len, 1)) {
                return cached_read_byte(bus, c->icache0.ptr[off0], fast_cycles_rem);
            }
        }
        return range_cache_miss(bus, false, fpc, epoch_ok, fast_cycles_rem);
    } else {
        if (__builtin_expect((fpc & 0xF000u) == 0xC000u, 0)) {
            return bus_read_io_slow(bus, fpc, fast_cycles_rem);
        }
        return {bus->mmu->read(fpc), fast_cycles_rem};
    }
}

GS2_FORCE_INLINE uint8_t fetch_pc(Regs &r, const BusCtx *bus) {
    before_access(bus);
    ColdReadResult res = fetch_byte_raw(bus, _PC(r), r.fast_cycles_rem);
    r.fast_cycles_rem = res.fast_cycles_rem;
    after_access(r, bus);
    r.pc++;
    return res.data;
}

/** Memory Read/Write Helpers */

/* read_data - read either 1 or 2 bytes from memory depending on width of the type T. */
template<typename T>
GS2_FORCE_INLINE void read_data(Regs &r, const BusCtx *bus, uint32_t eaddr, T &reg) {
    TRACE(bus->trace_entry.f_write = 0;)
    if constexpr (is_byte<T>) {
        reg = bus_read(r, bus, eaddr);
    }
    if constexpr (is_word<T>) {
        
        reg = bus_read(r, bus, eaddr);
        reg |= (bus_read(r, bus, eaddr+1) << 8);
    }
}

/* write_data - write either 1 or 2 bytes to memory depending on width of the type T. */
template<typename T>
GS2_FORCE_INLINE void write_data(Regs &r, const BusCtx *bus, uint32_t eaddr, T reg) {
    TRACE(bus->trace_entry.f_write = 1;)
    if constexpr (is_byte<T>) {
        bus_write(r, bus, eaddr, reg);
    }
    if constexpr (is_word<T>) 
    {
        bus_write(r, bus, eaddr, word_lo(reg));
        bus_write(r, bus, eaddr+1, word_hi(reg));
    }
}


/* Same as write_data but writes hi byte first then lo byte - used by rmw */
template<typename T>
GS2_FORCE_INLINE void write_tada(Regs &r, const BusCtx *bus, uint32_t eaddr, T reg) {
    TRACE(bus->trace_entry.f_write = 1;)
    if constexpr (is_byte<T>) {
        bus_write(r, bus, eaddr, reg);
    }
    if constexpr (is_word<T>) {
        bus_write(r, bus, eaddr+1, word_hi(reg));
        bus_write(r, bus, eaddr, word_lo(reg));
    }
}

/** Direct Mode Helpers */
template<typename T>
GS2_FORCE_INLINE void read_data_direct(Regs &r, const BusCtx *bus, uint16_t eaddr_16, T &reg) {
    TRACE(bus->trace_entry.f_write = 0;)
    if constexpr (is_byte<T>) {
        reg = bus_read(r, bus, eaddr_16);  // cycle 4
    }
    // if we're in E mode, there will never be a second byte so don't have to deal with incrementing address here.
    if constexpr (is_word<T>) {        // TODO: might need special routine here in e-mode to wrap pointer inside the page
        reg = bus_read(r, bus, eaddr_16); // cycle 4
        reg |= (bus_read(r, bus, (uint16_t)(eaddr_16+1)) << 8); // cycle 4a
    }
}

template<typename T>
GS2_FORCE_INLINE void write_data_direct(Regs &r, const BusCtx *bus, uint16_t eaddr_16, T reg) {
    TRACE(bus->trace_entry.f_write = 1;)
    if constexpr (is_byte<T>) {
        bus_write(r, bus, eaddr_16, reg); // cycle 4
    }
    // if we're in E mode, there will never be a second byte so don't have to deal with incrementing address here.
    if constexpr (is_word<T>) {        
        bus_write(r, bus, (uint16_t)(eaddr_16), word_lo(reg)); // cycle 4
        bus_write(r, bus, (uint16_t)(eaddr_16+1), word_hi(reg)); // cycle 4a
    }
}

template<typename T>
GS2_FORCE_INLINE void write_tada_direct(Regs &r, const BusCtx *bus, uint16_t eaddr_16, T reg) {
    TRACE(bus->trace_entry.f_write = 1;)
    if constexpr (is_byte<T>) {
        bus_write(r, bus, eaddr_16, reg); // cycle 4
    }
    // if we're in E mode, there will never be a second byte so don't have to deal with incrementing address here.
    if constexpr (is_word<T>) {        
        bus_write(r, bus, (uint16_t)(eaddr_16+1), word_hi(reg)); // cycle 4a
        bus_write(r, bus, (uint16_t)(eaddr_16), word_lo(reg)); // cycle 4
    }
}

/** 8. Accumulator A mode.  */
template<typename T, typename Operation>
GS2_FORCE_INLINE void rmw_acc(Regs &r, const BusCtx *bus, Operation operation) {
    // phantom
    phantom_read_ign(r, bus, _PC(r));

    alu_t v = get_A(r);
    operation(r, v);
    /* set_A(r, v); */
    r.a = v;
}

/** 18. Immediate mode. */
template<typename T>
GS2_FORCE_INLINE void read_imm(Regs &r, const BusCtx *bus, T &reg) {
    if constexpr (is_byte<T>) {
        reg = fetch_pc(r, bus);
    } else if constexpr (is_word<T>) {
        uint16_t imm = fetch_pc(r, bus);
        imm |= fetch_pc(r, bus) << 8;
        reg = imm;
    }
    TRACE(bus->trace_entry.operand = reg; bus->trace_entry.f_op_sz = sizeof(T);)
}

/* 1. Absolute mode. */

GS2_FORCE_INLINE uint16_t address_abs (Regs &r, const BusCtx *bus) {
    uint16_t eaddr = fetch_pc(r, bus);
    eaddr |= fetch_pc(r, bus) << 8;

    TRACE(bus->trace_entry.operand = eaddr; )
    return eaddr;
}

template<typename T>
GS2_FORCE_INLINE void read_abs(Regs &r, const BusCtx *bus, T &reg) {
    uint32_t eaddr = address_abs(r, bus);

    if constexpr (CPUTraits::has_65816_ops)
        eaddr |= (r.db_24);

    read_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T>
GS2_FORCE_INLINE void write_abs(Regs &r, const BusCtx *bus, T reg) {
    uint32_t eaddr = address_abs(r, bus);

    if constexpr (CPUTraits::has_65816_ops)
        eaddr |= (r.db_24);

    write_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** 1d. Absolute (R-M-W) a */
template<typename T, typename Operation>
GS2_FORCE_INLINE void rmw_abs(Regs &r, const BusCtx *bus, Operation operation) {
    uint32_t eaddr = address_abs(r, bus);
    alu_t reg;

    if constexpr (CPUTraits::has_65816_ops)
        eaddr |= (r.db_24);

    read_data(r, bus, eaddr, reg);

    // Cycle 5. issue phantom cycle (during which we do the operation).
    // nmos 6502 does write during modify cycle.
    // 65c02 does read during modify cycle.
    // 65816 does read during modify cycle in native mode.
    // 65816 does write during modify cycle in emulation mode.

    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) // acts like nmos
            phantom_write(r, bus, eaddr, reg);
        else { // addr based on reg size
            if constexpr (sizeof(reg) == 1) phantom_read(r, bus, eaddr);
            else phantom_read(r, bus, eaddr+1);
        }  
    } else if constexpr (CPUTraits::has_65c02_ops) { // 65c02 used a read
        phantom_read(r, bus, eaddr);
    } else { // nmos used a write
        phantom_write(r, bus, eaddr, reg);
    }
    
    operation(r, reg);     // perform operation here: tmp and flags are modified appropriately.

    // Cycles 6a, 6. write back the result.
    write_tada(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/* 4. Absolute Long Address Modes */

GS2_FORCE_INLINE uint32_t address_long (Regs &r, const BusCtx *bus) {
    uint32_t eaddr = fetch_pc(r, bus);
    eaddr |= fetch_pc(r, bus) << 8;
    eaddr |= fetch_pc(r, bus) << 16;

    TRACE(bus->trace_entry.operand = eaddr; bus->trace_entry.f_op_sz = 3;)
    return eaddr;
}

template<typename T>
GS2_FORCE_INLINE void read_long(Regs &r, const BusCtx *bus, T &reg) {
    uint32_t eaddr = address_long(r, bus);

    read_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T>
GS2_FORCE_INLINE void write_long(Regs &r, const BusCtx *bus, T reg) {
    uint32_t eaddr = address_long(r, bus);

    write_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/* 5 . Absolute Long, X al,x */

template<typename T>
GS2_FORCE_INLINE uint32_t address_long_x (Regs &r, const BusCtx *bus, T index) {
    uint32_t base = fetch_pc(r, bus);
    base |= fetch_pc(r, bus) << 8;
    base |= fetch_pc(r, bus) << 16;
    uint32_t eaddr = (base + index); 

    TRACE(bus->trace_entry.operand = base; bus->trace_entry.f_op_sz = 3;)
    return eaddr;
}

template<typename T, typename U>
GS2_FORCE_INLINE void read_long_x(Regs &r, const BusCtx *bus, T &reg, U index) {
    uint32_t eaddr = address_long_x(r, bus, index);

    read_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T, typename U>
GS2_FORCE_INLINE void write_long_x(Regs &r, const BusCtx *bus, T reg, U index) {
    uint32_t eaddr = address_long_x(r, bus, index);

    write_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/* 6a. Absolute, X Mode */

/* 4. Add 1 cycle for indexing across page boundaries, or write, or X=0. 
When X=1 or in the emulation mode, this cycle contains invalid addresses:
 DBR, AAH, AAL+XL
 (i.e. it's a partial addition that effectively wraps on the same page)
*/

GS2_FORCE_INLINE uint32_t address_abs_x(Regs &r, const BusCtx *bus, uint32_t index) {
    uint32_t base;
    uint32_t eaddr;

    if constexpr (CPUTraits::has_65816_ops) {
        base = address_abs(r, bus);
        base = (r.db_24 | base);
        eaddr = base + index;

        if constexpr ((CPUTraits::e_mode) || (!CPUTraits::x_16)) {
            if ((base & 0xFF00) != (eaddr & 0xFF00)) { // if we crossed page boundary
                phantom_read(r, bus, (base & 0xFFFF00) | ((base + index) & 0xFF) );
            }
        } else {
            phantom_read(r, bus, eaddr); // TODO: not sure this is the correct phantom read.
        }
    } else {
        base = address_abs(r, bus);
        eaddr = (uint16_t)(base + index);          // force to 16-bit address space.
        if ((base & 0xFF00) != (eaddr & 0xFF00)) { // if we crossed page boundary
            phantom_read(r, bus, (base & 0xFF00) | ((base + index) & 0xFF) );
        }
    }
    return eaddr;
}

/** Same as above, except on a write, we always have the phantom read cycle. */
GS2_FORCE_INLINE uint32_t address_abs_x_write(Regs &r, const BusCtx *bus, uint32_t index) {
    uint32_t base;
    uint32_t eaddr;

    if constexpr (CPUTraits::has_65816_ops) {
        base = address_abs(r, bus);
        base = (r.db_24 | base);
        eaddr = base + index;

        if constexpr ((CPUTraits::e_mode) || (!CPUTraits::x_16)) {
            phantom_read(r, bus, (base & 0xFFFF00) | ((base + index) & 0xFF) );
        } else {
            phantom_read(r, bus, eaddr); // TODO: not sure this is the correct phantom read.
        }
    } else {
        base = address_abs(r, bus);
        eaddr = (uint16_t)(base + index);          // force to 16-bit address space.
        phantom_read(r, bus, (base & 0xFF00) | ((base + index) & 0xFF) );
    }
    return eaddr;
}

template<typename T, typename U>
GS2_FORCE_INLINE void read_abs_x(Regs &r, const BusCtx *bus, T &reg, U index) {
    uint32_t eaddr = address_abs_x(r, bus, index);

    read_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T, typename U>
GS2_FORCE_INLINE void write_abs_x(Regs &r, const BusCtx *bus, T reg, U index) {
    uint32_t eaddr = address_abs_x_write(r, bus, index);

    write_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

GS2_FORCE_INLINE uint32_t address_rmw_abs_x(Regs &r, const BusCtx *bus, uint32_t index) {
    uint32_t base;
    uint32_t eaddr;

    if constexpr (CPUTraits::has_65816_ops) {
        base = address_abs(r, bus);
        base = (r.db_24 | base);
        eaddr = base + index;

        if constexpr ((CPUTraits::e_mode) || (!CPUTraits::x_16)) {
            phantom_read(r, bus, (base & 0xFFFF00) | ((base + index) & 0xFF) );
        } else {
            phantom_read(r, bus, eaddr); // TODO: not sure this is the correct phantom read.
        }
    } else {
        base = address_abs(r, bus);
        eaddr = (uint16_t)(base + index);          // force to 16-bit address space.
        phantom_read(r, bus, (base & 0xFF00) | ((base + index) & 0xFF) );
    }
    return eaddr;
}

template<typename T, typename Operation>
GS2_FORCE_INLINE void rmw_abs_x(Regs &r, const BusCtx *bus, Operation operation) {
    alu_t reg;

    // I think it needs the phantom every time, not just on page cross
    uint32_t eaddr = address_rmw_abs_x(r, bus, get_X(r)); // cycles 2,3,4

    read_data(r, bus, eaddr, reg);

    // TODO: keep eye on this in case it's still wrong...
    // Cycle 6

    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) // acts like nmos
            phantom_write(r, bus, eaddr, reg);
        else { // addr based on reg size
            if constexpr (sizeof(reg) == 1) phantom_read(r, bus, eaddr);
            else phantom_read(r, bus, eaddr+1);
        }  
    } else if constexpr (CPUTraits::has_65c02_ops) { // 65c02 used a read
        phantom_read(r, bus, eaddr);
    } else { // nmos used a write
        phantom_write(r, bus, eaddr, reg);
    }
    operation(r, reg);

    write_tada(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/* 10a. Direct Mode - Zero Page Mode */

GS2_FORCE_INLINE uint16_t address_direct (Regs &r, const BusCtx *bus) {
    uint8_t operand = fetch_pc(r, bus); // cycle 2
    TRACE(bus->trace_entry.operand = operand; )
    // conditions:
    // 6502
    // 816 in e-mode, dl is zero
    // 816 in e-mode, dl nonzero, or 816 in n-mode
    uint16_t eaddr_16;

    if constexpr (!CPUTraits::has_65816_ops) {
        eaddr_16 = operand;
    } else {
        if constexpr (CPUTraits::e_mode) {
            if ((r.d & 0xFF) == 0) {
                eaddr_16 = r.d | operand;
            } else {
                eaddr_16 = (r.d + operand); // with just direct there can be no page wrapping.
            }
        } else {
            eaddr_16 = (r.d + operand);
        }

        if (r.d & 0xFF) { // extra cycle taken if DP low is non-zero
            phantom_read_ign(r, bus, make_pc_long(r, r.pc)); // cycle 2a - PhantomIgn: PC+1 (current PC)
        }
    }
    return eaddr_16;
}

/** Address Mode: 10a. Direct d (Read) */
template<typename T>
GS2_FORCE_INLINE void read_direct(Regs &r, const BusCtx *bus, T &reg) {

    uint16_t eaddr_16 = address_direct(r, bus);

    read_data_direct(r, bus, eaddr_16, reg);

    TRACE(bus->trace_entry.eaddr = eaddr_16; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** Address Mode: 10a. Direct d (Write) */
template<typename T>
GS2_FORCE_INLINE void write_direct(Regs &r, const BusCtx *bus, T reg) {

    uint16_t eaddr_16 = address_direct(r, bus);

    write_data_direct(r, bus, eaddr_16, reg);

    TRACE(bus->trace_entry.eaddr = eaddr_16; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** Address Mode: 10b. Direct d (RMW) */
template<typename T, typename Operation>
GS2_FORCE_INLINE void rmw_direct(Regs &r, const BusCtx *bus, Operation operation) {
    uint16_t eaddr_16 = address_direct(r, bus); // cycle 2 and perhaps 2a
    alu_t reg;

    read_data_direct(r, bus, eaddr_16, reg);

    // do operation
    operation(r, reg);
    phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // cycle 4

    write_tada_direct(r, bus, eaddr_16, reg);

    TRACE(bus->trace_entry.eaddr = eaddr_16; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** 16a. Direct, X */
GS2_FORCE_INLINE uint16_t address_direct_x (Regs &r, const BusCtx *bus, uint32_t index) {
    uint8_t operand = fetch_pc(r, bus); // cycle 2
    TRACE(bus->trace_entry.operand = operand; )
    // conditions:
    // 6502
    // 816 in e-mode, dl is zero
    // 816 in e-mode, dl nonzero, or 816 in n-mode
    uint16_t eaddr_16;

    if constexpr (!CPUTraits::has_65816_ops) {
        eaddr_16 = (uint8_t)(operand + index);
        phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // cycle 3
    } else {
        if constexpr (CPUTraits::e_mode) {
            if ((r.d & 0xFF) == 0) {
                eaddr_16 = (r.d | (uint8_t) (operand + index));
            } else {
                eaddr_16 = (r.d + operand + index); // with just direct there can be no page wrapping.
            }
        } else {
            eaddr_16 = (r.d + operand + index);
        }

        if (r.d & 0xFF) { // extra cycle taken if DP low is non-zero
            phantom_read_ign(r, bus, make_pc_long(r, r.pc)); // cycle 2a - PhantomIgn: PC+1 (current PC)
        }

        phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // cycle 3
    }
    return eaddr_16;
}

/** Address Mode: 16a. Direct d, X (Read) */
template<typename T, typename U>
GS2_FORCE_INLINE void read_direct_x(Regs &r, const BusCtx *bus, T &reg, U index ) {

    uint16_t eaddr_16 = address_direct_x(r, bus, index);

    read_data_direct(r, bus, eaddr_16, reg);

    TRACE(bus->trace_entry.eaddr = eaddr_16; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** Address Mode: 16a. Direct d, X (Write) */
template<typename T, typename U>
GS2_FORCE_INLINE void write_direct_x(Regs &r, const BusCtx *bus, T reg, U index ) {

    uint16_t eaddr_16 = address_direct_x(r, bus, index); // cycle 2

    write_data_direct(r, bus, eaddr_16, reg);

    TRACE(bus->trace_entry.eaddr = eaddr_16; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** Address Mode: 16b. Direct, X (RMW) */
template<typename T,typename Operation>
GS2_FORCE_INLINE void rmw_direct_x(Regs &r, const BusCtx *bus, Operation operation) {
    uint16_t eaddr_16 = address_direct_x(r, bus, get_X(r)); // these are only X here..
    alu_t reg;

    read_data_direct(r, bus, eaddr_16, reg);

    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) // acts like nmos
            phantom_write(r, bus, eaddr_16, reg);
        else { // addr based on reg size
            if constexpr (sizeof(reg) == 1) phantom_read(r, bus, eaddr_16);
            else phantom_read(r, bus, (uint16_t)(eaddr_16+1));
        }  
    } else if constexpr (CPUTraits::has_65c02_ops) { // 65c02 used a read
        phantom_read(r, bus, eaddr_16);
    } else { // nmos used a write
        phantom_write(r, bus, eaddr_16, reg);
    }

    operation(r, reg);

    write_tada_direct(r, bus, eaddr_16, reg);

    TRACE(bus->trace_entry.eaddr = eaddr_16; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** 11. Direct Indexed Indirect (d,x) */

template<typename T, typename U>
GS2_FORCE_INLINE void read_direct_x_ind(Regs &r, const BusCtx *bus, T &reg, U index ) {
    uint16_t eaddr_16 = address_direct_x(r, bus, index);
    uint16_t temp;
    uint32_t eaddr;

    if constexpr (CPUTraits::has_65816_ops && !CPUTraits::e_mode) {
        read_data_direct(r, bus, eaddr_16, temp);
        eaddr = temp;
    } else {
    //    if constexpr (CPUTraits::e_mode) {
        // in e mode the +1 needs to wrap inside its page.
        eaddr = bus_read(r, bus, (uint16_t)(eaddr_16));
        eaddr |= bus_read(r, bus, (uint16_t)(eaddr_16 & 0xFF00) | (uint8_t)((eaddr_16 & 0x00FF) + 1)) << 8;
    }
    if constexpr (CPUTraits::has_65816_ops) eaddr = (r.db_24 | eaddr); // add data bank

    read_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** Address Mode: 11. Direct Indexed Indirect (d,x) (Write) */
template<typename T, typename U>
GS2_FORCE_INLINE void write_direct_x_ind(Regs &r, const BusCtx *bus, T reg, U index ) {
    uint16_t eaddr_16 = address_direct_x(r, bus, index); // cycle 2
    uint16_t temp;
    uint32_t eaddr;

    if constexpr (CPUTraits::has_65816_ops && !CPUTraits::e_mode) {
        read_data_direct(r, bus, eaddr_16, temp);
        eaddr = temp;
    } else {
        // in e mode the +1 needs to wrap inside its page.
        eaddr = bus_read(r, bus, (uint16_t)(eaddr_16));
        eaddr |= bus_read(r, bus, (uint16_t)(eaddr_16 & 0xFF00) | (uint8_t)((eaddr_16 & 0x00FF) + 1)) << 8;
    }    
    if constexpr (CPUTraits::has_65816_ops) eaddr = (r.db_24 | eaddr); // add data bank

    write_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** 12. Direct Indirect         (d) */

GS2_FORCE_INLINE uint32_t address_direct_indirect(Regs &r, const BusCtx *bus) {
    uint16_t eaddr_16 = address_direct(r, bus); // cycle 2

    uint32_t eaddr = bus_read(r, bus, (uint16_t)(eaddr_16)); // cycle 3
    eaddr |= bus_read(r, bus, (uint16_t)(eaddr_16+1)) << 8; // cycle 4
    if constexpr (CPUTraits::has_65816_ops) eaddr |= r.db_24; // cycle 5
    TRACE(bus->trace_entry.eaddr = eaddr;)
    return eaddr;
}

template<typename T>
GS2_FORCE_INLINE void read_direct_indirect(Regs &r, const BusCtx *bus, T &reg) {
    uint32_t eaddr = address_direct_indirect(r, bus); // cycle 2

    read_data(r, bus, eaddr, reg);

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T>
GS2_FORCE_INLINE void write_direct_indirect(Regs &r, const BusCtx *bus, T reg) {
    uint32_t eaddr = address_direct_indirect(r, bus); // cycle 2

    write_data(r, bus, eaddr, reg);
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}


/** Address Mode: 13. Direct Indirect Indexed  (d),y  (Read) */
/* Add 1 cycle for indexing across page boundaries; (a) X = 1 or EM or 6502 , with page crossing
                   or write,
                   or X=0. (b)
   When X=1 or in the emulation mode, this cycle contains invalid addresses (c)*/

template<typename T, typename U>
GS2_FORCE_INLINE void read_direct_ind_x(Regs &r, const BusCtx *bus, T &reg, U index ) {

    // Get operand from PC and load data word from that DP address
    uint16_t eaddr_16 = address_direct_indirect(r, bus);
    
    uint32_t base;
    uint32_t eaddr;

    //phantom_read needed here similar to address_abs_x
    if constexpr (CPUTraits::has_65816_ops) {
        base = (r.db_24 | eaddr_16); // add data bank
        eaddr = /* eaddr_16 */ base + index; // calculate effective address

        if constexpr ((CPUTraits::e_mode) || (!CPUTraits::x_16)) { // (c)
            if ((eaddr & 0xFF00) != (base & 0xFF00)) {
                // Invalid-address phantom: bank|base_hi | ((base_lo + index) & 0xFF).
                // Since eaddr = base + index, that is eaddr & 0xFF.  Using
                // (eaddr + index) would double-add the index and corrupt the
                // low byte (same bug as the NMOS branch fixed below).
                phantom_read(r, bus, (base & 0xFFFF00) | (eaddr & 0xFF));
            }
        } else {  // (b)
            phantom_read(r, bus, eaddr);
        }
        read_data(r, bus, eaddr, reg);
    } else { // 65c02 and NMOS 6502
        base = eaddr_16;
        eaddr = (uint16_t)(base + index); // calculate effective address

        if ((eaddr & 0xFF00) != (base & 0xFF00)) {
            // NMOS/65C02 page-cross phantom read for LDA (zp),Y: address is
            // (base & 0xFF00) | (eaddr & 0xFF); see write_direct_ind_x note.
            phantom_read(r, bus, (base & 0x00FF00) | (eaddr & 0xFF));
        }
        read_data(r, bus, (uint16_t)eaddr, reg);
    }

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T, typename U>
GS2_FORCE_INLINE void write_direct_ind_x(Regs &r, const BusCtx *bus, T reg, U index ) {

    // Get operand from PC and load data word from that DP address
    uint16_t eaddr_16 = address_direct_indirect(r, bus);
    
    uint32_t base;
    uint32_t eaddr;

    //phantom_read needed here similar to address_abs_x
    // All 65816 traits also set has_65c02_ops, so 65C02-only behavior
    // must be else-if after has_65816_ops (same pattern as RMW).
    if constexpr (CPUTraits::has_65816_ops) {
        base = r.db_24 | eaddr_16; // add data bank
        eaddr = base + index; // calculate effective address

        if constexpr ((CPUTraits::e_mode) || (!CPUTraits::x_16)) { // (c)
            // Invalid-address phantom on STA (dp),Y: bank|base_hi | (eaddr & 0xFF).
            // eaddr = base + index already, so (eaddr + index) would double-add
            // the index -- same bug fixed on the NMOS branch below.
            phantom_read(r, bus, (base & 0xFFFF00) | (eaddr & 0xFF));
        } else {  // (b)
            phantom_read(r, bus, eaddr);
        }
        write_data(r, bus, eaddr, reg);
    } else if constexpr (CPUTraits::has_65c02_ops) {
        // 65C02 STA (zp),Y: extra cycle is not a dummy-read of EA
        // (mb-audit 41:01:09 / AppleWin GH#52). 65816 is NMOS-like
        // and must not take this path.
        base = eaddr_16;
        eaddr = (uint16_t)(base + index);
        phantom_read_ign(r, bus, (base & 0x00FF00) | (eaddr & 0xFF));
        write_data(r, bus, (uint16_t)eaddr, reg);
    } else {
        // NMOS 6502 phantom read for STA (zp),Y: always occurs, at
        // (base_hi << 8) | ((base_lo + index) & 0xFF)  i.e. the final
        // effective-address low byte combined with the *un-carried* high
        // byte. Equivalent to (base & 0xFF00) | (eaddr & 0xFF).
        // The previous formula added `index` twice, corrupting the low
        // byte and causing bogus register-side-effect reads e.g. clearing
        // IFR.T2 on a Mockingboard 6522 during another 6522's setup
        // (mb-audit 11:14:02).
        base = eaddr_16;
        eaddr = (uint16_t)(base + index);
        phantom_read(r, bus, (base & 0x00FF00) | (eaddr & 0xFF));
        write_data(r, bus, (uint16_t)eaddr, reg);
    }

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** Address Mode: 14. Direct Indirect Indexed Long  [d],y  (Read) */
template<typename T, typename U>
GS2_FORCE_INLINE void read_direct_ind_x_long(Regs &r, const BusCtx *bus, T &reg, U index ) {
    uint32_t eaddr = address_direct_indirect_long(r, bus);
    eaddr += index;
    read_data(r, bus, eaddr, reg);
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T, typename U>
GS2_FORCE_INLINE void write_direct_ind_x_long(Regs &r, const BusCtx *bus, T reg, U index ) {
    uint32_t eaddr = address_direct_indirect_long(r, bus);
    eaddr += index;
    write_data(r, bus, eaddr, reg);
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** 15. Direct Indirect Long    [d] */

GS2_FORCE_INLINE uint32_t address_direct_indirect_long(Regs &r, const BusCtx *bus) {
    uint16_t eaddr_16 = address_direct(r, bus); // cycle 2

    uint32_t eaddr = bus_read(r, bus, (uint16_t)(eaddr_16)); // cycle 3
    eaddr |= bus_read(r, bus, (uint16_t)(eaddr_16+1)) << 8; // cycle 4
    eaddr |= bus_read(r, bus, (uint16_t)(eaddr_16+2)) << 16; // cycle 5
    //TRACE(bus->trace_entry.eaddr = eaddr;)
    return eaddr;
}

template<typename T>
GS2_FORCE_INLINE void read_direct_ind_long(Regs &r, const BusCtx *bus, T &reg) {
    uint32_t eaddr = address_direct_indirect_long(r, bus);
    read_data(r, bus, eaddr, reg);
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

template<typename T>
GS2_FORCE_INLINE void write_direct_ind_long(Regs &r, const BusCtx *bus, T reg ) {
    uint32_t eaddr = address_direct_indirect_long(r, bus);
    write_data(r, bus, eaddr, reg);
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = sizeof(T)-1;)
}

/** 23. Stack Relative    d, s */

GS2_FORCE_INLINE uint16_t address_stack_relative(Regs &r, const BusCtx *bus) {
    uint8_t offset = fetch_pc(r, bus);
    uint16_t eaddr = r.sp + offset;
    phantom_read_ign(r, bus, make_pc_long(r, r.pc)); // cycle 3
    TRACE(bus->trace_entry.operand = offset;)
    return eaddr;
}

template<typename T>
GS2_FORCE_INLINE void read_stack_relative(Regs &r, const BusCtx *bus, T &reg) {
    uint16_t eaddr = address_stack_relative(r, bus);

    if constexpr (is_byte<T>) {
        reg = bus_read(r, bus, eaddr);
        TRACE(bus->trace_entry.f_data_sz = 0;)
    }
    if constexpr (is_word<T>) { // TODO: unsure about wrapping semantics here, but probably forced to stay on bank 0
        reg = bus_read(r, bus, eaddr);
        reg |= (bus_read(r, bus, (uint16_t)(eaddr+1)) << 8);
        TRACE(bus->trace_entry.f_data_sz = 1;)
    }
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg;)
}

template<typename T>
GS2_FORCE_INLINE void write_stack_relative(Regs &r, const BusCtx *bus, T reg) {
    uint16_t eaddr = address_stack_relative(r, bus);

    if constexpr (is_byte<T>) {
        write_data(r, bus, eaddr, reg);
        TRACE(bus->trace_entry.f_data_sz = 0;)
    }
    if constexpr (is_word<T>) { // TODO: unsure about wrapping semantics here, but probably forced to stay on bank 0
        write_data(r, bus, eaddr, reg);
        //write_data(r, bus, (uint16_t)(eaddr+1), word_hi(reg));
        TRACE(bus->trace_entry.f_data_sz = 1;)
    }
    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg;)
}

template<typename T>
GS2_FORCE_INLINE void read_stack_relative_y(Regs &r, const BusCtx *bus, T &reg) {
    uint16_t addr = address_stack_relative(r, bus); // cycle 1-3

    uint32_t base = bus_read(r, bus, (uint16_t)(addr)); // cycle 4
    base |= (bus_read(r, bus, (uint16_t)(addr+1)) << 8); // cycle 5
    
    phantom_read(r, bus, r.sp); // cycle 6

    base |= (r.db_24);
    uint32_t eaddr = base + get_Y(r);

    if constexpr (is_byte<T>) {
        reg = bus_read(r, bus, eaddr); // cycle 7
    }
    if constexpr (is_word<T>) { 
        reg = bus_read(r, bus, eaddr); // cycle 7
        reg |= (bus_read(r, bus, (eaddr+1)) << 8); // cycle 7a
    }

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = 1;)
}

template<typename T>
GS2_FORCE_INLINE void write_stack_relative_y(Regs &r, const BusCtx *bus, T reg) {
    uint16_t addr = address_stack_relative(r, bus); // cycle 1-3

    uint32_t base = bus_read(r, bus, (uint16_t)(addr)); // cycle 4
    base |= (bus_read(r, bus, (uint16_t)(addr+1)) << 8); // cycle 5
    
    phantom_read(r, bus, r.sp); // cycle 6

    base |= r.db_24;
    uint32_t eaddr = base + get_Y(r);

    if constexpr (is_byte<T>) {
        bus_write(r, bus, eaddr, reg); // cycle 7
    }
    if constexpr (is_word<T>) {
        bus_write(r, bus, eaddr, reg); // cycle 7
        bus_write(r, bus, (eaddr+1), reg >> 8); // cycle 7a
    }

    TRACE(bus->trace_entry.eaddr = eaddr; bus->trace_entry.data = reg; bus->trace_entry.f_data_sz = 1;)
}

/** Immediate mode */

/** Stack Register Transfers */

template<typename T>
GS2_FORCE_INLINE void transfer_x_s(Regs &r, const BusCtx *bus, T reg) {
    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) {
            r.sp = static_cast<uint16_t>(0x0100u | word_lo(reg));
        } else {
            // if x is 8-bit:  top byte will be zero (8 bit extended to 16-bit)
            // if x is 16-bit, this will be a 16-bit transfer
            r.sp = reg; 
        }
    } else {
        r.sp = static_cast<uint16_t>(0x0100u | static_cast<uint8_t>(reg));
    }
    phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
}

template<typename T>
GS2_FORCE_INLINE void transfer_s_reg(Regs &r, const BusCtx *bus, T &reg) {
    reg = static_cast<T>(r.sp);
    set_n_z_flags(r, reg);

    phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
}

// TODO: transfer size is determined by destination register size.

template<typename T, typename U>
GS2_FORCE_INLINE void transfer_reg_reg(Regs &r, const BusCtx *bus, T S, U &D) {
    D = static_cast<U>(S);
    set_n_z_flags(r, D);
    phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
    TRACE(bus->trace_entry.data = S;)
}


/**
 * This group of routines implement reused addressing mode calculations.
 *
 */
/**
 * Set the N and Z flags based on the value. Used by all arithmetic instructions, as well
 * as load instructions.
 */

static inline uint8_t nz_flags(uint8_t p, alu_t value) {
    uint8_t nz = (value == 0) ? FLAG_Z : 0;
    if constexpr (is_word<alu_t>) {
        nz |= static_cast<uint8_t>(value >> 8) & FLAG_N;
    } else {
        nz |= static_cast<uint8_t>(value & FLAG_N);
    }
    return static_cast<uint8_t>((p & ~(FLAG_N | FLAG_Z)) | nz);
}

template<typename T>
static GS2_FORCE_INLINE void set_n_z_flags(Regs &r, T value) {
    uint8_t nz = (value == 0) ? FLAG_Z : 0;
    if constexpr (is_word<T>) {
        nz |= static_cast<uint8_t>((value >> 8) & FLAG_N);
    } else {
        nz |= static_cast<uint8_t>(value & FLAG_N);
    }
    r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_Z)) | nz);
}

template<typename T>
static GS2_FORCE_INLINE void set_n_z_v_flags(Regs &r, T value, T N) {
    uint8_t flags = (value == 0) ? FLAG_Z : 0;
    if constexpr (is_word<T>) {
        flags |= static_cast<uint8_t>((N >> 8) & (FLAG_N | FLAG_V));
    } else {
        flags |= static_cast<uint8_t>(N & (FLAG_N | FLAG_V));
    }
    r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_V | FLAG_Z)) | flags);
}

/* only set Z flag - used by some 65c02 instructions */
template<typename T>
static GS2_FORCE_INLINE void set_z_flag(Regs &r, T value) {
    r.set_Z(value == 0);
}

/**
 * Convert a binary-coded decimal byte to an integer.
 * Each nibble represents a decimal digit (0-9).
 */
inline uint8_t bcd_to_int(byte_t bcd) {
    return ((bcd >> 4) * 10) + (bcd & 0x0F);
}

inline uint16_t bcd_to_int(word_t bcd) {
    return ((bcd >> 12) * 1000) + 
           ((bcd >> 8 & 0x000F) * 100) +
           ((bcd >> 4 & 0x000F) * 10) + 
           (bcd & 0x0F);
}

/**
 * Convert an integer (0-99) to binary-coded decimal format.
 * Returns a byte with each nibble representing a decimal digit.
 */
inline byte_t int_to_bcd(uint8_t n) {
    uint8_t n1 = n % 100;
    return ((n1 / 10) << 4) | (n1 % 10);
}

inline word_t int_to_bcd16(word_t n) {
    uint16_t n1 = n % 10000;
    return ((n1 / 1000) << 12) | (((n1 / 100) % 10) << 8) | 
           (((n1 / 10) % 10) << 4) | (n1 % 10);
}

/**
 * perform accumulator addition. M is current value of accumulator. 
 * cpu: cpu flag
 * N: number being added to accumulator
 */
GS2_FORCE_INLINE void add_and_set_flags(Regs &r, uint8_t N) {
    if (!r.get_D()) {  // binary mode
        uint8_t M = r.get_a_lo();
        uint32_t S = M + N + r.get_C();
        uint8_t S8 = (uint8_t) S;
        r.set_a_lo(S8);
        uint8_t flags = ((S & 0x0100) ? FLAG_C : 0)
            | ((!((M ^ N) & 0x80) && ((M ^ S8) & 0x80)) ? FLAG_V : 0)
            | ((S8 == 0) ? FLAG_Z : 0)
            | (S8 & FLAG_N);
        r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_V | FLAG_Z | FLAG_C)) | flags);
    } else {              // decimal mode
        add_bcd_8_set_flags(r, N);
    }
}

GS2_FORCE_INLINE void add_and_set_flags(Regs &r, word_t N) {
    if (!r.get_D()) {  // binary mode
        word_t M = r.a;
        uint32_t S = M + N + r.get_C();
        word_t S16 = (word_t) S;
        r.a = S16;
        uint8_t flags = ((S & 0x1'0000) ? FLAG_C : 0)
            | ((!((M ^ N) & 0x8000) && ((M ^ S16) & 0x8000)) ? FLAG_V : 0)
            | ((S16 == 0) ? FLAG_Z : 0)
            | static_cast<uint8_t>((S16 >> 8) & FLAG_N);
        r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_V | FLAG_Z | FLAG_C)) | flags);
    } else {
        add_bcd_16_set_flags(r, N);
    }
}

struct BcdResult {
    uint16_t res;
    uint8_t c;
    uint8_t z;
    uint8_t v;
    uint8_t n;
};

GS2_NOINLINE
static BcdResult add_bcd_8_pure(uint8_t a, uint8_t b, uint8_t carry) {
    int16_t binary_sum = a + b;

    uint16_t AL = (a & 0x0F) + (b & 0x0F) + carry;

    if (AL >= 0x0A) AL = ((AL + 0x06) & 0x0F) + 0x10;

    uint16_t UA = (a & 0xF0) + (b & 0xF0) + AL;
    if (UA >= 0xA0) UA += 0x60;

    int16_t SA = (int8_t)(a & 0xF0) + (int8_t)(b & 0xF0) + (int16_t)AL;

    uint8_t res = UA & 0xFF;
    uint8_t c = (UA >= 0x100);
    uint8_t z;
    if constexpr (CPUTraits::has_65c02_ops == false) {
        z = ((binary_sum & 0xFF) == 0); // NMOS 6502
    } else {
        z = (res == 0);
    }
    uint8_t v = (SA < -128 || SA > 127);
    uint8_t n = (UA & 0x80) != 0;
    return {res, c, z, v, n};
}

GS2_NOINLINE
static BcdResult add_bcd_16_pure(uint16_t a, uint16_t b, uint8_t carry) {
    BcdResult lo = add_bcd_8_pure(a & 0xFF, b & 0xFF, carry);
    BcdResult hi = add_bcd_8_pure((a >> 8) & 0xFF, (b >> 8) & 0xFF, lo.c);
    uint16_t res = (uint16_t)((hi.res << 8) | lo.res);
    return {res, hi.c, (uint8_t)(res == 0), hi.v, hi.n};
}

GS2_NOINLINE
static BcdResult sub_bcd_8_pure(uint8_t a, uint8_t b, uint8_t carry) {
    int16_t binary_sum = a - b + carry;

    uint8_t N1 = b ^ 0xFF;

    int16_t AL = (a & 0x0F) - (b & 0x0F) + carry - 1;

    if (AL < 0) AL = ((AL - 0x06) & 0x0F) - 0x10;

    int16_t UA = (a & 0xF0) - (b & 0xF0) + AL;

    uint8_t v = !((a ^ N1) & 0x80) && ((a ^ UA) & 0x80);

    if (UA < 0) UA -= 0x60;

    uint8_t res = UA & 0xFF;
    uint8_t c = !(UA < 0);
    uint8_t z;
    if constexpr (CPUTraits::has_65c02_ops == false) {
        z = ((binary_sum & 0xFF) == 0); // NMOS 6502
    } else {
        z = (res == 0);
    }
    uint8_t n = (UA & 0x80) != 0;
    return {res, c, z, v, n};
}

GS2_NOINLINE
static BcdResult sub_bcd_16_pure(uint16_t a, uint16_t b, uint8_t carry) {
    BcdResult lo = sub_bcd_8_pure(a & 0xFF, b & 0xFF, carry);
    BcdResult hi = sub_bcd_8_pure((a >> 8) & 0xFF, (b >> 8) & 0xFF, lo.c);
    uint16_t res = (uint16_t)((hi.res << 8) | lo.res);
    return {res, hi.c, (uint8_t)(res == 0), hi.v, hi.n};
}

GS2_FORCE_INLINE void apply_bcd_flags(Regs &r, const BcdResult &res) {
    uint8_t flags = (res.c ? FLAG_C : 0) | (res.z ? FLAG_Z : 0) | (res.v ? FLAG_V : 0) | (res.n ? FLAG_N : 0);
    r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_V | FLAG_Z | FLAG_C)) | flags);
}

GS2_FORCE_INLINE void add_bcd_8_set_flags(Regs &r, uint8_t b) {
    BcdResult res = add_bcd_8_pure(r.get_a_lo(), b, r.get_C());
    r.set_a_lo((uint8_t)res.res);
    apply_bcd_flags(r, res);
}

GS2_FORCE_INLINE void add_bcd_16_set_flags(Regs &r, word_t b) {
    BcdResult res = add_bcd_16_pure(r.a, b, r.get_C());
    r.a = res.res;
    apply_bcd_flags(r, res);
}

GS2_FORCE_INLINE void sub_bcd_8_set_flags(Regs &r, uint8_t b) {
    BcdResult res = sub_bcd_8_pure(r.get_a_lo(), b, r.get_C());
    r.set_a_lo((uint8_t)res.res);
    apply_bcd_flags(r, res);
}

GS2_FORCE_INLINE void sub_bcd_16_set_flags(Regs &r, uint16_t b) {
    BcdResult res = sub_bcd_16_pure(r.a, b, r.get_C());
    r.a = res.res;
    apply_bcd_flags(r, res);
}

// see https://www.righto.com/2012/12/the-6502-overflow-flag-explained.html?m=1
// "Subtraction on the 6502" section.

/* Does subtraction based on 3 inputs: M, N, and C. 
 * Sets flags, returns the result of the subtraction. But does not store it in the accumulator.
 * Caller may store the result in the accumulator if desired.
   This is no longer used. Deprecated.
 */
/* inline uint8_t subtract_core(ExecCtx *cpu, uint8_t M, uint8_t N, uint8_t C) {
    uint8_t N1 = N ^ 0xFF;
    uint32_t S = M + N1 + C;
    uint8_t S8 = (uint8_t) S;
    cpu->C = (S & 0x0100) >> 8;
    cpu->V =  !((M ^ N1) & 0x80) && ((M ^ S8) & 0x80);
    set_n_z_flags(r, S8);
    return S8;
} */

GS2_FORCE_INLINE void subtract_and_set_flags(Regs &r, uint8_t N) {
    uint8_t C = r.get_C();

    if (!r.get_D()) {
        uint8_t M = r.get_a_lo();

        uint8_t N1 = N ^ 0xFF;
        uint32_t S = M + N1 + C;
        uint8_t S8 = (uint8_t) S;
        r.set_a_lo(S8);
        uint8_t flags = ((S & 0x0100) ? FLAG_C : 0)
            | ((!((M ^ N1) & 0x80) && ((M ^ S8) & 0x80)) ? FLAG_V : 0)
            | ((S8 == 0) ? FLAG_Z : 0)
            | (S8 & FLAG_N);
        r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_V | FLAG_Z | FLAG_C)) | flags);
    } else {
        sub_bcd_8_set_flags(r, N);
    }
}

// subtract from 16-bit accumulator
GS2_FORCE_INLINE void subtract_and_set_flags(Regs &r, word_t N) {
    byte_t C = r.get_C();

    if (!r.get_D()) {
        word_t M = r.a;

        word_t N1 = N ^ 0xFFFF;
        uint32_t S = M + N1 + C;
        word_t S16 = (word_t) S;
        r.a = S16;
        uint8_t flags = ((S & 0x1'0000) ? FLAG_C : 0)
            | ((!((M ^ N1) & 0x8000) && ((M ^ S16) & 0x8000)) ? FLAG_V : 0)
            | ((S16 == 0) ? FLAG_Z : 0)
            | static_cast<uint8_t>((S16 >> 8) & FLAG_N);
        r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_V | FLAG_Z | FLAG_C)) | flags);
    } else {
        sub_bcd_16_set_flags(r, N);
    }
}

/** nearly Identical algorithm to subtraction mostly.
 * Compares are the same as SBC with the carry flag assumed to be 1.
 * does not store the result in the accumulator
 * ALSO DOES NOT SET the V flag
 */
GS2_FORCE_INLINE void compare_and_set_flags(Regs &r, uint8_t M, uint8_t N) {
    uint8_t C = 1;
    uint8_t N1 = N ^ 0xFF;
    uint32_t S = M + N1 + C;
    uint8_t S8 = (uint8_t) S;
    uint8_t flags = ((S & 0x0100) ? FLAG_C : 0)
        | ((S8 == 0) ? FLAG_Z : 0)
        | (S8 & FLAG_N);
    r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_Z | FLAG_C)) | flags);
}

GS2_FORCE_INLINE void compare_and_set_flags(Regs &r, word_t M, word_t N) {
    uint8_t C = 1;
    word_t N1 = N ^ 0xFFFF;
    uint32_t S = M + N1 + C;
    word_t S16 = (word_t) S;
    uint8_t flags = ((S & 0x1'0000) ? FLAG_C : 0)
        | ((S16 == 0) ? FLAG_Z : 0)
        | static_cast<uint8_t>((S16 >> 8) & FLAG_N);
    r.p = static_cast<uint8_t>((r.p & ~(FLAG_N | FLAG_Z | FLAG_C)) | flags);
}

/**
 * Good discussion of branch instructions:
 * https://www.masswerk.at/6502/6502_instruction_set.html#BCC
 */
GS2_FORCE_INLINE void branch_if(Regs &r, const BusCtx *bus, uint8_t N, bool condition) {
    uint16_t oaddr = r.pc;
    uint16_t taddr = oaddr + (int8_t) N;

    if (condition) {
        r.pc = r.pc + (int8_t) N;
        // branch taken uses another clock to update the PC
        incr_cycles(r, bus); 
        /* If a branch is taken and the target is on a different page, this adds another CPU cycle (4 in total). */
        if constexpr (!CPUTraits::has_65816_ops || CPUTraits::e_mode) {
            if ((oaddr & 0xFF00) != (taddr & 0xFF00)) {
                incr_cycles(r, bus);
            }
        }
    }
}


/**
 * Loading data for various addressing modes.
 * TODO: on ,X and ,Y we need to add cycle if a page boundary is crossed. (DONE)
 */

/** First, these methods (get_operand_address_*) read the type of operand from the PC,
 *  then read the operand from memory.
 * These are here because some routines read modify write, and we don't need to 
 * replicate that calculation.
 * */

/* there is no get_operand_address_immediate because functions below read the value itself from the PC */

/* These also generate the disassembly output - the operand address and mode */

/* inline zpaddr_t get_operand_address_zeropage_x(ExecCtx *cpu) {
    zpaddr_t zpaddr = read_byte_from_pc(cpu);
    zpaddr_t taddr = zpaddr + cpu->x_lo; // make sure it wraps.
    incr_cycles(r, bus); // ZP,X adds a cycle.
    TRACE(bus->trace_entry.operand = zpaddr; bus->trace_entry.eaddr = taddr; )
    return taddr;
} */

/* inline zpaddr_t get_operand_address_zeropage_y(ExecCtx *cpu) {
    zpaddr_t zpaddr = read_byte_from_pc(cpu);
    zpaddr_t taddr = zpaddr + cpu->y_lo; // make sure it wraps.
    // TODO: if it wraps add another cycle.
    TRACE(bus->trace_entry.operand = zpaddr; bus->trace_entry.eaddr = taddr; )
    return taddr;
} */

GS2_FORCE_INLINE absaddr_t get_operand_address_absolute_indirect(Regs &r, const BusCtx *bus) {
    absaddr_t addr = read_word_from_pc(r, bus);
    absaddr_t taddr = read_word(r, bus, addr);
    TRACE(bus->trace_entry.operand = addr; bus->trace_entry.eaddr = taddr; )
    return taddr;
}

GS2_FORCE_INLINE uint32_t make_pb_addr(const Regs &r, uint16_t addr) {
    if constexpr (CPUTraits::has_65816_ops) {
        return r.pb_24 | addr;
    } else {
        return addr;
    }
}

GS2_FORCE_INLINE absaddr_t get_operand_address_absolute_indirect_x(Regs &r, const BusCtx *bus) {
    uint16_t addr = fetch_pc(r, bus);
    addr |= fetch_pc(r, bus) << 8;

    //absaddr_t addr = read_word_from_pc(r, bus);
/*     printf("addr: %04X\n", addr);
    printf("7e/7000: %02X %02X %02X",
        bus->mmu->read(0x7E7000),
        bus->mmu->read(0x7E7001),
        bus->mmu->read(0x7E7002)); */
    phantom_read_ign(r, bus, _PC(r));

    absaddr_t taddr;
    if constexpr (CPUTraits::has_65816_ops) {
        // '816 pulls this from the Program Bank, not the Data Bank.
        uint16_t base = addr + get_X(r);

        taddr = bus_read(r, bus, make_pb_addr(r, (uint16_t) base));
        taddr |= bus_read(r, bus, make_pb_addr(r, (uint16_t) base) + 1) << 8; 
    } else {
        taddr = read_word(r, bus, (uint16_t)(addr + get_X(r)));  
    }

    TRACE(bus->trace_entry.operand = addr; bus->trace_entry.eaddr = taddr; )
    return taddr;
}

GS2_FORCE_INLINE byte_t address_relative(Regs &r, const BusCtx *bus) {
    //byte_t N = read_byte_from_pc(r, bus);
    byte_t N = fetch_pc(r, bus);
    TRACE(bus->trace_entry.operand = N;)
    return N;
}

GS2_FORCE_INLINE uint16_t address_relative_long(Regs &r, const BusCtx *bus) {
    uint16_t N = fetch_pc(r, bus);
    N |= fetch_pc(r, bus) << 8;

    TRACE(bus->trace_entry.operand = N; bus->trace_entry.f_op_sz = 2;)
    return N;
}


GS2_FORCE_INLINE byte_t logical_shift_right(Regs &r, const BusCtx *bus, byte_t N) {
    bool C = (N & 0x01) != 0;
    N = N >> 1;
    r.set_C(C);
    set_n_z_flags(r, N);
    incr_cycles(r, bus);
    return N;
}

GS2_FORCE_INLINE byte_t arithmetic_shift_left(Regs &r, const BusCtx *bus, byte_t N) {
    bool C = (N & 0x80) != 0;
    N = N << 1;
    r.set_C(C);
    set_n_z_flags(r, N);
    incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
    return N;
}

GS2_FORCE_INLINE byte_t rotate_right(Regs &r, const BusCtx *bus, byte_t N) {
    bool C = (N & 0x01) != 0;
    N = N >> 1;
    N |= (r.get_C() << 7);
    r.set_C(C);
    set_n_z_flags(r, N);
    incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
    return N;
}

GS2_FORCE_INLINE byte_t rotate_left(Regs &r, const BusCtx *bus, byte_t N) {
    bool C = ((N & 0x80) != 0);
    N = N << 1;
    N |= r.get_C();
    r.set_C(C);
    set_n_z_flags(r, N);
    incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
    return N;
}

/** Stack Helpers */
GS2_FORCE_INLINE void push_byte(Regs &r, const BusCtx *bus, byte_t N) {
    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) { // in emulation mode sp_hi forced to 0x01
            uint8_t spl = r.get_sp_lo();
            bus_write(r, bus, (uint16_t)(0x0100 | spl), N);
            r.set_sp_lo((uint8_t)(spl - 1));
        } else { // in any native mode, sp is 16-bit.
            bus_write(r, bus, r.sp, N);
            r.sp = r.sp - 1;
        }
    } else { // any 6502 mode, sp is just 8-bit.
        bus_write(r, bus, (uint16_t)(0x0100 | r.get_sp_lo()), N);
        r.sp = (uint8_t)(r.sp - 1);
    }
    //incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
}

GS2_FORCE_INLINE byte_t pop_byte(Regs &r, const BusCtx *bus) {
    byte_t N;
    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) {
            uint8_t spl = (uint8_t)(r.get_sp_lo() + 1);
            r.set_sp_lo(spl);
            N = bus_read(r, bus, (uint16_t)(0x0100 | spl));
        } else {
            r.sp = (uint16_t)(r.sp + 1);
            N = bus_read(r, bus, r.sp);
        }
    } else {
        r.sp = (uint8_t)(r.sp + 1);
        N = bus_read(r, bus, (uint16_t)(0x0100 | r.get_sp_lo()));
    }
    //incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
    return N;
}

GS2_FORCE_INLINE byte_t pop_byte_nocycle(Regs &r, const BusCtx *bus) {
    r.sp = (uint8_t)(r.sp + 1);
    //incr_cycles(r, bus);
    byte_t N = bus_read(r, bus, (uint16_t)(0x0100 | r.get_sp_lo()));
    TRACE(bus->trace_entry.data = N;)
    return N;
}

GS2_FORCE_INLINE void push_word(Regs &r, const BusCtx *bus, word_t N) {
    // TODO: there are a couple cases (PEA?) where stack can go out of bounds even in emulation mode.
    if constexpr ((CPUTraits::has_65816_ops) && (!CPUTraits::e_mode)) {
        bus_write(r, bus, (uint16_t) r.sp, (N & 0xFF00) >> 8);
        bus_write(r, bus, (uint16_t) (r.sp - 1), N & 0x00FF);
        r.sp = r.sp - 2;
    } else {
        uint8_t spl = r.get_sp_lo();
        bus_write(r, bus, 0x0100 | spl, (N & 0xFF00) >> 8);
        bus_write(r, bus, 0x0100 | (uint8_t) (spl - 1), N & 0x00FF);
        r.set_sp_lo((uint8_t)(spl - 2)); // only change sp_lo
    }
    TRACE(bus->trace_entry.data = N;)
}

GS2_FORCE_INLINE void push_byte_new(Regs &r, const BusCtx *bus, byte_t N) {
    if constexpr (CPUTraits::has_65816_ops) {
        bus_write(r, bus, r.sp, N);
        r.sp = r.sp - 1;
    } else { // any 6502 mode, sp is just 8-bit.
        // compile-time assert failure here.
        static_assert(!CPUTraits::has_65816_ops, "push_byte_new called in 6502 mode");
    }
    //incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
}

GS2_FORCE_INLINE void push_word_new(Regs &r, const BusCtx *bus, word_t N) {
    if constexpr (CPUTraits::has_65816_ops) {
        bus_write(r, bus, r.sp, word_hi(N) );
        r.sp = r.sp - 1;
        bus_write(r, bus, r.sp, word_lo(N));
        r.sp = r.sp - 1;
    } else { // any 6502 mode, sp is just 8-bit.
        // compile-time assert failure here.
        static_assert(!CPUTraits::has_65816_ops, "push_word_new called in 6502 mode");
    }
    //incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
}

GS2_FORCE_INLINE byte_t pop_byte_new(Regs &r, const BusCtx *bus) {
    byte_t N;
    if constexpr (CPUTraits::has_65816_ops) {
        r.sp = (uint16_t)(r.sp + 1);
        N = bus_read(r, bus, r.sp);
    } else {
        static_assert(!CPUTraits::has_65816_ops, "pop_byte_new called in 6502 mode");
    }
    //incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
    return N;
}

GS2_FORCE_INLINE void pop_word_new(Regs &r, const BusCtx *bus, word_t &N) {
    if constexpr (CPUTraits::has_65816_ops) {
        r.sp = (uint16_t) (r.sp + 1);
        N = bus_read(r, bus, r.sp );
        r.sp = (uint16_t) (r.sp + 1);
        N |= bus_read(r, bus, r.sp ) << 8;
    } else { // any 6502 mode, sp is just 8-bit.
        // compile-time assert failure here.
        static_assert(!CPUTraits::has_65816_ops, "pop_word_new called in 6502 mode");
    }
    //incr_cycles(r, bus);
    TRACE(bus->trace_entry.data = N;)
}

GS2_FORCE_INLINE void stack_fix_new(Regs &r) {
    if constexpr (CPUTraits::has_65816_ops) {
        if constexpr (CPUTraits::e_mode) {
            r.force_sp_page1();
        }
    } else {
        // compile-time assert failure here.
        static_assert(!CPUTraits::has_65816_ops, "stack_fix_new called in 6502 mode");
    }
}

/* 22b. Stack s - pld, plb, plp, pla, plx, ply */
template<typename T>
GS2_FORCE_INLINE void stack_pull(Regs &r, const BusCtx *bus, T &reg) {
    phantom_read_ign(r, bus, make_pc_long(r, r.pc));
    phantom_read_ign(r, bus, make_pc_long(r, r.pc));

    if constexpr (sizeof(T) == 1) {
        reg = pop_byte(r, bus);
    } else if constexpr (sizeof(T) == 2) {
        reg = pop_word(r, bus);
    }
}


/* 22c. Stack s - pha, phb, php, pdh, phk, phx, phy */
template<typename T>
GS2_FORCE_INLINE void stack_push(Regs &r, const BusCtx *bus, T reg) {
    phantom_read_ign(r, bus, make_pc_long(r, r.pc));
    if constexpr (sizeof(T) == 1) {
        push_byte(r, bus, reg);
    } else if constexpr (sizeof(T) == 2) {
        push_word(r, bus, reg);
    }
}

/* 22h. Stack s - rts */
#if 0
inline void stack_rts(Regs &r, const BusCtx *bus) {
    phantom_read_ign(r, bus, make_pc_long(r, r.pc));
    phantom_read_ign(r, bus, make_pc_long(r, r.pc));

    pop_word_new(r, bus, r.pc);
    stack_fix_new(r);
}
#endif

/* 22i. Stack s - rtl */

GS2_FORCE_INLINE void stack_rtl(Regs &r, const BusCtx *bus) {
    pop_word_new(r, bus, r.pc);
    r.set_pb(pop_byte_new(r, bus));
    stack_fix_new(r);
/*     stack_pull(r, bus, r.pc);
    stack_pull(r, bus, r.pb); */
}

/* 22j. Stack s - brk, cop */
GS2_FORCE_INLINE void brk_cop(Regs &r, const BusCtx *bus, uint16_t vector) {
    uint8_t sign = fetch_pc(r, bus); // ignore this, we don't need it.

    if constexpr ((CPUTraits::has_65816_ops)) {
        if constexpr (!CPUTraits::e_mode) push_byte(r, bus, r.get_pb());
        
        push_word(r, bus, r.pc); // pc of BRK signature byte
        
        // break flag and Unused bit set to 1 only in emu
        if constexpr (CPUTraits::e_mode) push_byte(r, bus, r.p | FLAG_B | FLAG_UNUSED);
        else push_byte(r, bus, r.p); 
        
        const bool old_i = r.get_I();
        r.p = static_cast<uint8_t>((r.p | FLAG_I) & ~FLAG_D); // interrupt disable = 1, decimal = 0
        note_i_edge(r, bus, old_i);
        r.pc = read_word_bank0(r, bus, vector);
        r.pb_24 = 0;
    } else {
        push_word(r, bus, r.pc); // pc of BRK signature byte
        push_byte(r, bus, r.p | FLAG_B | FLAG_UNUSED); // break flag and Unused bit set to 1.
        const bool old_i = r.get_I();
        r.set_I(true); // interrupt disable flag set to 1.
        note_i_edge(r, bus, old_i);
        if constexpr (CPUTraits::has_65c02_ops) {
            r.set_D(false); // turn off decimal mode on brk and interrupts
        }
        r.pc = read_word_bank0(r, bus, vector);
    }
    TRACE(bus->trace_entry.operand = sign ; bus->trace_entry.f_op_sz = 1; )
    //cpu->EFFI = cpu->I;
}

/* older stack routines */

GS2_FORCE_INLINE absaddr_t pop_word(Regs &r, const BusCtx *bus) {
    uint8_t w_l = pop_byte(r, bus);
    uint8_t w_h = pop_byte(r, bus);
    absaddr_t N = (w_h << 8) | w_l;

    TRACE(bus->trace_entry.data = N;)
    return N;
}

/** --------------------------------- */

GS2_FORCE_INLINE void move_memory(Regs &r, const BusCtx *bus) {
    uint8_t DBA = fetch_pc(r, bus); // cycle 2
    uint8_t SBA = fetch_pc(r, bus); // cycle 3

    r.set_db(SBA);
    uint8_t N = bus_read(r, bus, (r.db_24 | get_X(r))); // cycle 4
    r.set_db(DBA);
    bus_write(r, bus, (r.db_24 | get_Y(r)), N); // cycle 5

    // MVN/MVP hold the destination on the bus. Both trailing reads are
    // visible to I/O (including the IIgs Sound GLU read pipeline).
    phantom_read(r, bus, (r.db_24 | get_Y(r))); // cycle 6
    phantom_read(r, bus, (r.db_24 | get_Y(r))); // cycle 7
    if (r.c--) { // uses full accumulator
        r.pc = r.pc - 3;
    };
    // TODO: put the address written into the trace eaddr. Eventually we need both.
    TRACE(bus->trace_entry.operand = (DBA << 8) | SBA; bus->trace_entry.f_op_sz = 2; bus->trace_entry.eaddr = (r.db_24 | get_Y(r));)
}

GS2_NOINLINE
static void invalid_opcode_slow(uint16_t pc_minus_1, opcode_t opcode) {
    fprintf(stdout, "Unknown opcode: %04X: 0x%02X", pc_minus_1, ((unsigned int)opcode) & 0xFF);
}

GS2_FORCE_INLINE void invalid_opcode(const Regs &r, opcode_t opcode) {
    invalid_opcode_slow(static_cast<uint16_t>(r.pc - 1), opcode);
    //cpu->halt = HLT_INSTRUCTION;
}

GS2_FORCE_INLINE void invalid_nop(Regs &r, const BusCtx *bus, int bytes, int cycles) {
    r.pc += (bytes-1); // we already fetched the opcode, so just count bytes excl. that.
    for (uint16_t i = 0; i < cycles-1; i++) {
        incr_cycles(r, bus);
    }
    /* r.cycles += (cycles-1); */
    TRACE(bus->trace_entry.data = 0;)
}

public:
int run(cpu_state *ext_cpu, NClock *clock, int max_insns, BatchExit *exit_reason) {
    BatchExit reason = BatchExit::Limit;
    ext_cpu->batch_exit = &reason;
    Regs r(ext_cpu, clock);
    const BusCtx bus_ctx(ext_cpu, clock, &reason);
    const BusCtx *bus = &bus_ctx;
    system_trace_entry_t *tb = &ext_cpu->trace_entry;
    int rem = max_insns;

    while (rem > 0) {
    if (bus->state->clock_stopped) { // clock stopped.
        incr_cycles(r, bus);
        rem--;
        reason = BatchExit::Stopped;
        break;
    }

    if (bus->state->reset_asserted) {
        incr_cycles(r, bus);
        rem--;
        reason = BatchExit::Stopped;
        break;
    }
    TRACE(
    // Clear access flags every insn so DATA/IO breakpoints see a fresh f_write.
    tb->flags = 0;
    if (bus->state->trace) {
        tb->cycle = clock_get_cycles(bus->clk, r.fast_cycles_rem);
        tb->pc = r.pc;
        tb->a = r.c;
        tb->x = r.x;
        tb->y = r.y;
        tb->sp = r.sp;
        tb->d = r.d;
        tb->p = r.p;
        tb->db = r.get_db();
        tb->pb = r.get_pb();
        tb->eaddr = 0;
        tb->unused = 0;
    }
    )

    // handle reset more like an interrupt.
    if (bus->state->_reset_pending) {
        bus->state->_reset_pending = false;

        incr_cycles(r, bus); // read fake BRK
        incr_cycles(r, bus); // read fake BRK signature

        bus_read(r, bus, r.sp);
        r.set_sp_lo((uint8_t)(r.get_sp_lo() - 1));
        bus_read(r, bus, r.sp);
        r.set_sp_lo((uint8_t)(r.get_sp_lo() - 1));
        bus_read(r, bus, r.sp);
        r.set_sp_lo((uint8_t)(r.get_sp_lo() - 1));

        // pull vector - cycles 6-7
        r.pc = read_word_bank0(r, bus, RESET_VECTOR);
        rem--;
        if (reason != BatchExit::Limit) break;
        continue;
    }

    // T2: the handler runs when the penultimate cycle sampled I clear and the line high.
    // irq_active means a stamp may still disagree with the live level. While it is
    // clear, both stamps are already older than the penultimate, so the live levels apply.
    bool take_irq = false;
    if (__builtin_expect(bus->state->irq_active, 0)) {
        const uint64_t end = bus->clk->get_cycles_with_rem(r.fast_cycles_rem);
        if (end >= 2) {
            const bool irq_pen = (bus->state->irq_change_cycle < end - 1) ? bus->state->irq_asserted : !bus->state->irq_asserted;
            const bool i_pen = (bus->state->i_change_cycle < end - 1) ? r.get_I() : !r.get_I();
            take_irq = !i_pen && irq_pen;
            if (bus->state->irq_change_cycle < end - 1 && bus->state->i_change_cycle < end - 1)
                bus->state->irq_active = false;
        }
    } else if (__builtin_expect((r.p & FLAG_I) == 0, 0) && bus->state->irq_asserted) {
        take_irq = true;
    }
    if (take_irq) {
        if constexpr ((CPUTraits::has_65816_ops)) {
            // Discarded opcode fetch: native IRQ is 8 cycles (incl. push PB),
            // e-mode is 7. Without this, both are one cycle short.
            phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            if constexpr (!CPUTraits::e_mode) push_byte(r, bus, r.get_pb());
            push_word(r, bus, r.pc); // push current PC
            
            // only set UNUSED FLAG IN EMULATION MODE.
            //assert((r.p & FLAG_B) == 0);
            if constexpr (CPUTraits::e_mode) push_byte(r, bus, (r.p & ~FLAG_B) | FLAG_UNUSED); // break flag and Unused bit set to 1.
            else push_byte(r, bus, r.p);

            const bool old_i = r.get_I();
            r.p = static_cast<uint8_t>((r.p | FLAG_I) & ~FLAG_D); // interrupt disable = 1, decimal = 0
            note_i_edge(r, bus, old_i);
            if constexpr (!CPUTraits::e_mode) r.pc = read_word_bank0(r, bus, N_IRQ_VECTOR);
            else r.pc = read_word_bank0(r, bus, IRQ_VECTOR);
            r.pb_24 = 0;
            incr_cycles(r, bus);
        } else {
            // 6502 IRQ is 7 cycles. push_word (2) + push_byte (1) + vector (2)
            // + trailing incr (1) = 6; add discarded opcode fetch for the 7th.
            // (Mad Effect INT_ROUT1 T1C jitter pad depends on this full count.)
            phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            push_word(r, bus, r.pc); // push current PC
            push_byte(r, bus, (r.p & ~FLAG_B) | FLAG_UNUSED); // break flag = 0, Unused bit set to 1.
            const bool old_i = r.get_I();
            r.set_I(true); // interrupt disable flag set to 1.
            note_i_edge(r, bus, old_i);
            if constexpr (CPUTraits::has_65c02_ops) {
                r.set_D(false); // turn off decimal mode on brk and interrupts
            }
            r.pc = read_word_bank0(r, bus, IRQ_VECTOR);
            incr_cycles(r, bus);
        }
        
        bus->state->rdy = false;
        //cpu->EFFI = cpu->I;

        TRACE ( tb->eaddr = r.pc; tb->f_irq = 1;);
        TRACE(if (bus->state->trace) bus->state->trace_buffer->add_entry(bus->trace_entry);)
        rem--;
        if (reason != BatchExit::Limit) break;
        continue;
    }

    if (bus->state->rdy) { // RDY test occurs after IRQ.
        if (bus->state->irq_asserted) {
            bus->state->rdy = false;
        } else {
            incr_cycles(r, bus);
            rem--;
            reason = BatchExit::Stopped;
            break;
        }
    }

    // we're into the next instruction, so catch this up now.
    //cpu->EFFI = cpu->I;
    
    /* if (cpu->skip_next_irq_check > 0) {
        cpu->skip_next_irq_check--;
    } */

    //opcode_t opcode = read_byte_from_pc(cpu);
    opcode_t opcode = fetch_pc(r, bus);
    TRACE(tb->opcode = opcode;)

    switch (opcode) {

        /* ADC --------------------------------- */
        case OP_ADC_IMM: /* ADC Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                add_and_set_flags(r, N);
            }
            break;

        case OP_ADC_ZP: /* ADC ZP */
            {
                alu_t N;
                read_direct(r, bus, N);
                add_and_set_flags(r, N);
            }
            break;

        case OP_ADC_ZP_X: /* ADC ZP, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                add_and_set_flags(r, N);
            }
            break;

        case OP_ADC_IND: /* ADC (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                add_and_set_flags(r, N);
                /* absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                add_and_set_flags(r, read_byte(cpu,addr)); */
            } else invalid_opcode(r, opcode);
            break;

        case OP_ADC_ABS: /* ADC Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                add_and_set_flags(r, N);
            }
            break;

        case OP_ADC_ABS_X: /* ADC Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                add_and_set_flags(r, N);
            }
            break;

        case OP_ADC_ABS_Y: /* ADC Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                add_and_set_flags(r, N);
            }
            break;

        case OP_ADC_IND_X: /* ADC (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                add_and_set_flags(r, N);
                /* byte_t N = get_operand_zeropage_indirect_x(cpu);
                add_and_set_flags(r, N); */
            }
            break;

        case OP_ADC_IND_Y: /* ADC (Indirect), Y */
            {
#if 1
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                add_and_set_flags(r, N);
#else
                byte_t N = get_operand_zeropage_indirect_y(cpu);
                add_and_set_flags(r, N);
#endif
            }
            break;

    /* AND --------------------------------- */

        case OP_AND_IMM: /* AND Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_AND_ZP: /* AND Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_AND_IND: /* AND (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));

            } else invalid_opcode(r, opcode);
            break;

        case OP_AND_ZP_X: /* AND Zero Page, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_AND_ABS: /* AND Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;
        
        case OP_AND_ABS_X: /* AND Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_AND_ABS_Y: /* AND Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_AND_IND_X: /* AND (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_AND_IND_Y: /* AND (Indirect), Y */
            {
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

    /* ASL --------------------------------- */

        case OP_ASL_ACC: /* ASL Accumulator */
            {
                rmw_acc<alu_t>(r, bus, ArithmeticShiftLeftOp());
            }
            break;

        case OP_ASL_ZP: /* ASL Zero Page */
            {
                rmw_direct<alu_t>(r, bus, ArithmeticShiftLeftOp());
            }
            break;

        case OP_ASL_ZP_X: /* ASL Zero Page, X */
            {
                rmw_direct_x<alu_t>(r, bus, ArithmeticShiftLeftOp());
                /* zpaddr_t zpaddr = get_operand_address_zeropage_x(cpu);
                arithmetic_shift_left_addr(cpu, zpaddr); */
            }
            break;

        case OP_ASL_ABS: /* ASL Absolute */
            {
                rmw_abs<alu_t>(r, bus, ArithmeticShiftLeftOp());
            }
            break;
            
        case OP_ASL_ABS_X: /* ASL Absolute, X */
            {
                rmw_abs_x<alu_t>(r, bus, ArithmeticShiftLeftOp());
            }
            break;

        /* Long Mode Stuff --------------------------------- */
        case OP_ORA_ABSL: /* ORA Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_ORA_ABSL_X: /* ORA Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_AND_ABSL: /* AND Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_AND_ABSL_X: /* AND Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_EOR_ABSL: /* EOR Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_EOR_ABSL_X: /* EOR Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_ADC_ABSL: /* ADD Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                add_and_set_flags(r, N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;
            
        case OP_ADC_ABSL_X: /* ADC Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                add_and_set_flags(r, N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_STA_ABSL: /* STA Long */
            if constexpr (CPUTraits::has_65816_ops) {
                write_long(r, bus, get_A(r));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_STA_ABSL_X: /* STA Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                write_long_x(r, bus, get_A(r), get_X(r));
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_LDA_ABSL: /* LDA Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_LDA_ABSL_X: /* LDA Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_CMP_ABSL: /* CMP Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_CMP_ABSL_X: /* CMP Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                compare_and_set_flags(r, get_A(r), N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_SBC_ABSL: /* SBC Long */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long(r, bus, N);
                subtract_and_set_flags(r, N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        case OP_SBC_ABSL_X: /* SBC Long, X */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_long_x(r, bus, N, get_X(r));
                subtract_and_set_flags(r, N);
            } else {
                invalid_nop(r, bus, 1, 1);
            }
            break;

        /* BCS / BCC */

        case OP_BCC_REL: /* BCC Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, r.get_C() == 0);
            }
            break;

        case OP_BCS_REL: /* BCS Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, r.get_C() != 0);
            }
            break;

        case OP_BEQ_REL: /* BEQ Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, r.get_Z());
            }
            break;

        case OP_BNE_REL: /* BNE Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, !r.get_Z());
            }
            break;

        case OP_BMI_REL: /* BMI Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, r.get_N());
            }
            break;

        case OP_BPL_REL: /* BPL Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, !r.get_N());
            }
            break;

        case OP_BRA_REL: /* BRA Relative */
            if constexpr (CPUTraits::has_65c02_ops) {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, true);
            }
            break;

        case OP_BVC_REL: /* BVC Relative */
            {
                uint8_t N = address_relative(r, bus);
                branch_if(r, bus, N, !r.get_V());
            }
            break;

        case OP_BVS_REL: /* BVS Relative */
            {
                byte_t N = address_relative(r, bus);
                branch_if(r, bus, N, r.get_V());
            }
            break;

    /* CMP --------------------------------- */
        case OP_CMP_IMM: /* CMP Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            }
            break;

        case OP_CMP_IND: /* CMP (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
                /* absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                compare_and_set_flags(r, r.a_lo, read_byte(cpu,addr)); */
            } else invalid_opcode(r, opcode);
            break;

        case OP_CMP_ZP: /* CMP Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            }
            break;

        case OP_CMP_ZP_X: /* CMP Zero Page, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                compare_and_set_flags(r, get_A(r), N);
            }
            break;

        case OP_CMP_ABS: /* CMP Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            }
            break;

        case OP_CMP_ABS_X: /* CMP Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                compare_and_set_flags(r, get_A(r), N);
            }
            break;

        case OP_CMP_ABS_Y: /* CMP Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                compare_and_set_flags(r, get_A(r), N);
            }
            break;

        case OP_CMP_IND_X: /* CMP (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                compare_and_set_flags(r, get_A(r), N);
                /* byte_t N = get_operand_zeropage_indirect_x(cpu);
                compare_and_set_flags(r, r.a_lo, N);*/
            }
            break;

        case OP_CMP_IND_Y: /* CMP (Indirect), Y */
            {
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                compare_and_set_flags(r, get_A(r), N);
                /* byte_t N = get_operand_zeropage_indirect_y(cpu);
                compare_and_set_flags(r, r.a_lo, N); */
            }
            break;

    /* CPX --------------------------------- */
        case OP_CPX_IMM: /* CPX Immediate */
            {
                index_t N;
                read_imm(r, bus, N);
                compare_and_set_flags(r, get_X(r), N);
            }
            break;

        case OP_CPX_ZP: /* CPX Zero Page */
            {
                index_t N;
                read_direct(r, bus, N);
                compare_and_set_flags(r, get_X(r), N);
            }
            break;

        case OP_CPX_ABS: /* CPX Absolute */
            {
                index_t N;
                read_abs(r, bus, N);
                compare_and_set_flags(r, get_X(r), N);
            }
            break;

    /* CPY --------------------------------- */
        case OP_CPY_IMM: /* CPY Immediate */
            {
                index_t N;
                read_imm(r, bus, N);
                compare_and_set_flags(r, get_Y(r), N);
            }
            break;

        case OP_CPY_ZP: /* CPY Zero Page */
            {
                index_t N;
                read_direct(r, bus, N);
                compare_and_set_flags(r, get_Y(r), N);
            }
            break;

        case OP_CPY_ABS: /* CPY Absolute */
            {
                index_t N;
                read_abs(r, bus, N);
                compare_and_set_flags(r, get_Y(r), N);
            }
            break;

    /* DEC --------------------------------- */
        case OP_DEC_ZP: /* DEC Zero Page */
            {
                rmw_direct<alu_t>(r, bus, DecrementOp());
            }
            break;

        case OP_DEC_ZP_X: /* DEC Zero Page, X */
            {
                rmw_direct_x<alu_t>(r, bus, DecrementOp());
                /* zpaddr_t zpaddr = get_operand_address_zeropage_x(cpu);
                dec_operand(cpu, zpaddr); */
            }
            break;

        case OP_DEC_ABS: /* DEC Absolute */
            {
                rmw_abs<alu_t>(r, bus, DecrementOp());
            }
            break;

        case OP_DEC_ABS_X: /* DEC Absolute, X */
            {
                rmw_abs_x<alu_t>(r, bus, DecrementOp());
            }
            break;

    /* DE(xy) --------------------------------- */
        case OP_DEX_IMP: /* DEX Implied */
            {
                index_t v = static_cast<index_t>(get_X(r) - 1);
                set_X(r, v);
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            }
            break;

        case OP_DEY_IMP: /* DEY Implied */
            {
                index_t v = static_cast<index_t>(get_Y(r) - 1);
                set_Y(r, v);
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            }
            break;


    /* EOR --------------------------------- */

        case OP_EOR_IMM: /* EOR Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_EOR_IND: /* EOR (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
                /* absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                r.a_lo ^= read_byte(cpu,addr);
                set_n_z_flags(r, r.a_lo); */
            } else invalid_opcode(r, opcode);
            break;

        case OP_EOR_ZP: /* EOR Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_EOR_ZP_X: /* EOR Zero Page, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_EOR_ABS: /* EOR Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;
        
        case OP_EOR_ABS_X: /* EOR Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_EOR_ABS_Y: /* EOR Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_EOR_IND_X: /* EOR (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
                /* byte_t N = get_operand_zeropage_indirect_x(cpu);
                r.a_lo ^= N;
                set_n_z_flags(r, r.a_lo);*/
            }
            break;

        case OP_EOR_IND_Y: /* EOR (Indirect), Y */
            {
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
                /* byte_t N = get_operand_zeropage_indirect_y(cpu);
                r.a_lo ^= N;
                set_n_z_flags(r, r.a_lo); */
            }
            break;


        /* INC A / INA & DEC A / DEA --------------------------------- */
        case OP_INA_ACC: /* INA Accumulator */
            if constexpr (CPUTraits::has_65c02_ops) {
                rmw_acc<alu_t>(r, bus, IncrementOp());
            } else invalid_opcode(r, opcode);
            break;

        case OP_DEA_ACC: /* DEA Accumulator */
            if constexpr (CPUTraits::has_65c02_ops) {
                rmw_acc<alu_t>(r, bus, DecrementOp());
            } else invalid_opcode(r, opcode);
            break;

    /* INC --------------------------------- */
        case OP_INC_ZP: /* INC Zero Page */
            {
                rmw_direct<alu_t>(r, bus, IncrementOp());
            }
            break;

        case OP_INC_ZP_X: /* INC Zero Page, X */
            {
                rmw_direct_x<alu_t>(r, bus, IncrementOp());
                /* zpaddr_t zpaddr = get_operand_address_zeropage_x(cpu);
                inc_operand(cpu, zpaddr); */
            }
            break;

        case OP_INC_ABS: /* INC Absolute */
            {
                rmw_abs<alu_t>(r, bus, IncrementOp());
            }
            break;

        case OP_INC_ABS_X: /* INC Absolute, X */
            {
                rmw_abs_x<alu_t>(r, bus, IncrementOp());
            }
            break;

    /* IN(xy) --------------------------------- */

        case OP_INX_IMP: /* INX Implied */
            {
                index_t v = static_cast<index_t>(get_X(r) + 1);
                set_X(r, v);
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            }
            break;

        case OP_INY_IMP: /* INY Implied */
            {
                index_t v = static_cast<index_t>(get_Y(r) + 1);
                set_Y(r, v);
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            }
            break;

    /* LDA --------------------------------- */

        case OP_LDA_IMM: /* LDA Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDA_ZP: /* LDA Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDA_ZP_X: /* LDA Zero Page, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDA_ABS: /* LDA Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;
        
        case OP_LDA_ABS_X: /* LDA Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDA_ABS_Y: /* LDA Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDA_IND: /* LDA (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else invalid_opcode(r, opcode);
            break;

        case OP_LDA_IND_X: /* LDA (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDA_IND_Y: /* LDA (Indirect), Y */
            {
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            }
            break;

        /* LDX --------------------------------- */

        case OP_LDX_IMM: /* LDX Immediate */
            {
                index_t N;
                read_imm(r, bus, N);
                set_X(r, N);
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDX_ZP: /* LDX Zero Page */
            {
                index_t N;
                read_direct(r, bus, N);
                set_X(r, N);
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDX_ZP_Y: /* LDX Zero Page, Y */
            {
                index_t N;
                read_direct_x(r, bus, N, get_Y(r));
                set_X(r, N);
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDX_ABS: /* LDX Absolute */
            {
                index_t N;
                read_abs(r, bus, N);
                set_X(r, N);
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDX_ABS_Y: /* LDX Absolute, Y */
            {
                index_t N;
                read_abs_x(r, bus, N, get_Y(r));
                set_X(r, N);
                set_n_z_flags(r, N);
            }
            break;

        /* LDY --------------------------------- */

        case OP_LDY_IMM: /* LDY Immediate */
            {
                index_t N;
                read_imm(r, bus, N);
                set_Y(r, N);
                set_n_z_flags(r, N);
            }
            break;
        
        case OP_LDY_ZP: /* LDY Zero Page */
            {
                index_t N;
                read_direct(r, bus, N);
                set_Y(r, N);
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDY_ZP_X: /* LDY Zero Page, X */
            {
                index_t N;
                read_direct_x(r, bus, N, get_X(r));
                set_Y(r, N);
                set_n_z_flags(r, N);
            }
            break;

        case OP_LDY_ABS: /* LDY Absolute */
            {
                index_t N;
                read_abs(r, bus, N);
                set_Y(r, N);
                set_n_z_flags(r, N);            }
            break;

        case OP_LDY_ABS_X: /* LDY Absolute, X */
            {
                index_t N;
                read_abs_x(r, bus, N, get_X(r));
                set_Y(r, N);
                set_n_z_flags(r, N);            }
            break;

    /* LSR  --------------------------------- */

        case OP_LSR_ACC: /* LSR Accumulator */
            {
                rmw_acc<alu_t>(r, bus, LogicalShiftRightOp());
            }
            break;

        case OP_LSR_ZP: /* LSR Zero Page */
            {
                rmw_direct<alu_t>(r, bus, LogicalShiftRightOp());
            }
            break;

        case OP_LSR_ZP_X: /* LSR Zero Page, X */
            {
                rmw_direct_x<alu_t>(r, bus, LogicalShiftRightOp());
                /* absaddr_t addr = get_operand_address_zeropage_x(cpu);
                logical_shift_right_addr(cpu, addr); */
            }
            break;

        case OP_LSR_ABS: /* LSR Absolute */
            {
                rmw_abs<alu_t>(r, bus, LogicalShiftRightOp());
            }
            break;

        case OP_LSR_ABS_X: /* LSR Absolute, X */
            {
                rmw_abs_x<alu_t>(r, bus, LogicalShiftRightOp());
            }
            break;


    /* ORA --------------------------------- */

        case OP_ORA_IMM: /* ORA Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_ORA_IND: /* ORA (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
                /* absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                r.a_lo |= read_byte(cpu,addr);
                set_n_z_flags(r, r.a_lo);*/
            } else invalid_opcode(r, opcode);
            break;

        case OP_ORA_ZP: /* AND Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_ORA_ZP_X: /* AND Zero Page, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_ORA_ABS: /* AND Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;
        
        case OP_ORA_ABS_X: /* AND Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_ORA_ABS_Y: /* AND Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            }
            break;

        case OP_ORA_IND_X: /* AND (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
                /* byte_t N = get_operand_zeropage_indirect_x(cpu);
                r.a_lo |= N;
                set_n_z_flags(r, r.a_lo);*/
            }
            break;

        case OP_ORA_IND_Y: /* AND (Indirect), Y */
            {
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
                /* byte_t N = get_operand_zeropage_indirect_y(cpu);
                r.a_lo |= N;
                set_n_z_flags(r, r.a_lo); */
            }
            break;

    /* Stack operations --------------------------------- */

        case OP_PHA_IMP: /* PHA Implied */
            {
                stack_push(r, bus, get_A(r));
                /* push_byte(r, bus, r.a_lo); */
            }
            break;

        case OP_PHP_IMP: /* PHP Implied */
            {
                if constexpr (CPUTraits::has_65816_ops && !CPUTraits::e_mode) {
                    stack_push(r, bus, r.p);
                } else {
                    uint8_t temp_p = (r.p | (FLAG_B | FLAG_UNUSED)); // break flag and Unused bit set to 1.
                    stack_push(r, bus, temp_p);
                }
            }
            break;

        case OP_PHX_IMP: /* PHX Implied */
            if constexpr (CPUTraits::has_65c02_ops) {
                stack_push(r, bus, get_X(r));
                //push_byte(r, bus, cpu->x_lo);
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        case OP_PHY_IMP: /* PHY Implied */
            if constexpr (CPUTraits::has_65c02_ops) {
                stack_push(r, bus, get_Y(r));
                //push_byte(r, bus, cpu->y_lo);
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        case OP_PLP_IMP: /* PLP Implied */
            {
                const bool old_i = r.get_I();
                if constexpr (CPUTraits::has_65816_ops && !CPUTraits::e_mode) {
                    stack_pull(r, bus, r.p);
                    // TODO: perform x mode switch check here.
                    if (r.get_X_flag()) {
                        r.clear_xy_hi();
                    }
                    if (mode_mismatch(r)) {
                        reason = BatchExit::ModeChange;
                    }
                } else if constexpr (CPUTraits::has_65816_ops && CPUTraits::e_mode) {
                    // when e flag=1, m/x are forced to 1, so after plp, both flags will still be 1 no matter what is pulled from stack.
                    stack_pull(r, bus, r.p);
                    r.p |= (FLAG_M_BIT | FLAG_X_BIT);
                    // XY should be $00nn here already if E=1
                } else {
                    stack_pull(r, bus, r.p);
                    r.p &= ~FLAG_B; // break flag is cleared.
                }
                note_i_edge(r, bus, old_i);
            }
            break;

        case OP_PLA_IMP: /* PLA Implied */
            {
                alu_t N;
                stack_pull(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
                /* r.a_lo = pop_byte(r, bus);
                set_n_z_flags(r, r.a_lo);
                incr_cycles(r, bus); */
            }
            break;

        case OP_PLX_IMP: /* PLX Implied */  
            if constexpr (CPUTraits::has_65c02_ops) {
                index_t N;
                stack_pull(r, bus, N);
                set_X(r, N);
                set_n_z_flags(r, N);
                /* cpu->x_lo = pop_byte(r, bus);
                set_n_z_flags(r, cpu->x_lo);
                incr_cycles(r, bus); */
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        case OP_PLY_IMP: /* PLY Implied */
            if constexpr (CPUTraits::has_65c02_ops) {
                index_t N;
                stack_pull(r, bus, N);
                set_Y(r, N);
                set_n_z_flags(r, N);
                /* cpu->y_lo = pop_byte(r, bus);
                set_n_z_flags(r, cpu->y_lo);
                incr_cycles(r, bus); */
            } else {
                invalid_opcode(r, opcode);
            }
            break;

    /* ROL --------------------------------- */

        case OP_ROL_ACC: /* ROL Accumulator */
            {
                rmw_acc<alu_t>(r, bus, RotateLeftOp());
            }
            break;

        case OP_ROL_ZP: /* ROL Zero Page */
            {
                rmw_direct<alu_t>(r, bus, RotateLeftOp());
            }
            break;

        case OP_ROL_ZP_X: /* ROL Zero Page, X */
            {
                rmw_direct_x<alu_t>(r, bus, RotateLeftOp());
                /* absaddr_t addr = get_operand_address_zeropage_x(cpu);
                rotate_left_addr(cpu, addr); */
            }
            break;

        case OP_ROL_ABS: /* ROL Absolute */
            {
                rmw_abs<alu_t>(r, bus, RotateLeftOp());
            }
            break;

        case OP_ROL_ABS_X: /* ROL Absolute, X */
            {
                rmw_abs_x<alu_t>(r, bus, RotateLeftOp());
            }
            break;

    /* ROR --------------------------------- */
        case OP_ROR_ACC: /* ROR Accumulator */
            {
                rmw_acc<alu_t>(r, bus, RotateRightOp());
            }
            break;

        case OP_ROR_ZP: /* ROR Zero Page */
            {
                rmw_direct<alu_t>(r, bus, RotateRightOp());
            }
            break;

        case OP_ROR_ZP_X: /* ROR Zero Page, X */
            {
                rmw_direct_x<alu_t>(r, bus, RotateRightOp());
                /* absaddr_t addr = get_operand_address_zeropage_x(cpu);
                rotate_right_addr(cpu, addr); */
            }
            break;

        case OP_ROR_ABS: /* ROR Absolute */
            {
                rmw_abs<alu_t>(r, bus, RotateRightOp());
            }
            break;

        case OP_ROR_ABS_X: /* ROR Absolute, X */
            {
                rmw_abs_x<alu_t>(r, bus, RotateRightOp());
            }
            break;

        /* SBC --------------------------------- */
        case OP_SBC_IMM: /* SBC Immediate */
            {
                alu_t N;
                read_imm(r, bus, N);
                subtract_and_set_flags(r, N);
            }
            break;

        case OP_SBC_IND: /* SBC (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_indirect(r, bus, N);
                subtract_and_set_flags(r, N);
                /* absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                subtract_and_set_flags(r, read_byte(cpu,addr));*/
            } else invalid_opcode(r, opcode);
            break;

        case OP_SBC_ZP: /* SBC Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                subtract_and_set_flags(r, N);
            }
            break;

        case OP_SBC_ZP_X: /* SBC Zero Page, X */
            {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                subtract_and_set_flags(r, N);
            }
            break;

        case OP_SBC_ABS: /* SBC Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                subtract_and_set_flags(r, N);
            }
            break;

        case OP_SBC_ABS_X: /* SBC Absolute, X */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                subtract_and_set_flags(r, N);
            }
            break;

        case OP_SBC_ABS_Y: /* SBC Absolute, Y */
            {
                alu_t N;
                read_abs_x(r, bus, N, get_Y(r));
                subtract_and_set_flags(r, N);
            }
            break;

        case OP_SBC_IND_X: /* SBC (Indirect, X) */
            {
                alu_t N;
                read_direct_x_ind(r, bus, N, get_X(r));
                subtract_and_set_flags(r, N);
                /* byte_t N = get_operand_zeropage_indirect_x(cpu);
                subtract_and_set_flags(r, N);*/
            }
            break;

        case OP_SBC_IND_Y: /* SBC (Indirect), Y */
            {
                alu_t N;
                read_direct_ind_x(r, bus, N, get_Y(r));
                subtract_and_set_flags(r, N);
                /* byte_t N = get_operand_zeropage_indirect_y(cpu);
                subtract_and_set_flags(r, N); */
            }
            break;

        /* STA --------------------------------- */
        case OP_STA_IND: /* STA (Indirect) */
            if constexpr (CPUTraits::has_65c02_ops) {
                write_direct_indirect(r, bus, get_A(r));
                /* absaddr_t addr = get_operand_address_zeropage_indirect(cpu);
                write_byte(cpu,addr, r.a_lo); */
                // TODO: one clock too many (get_operand.. burns 4)
            } else invalid_opcode(r, opcode);
            break;

        case OP_STA_ZP: /* STA Zero Page */
            {
                write_direct(r, bus, get_A(r));
            }
            break;

        case OP_STA_ZP_X: /* STA Zero Page, X */
            {
                write_direct_x(r, bus, get_A(r), get_X(r));
            }
            break;

        case OP_STA_ABS: /* STA Absolute */
            {
                write_abs(r, bus, get_A(r));
            }
            break;

        case OP_STA_ABS_X: /* STA Absolute, X */
            {
                write_abs_x(r, bus, get_A(r), get_X(r));
            }
            break;

        case OP_STA_ABS_Y: /* STA Absolute, Y */
            {
                write_abs_x(r, bus, get_A(r), get_Y(r));
            }
            break;

        case OP_STA_IND_X: /* STA (Indirect, X) */
            {
                write_direct_x_ind(r, bus, get_A(r), get_X(r));
                /* store_operand_zeropage_indirect_x(cpu, r.a_lo); */
            }
            break;

        case OP_STA_IND_Y: /* STA (Indirect), Y */
            {
                write_direct_ind_x(r, bus, get_A(r), get_Y(r));
                /* store_operand_zeropage_indirect_y(cpu, r.a_lo); */
            }
            break;
        
        /* STX --------------------------------- */
        case OP_STX_ZP: /* STX Zero Page */
            {
                write_direct(r, bus, get_X(r));
            }
            break;

        case OP_STX_ZP_Y: /* STX Zero Page, Y */
            {
                write_direct_x(r, bus, get_X(r), get_Y(r));
            }
            break;

        case OP_STX_ABS: /* STX Absolute */
            {
                write_abs(r, bus, get_X(r));
            }
            break;

    /* STY --------------------------------- */
        case OP_STY_ZP: /* STY Zero Page */
            {
                write_direct(r, bus, get_Y(r));
            }
            break;

        case OP_STY_ZP_X: /* STY Zero Page, X */
            {
                write_direct_x(r, bus, get_Y(r), get_X(r));
            }
            break;
        
        case OP_STY_ABS: /* STY Absolute */
            {
                write_abs(r, bus, get_Y(r));
            }
            break;

        /* STZ --------------------------------- */
        case OP_STZ_ZP: /* STZ Zero Page */
            if constexpr (CPUTraits::has_65c02_ops) {
                write_direct(r, bus, zero);
            } else invalid_opcode(r, opcode);
            break;

        case OP_STZ_ZP_X: /* STZ Zero Page, X */
            if constexpr (CPUTraits::has_65c02_ops) {
                write_direct_x(r, bus, zero, get_X(r));
            } else invalid_opcode(r, opcode);
            break;

        case OP_STZ_ABS: /* STZ Absolute */
            if constexpr (CPUTraits::has_65c02_ops) {
                write_abs(r, bus, zero);
            } else invalid_opcode(r, opcode);
            break;

        case OP_STZ_ABS_X: /* STZ Absolute, X */
            if constexpr (CPUTraits::has_65c02_ops) {
                write_abs_x(r, bus, zero, get_X(r));
            } else invalid_opcode(r, opcode);
            break;


        /* Transfer between registers --------------------------------- */

        case OP_TAX_IMP: /* TAX Implied */
            {
                index_t v = static_cast<index_t>(r.c);
                set_X(r, v);
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                TRACE(bus->trace_entry.data = v;)

                //transfer_reg_reg(r, bus, get_A(r), get_X(r));
            }
            break;

        case OP_TAY_IMP: /* TAY Implied */
            {
                index_t v = static_cast<index_t>(r.c);
                set_Y(r, v);
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                TRACE(bus->trace_entry.data = v;)

                //transfer_reg_reg(r, bus, get_A(r), get_Y(r));
            }
            break;

        case OP_TYA_IMP: /* TYA Implied */
            {
                alu_t v = static_cast<alu_t>(r.y);
                /* set_A(cpu, v); */
                r.a = v;
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                TRACE(bus->trace_entry.data = v;)
            
                //transfer_reg_reg(r, bus, get_Y(r), get_A(r));
            }
            break;


        /* TSB and TRB - test and set or test and reset bits */
        case OP_TRB_ZP: /* TRB Zero Page */
            if constexpr (CPUTraits::has_65c02_ops) {
                rmw_direct<alu_t>(r, bus, TestResetBitsOp());
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        case OP_TRB_ABS: /* TRB Absolute */
            if constexpr (CPUTraits::has_65c02_ops) {
                rmw_abs<alu_t>(r, bus, TestResetBitsOp());
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        case OP_TSB_ZP: /* TSB Zero Page */
            if constexpr (CPUTraits::has_65c02_ops) {
                rmw_direct<alu_t>(r, bus, TestSetBitsOp());
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        case OP_TSB_ABS: /* TSB Absolute */
            if constexpr (CPUTraits::has_65c02_ops) {
                rmw_abs<alu_t>(r, bus, TestSetBitsOp());
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        /* TSX - transfer stack pointer to X */
        case OP_TSX_IMP: /* TSX Implied */
            {
                index_t v;
                transfer_s_reg(r, bus, v);
                set_X(r, v);
            }
            break;

        case OP_TXA_IMP: /* TXA Implied */
            {
                alu_t v = static_cast<alu_t>(r.x);
                /* set_A(cpu, v); */
                r.a = v;
                set_n_z_flags(r, v);
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                TRACE(bus->trace_entry.data = v;)
                //transfer_reg_reg(r, bus, get_X(r), get_A(r));
            }
            break;

        case OP_TXS_IMP: /* TXS Implied */
            {
                transfer_x_s(r, bus, get_X(r));
            }
            break;

        /* BRK --------------------------------- */
        case OP_BRK_IMP: /* BRK */
            {     
                if constexpr ((CPUTraits::has_65816_ops) && (!CPUTraits::e_mode)) {
                    brk_cop(r, bus, N_BRK_VECTOR);
                } else {
                    brk_cop(r, bus, BRK_VECTOR);
                }

               /*  uint8_t sign = fetch_pc(r, bus); // ignore this, we don't need it.

                push_word(r, bus, r.pc); // pc of BRK signature byte
                push_byte(r, bus, r.p | FLAG_B | FLAG_UNUSED); // break flag and Unused bit set to 1.
                cpu->I = 1; // interrupt disable flag set to 1.
                if constexpr (CPUTraits::has_65c02_ops) {
                    cpu->D = 0; // turn off decimal mode on brk and interrupts
                }
                r.pc = read_word(cpu,BRK_VECTOR); */
            }
            break;

        /* JMP --------------------------------- */
        case OP_JMP_ABS: /* JMP Absolute */
            { // 1b. Absolute a    JMP
                absaddr_t addr = address_abs(r, bus);
                r.pc = addr;
            }
            break;

        case OP_JMP_IND: /* JMP (Indirect) */
            {   // TODO: need to implement the "JMP" bug for non-65c02. The below is correct for 65c02.
                // TODO: Note that JMP (absolute) is 5 cycles, same as the NMOS 6502, but different from the 65C02 (6 cycles).
                // 1. get AA from PC+1, PC+2
                // 2. get 0,AA and 0,AA+1 -> PC
                uint16_t aa = fetch_pc(r, bus);
                aa |= fetch_pc(r, bus) << 8;
                uint16_t eaddr = bus_read(r, bus, aa);
                eaddr |= bus_read(r, bus, (uint16_t)(aa + 1)) << 8 ;

                //absaddr_t addr = get_operand_address_absolute_indirect(cpu);
                r.pc = eaddr;
                TRACE(bus->trace_entry.operand = aa; bus->trace_entry.eaddr = eaddr; )
            }
            break;

        case OP_JMP_IND_X: /* 2a. Absolute indexed indirect (a,x)     JMP (Indirect, X) */
            if constexpr (CPUTraits::has_65c02_ops) {
                absaddr_t addr = get_operand_address_absolute_indirect_x(r, bus);
                r.pc = addr;
            } else {
                invalid_opcode(r, opcode);
            }
            break;

        /* JSR --------------------------------- */
        case OP_JSR_ABS: /* JSR Absolute */ /* 1c. Absolute a     JSR */
            {
                absaddr_t addr = address_abs(r, bus);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc-1));

                push_word(r, bus, r.pc -1); // return address pushed is last byte of JSR instruction
                r.pc = addr;
            }
            break;

        /* RTI --------------------------------- */
        case OP_RTI_IMP: /* RTI */
            {
                if constexpr (CPUTraits::has_65816_ops) {
                    // "different order from N6502"
                    byte_t oldp = r.p & (FLAG_B | FLAG_UNUSED);
                    const bool old_i = r.get_I();

                    phantom_read_ign(r, bus, make_pc_long(r, r.pc));
                    phantom_read_ign(r, bus, make_pc_long(r, r.pc));
                    byte_t p = pop_byte(r, bus);
                    if constexpr (!CPUTraits::e_mode) {
                        r.p = p;
                    } else {
                        p = p & ~(FLAG_B | FLAG_UNUSED);
                        r.p = p | oldp;
                    }
                    note_i_edge(r, bus, old_i);
                    if (r.get_X_flag()) {
                        r.clear_xy_hi();
                    }
                    r.pc = pop_word(r, bus);
                    if constexpr (!CPUTraits::e_mode) {
                        r.set_pb(pop_byte(r, bus));
                        if (mode_mismatch(r)) {
                            reason = BatchExit::ModeChange;
                        }
                    }
                } else {
                    // pop status register "ignore B | unused" which I think means don't change them.
                    // can't find reference for order of RTI bus operations on 6502.
                    byte_t oldp = r.p & (FLAG_B | FLAG_UNUSED);
                    const bool old_i = r.get_I();
                    
                    phantom_read_ign(r, bus, make_pc_long(r, r.pc));
                    phantom_read_ign(r, bus, make_pc_long(r, r.pc));

                    byte_t p = pop_byte(r, bus) & ~(FLAG_B | FLAG_UNUSED);
                    r.p = p | oldp;
                    note_i_edge(r, bus, old_i);

                    r.pc = pop_word(r, bus);

                    TRACE(bus->trace_entry.operand = r.pc;)
                }
            }
            break;

        /* RTS --------------------------------- */
        case OP_RTS_IMP: /* RTS */
            {
                stack_pull(r, bus, r.pc);
                phantom_read(r, bus, r.sp);
                r.pc++;

                /* r.pc = pop_word(r, bus);
                r.pc++;
                incr_cycles(r, bus); */
                TRACE(bus->trace_entry.operand = r.pc;)
            }
            break;

        /* NOP --------------------------------- */
        case OP_NOP_IMP: /* NOP */
            {
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            }
            break;

        /* Flags ---------------------------------  */

        case OP_CLD_IMP: /* CLD Implied */
            {
                r.set_D(false);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            }
            break;

        case OP_SED_IMP: /* SED Implied */
            {
                r.set_D(true);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            }
            break;

        case OP_CLC_IMP: /* CLC Implied */
            {
                r.set_C(false);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            }
            break;

        case OP_CLI_IMP: /* CLI Implied */
            {
                const bool old_i = r.get_I();
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
                r.set_I(false);
                note_i_edge(r, bus, old_i);
            }
            break;

        case OP_CLV_IMP: /* CLV */
            {
                r.set_V(false);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            }
            break;

        case OP_SEC_IMP: /* SEC Implied */
            {
                r.set_C(true);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
            }
            break;

        case OP_SEI_IMP: /* SEI Implied */
            {
                const bool old_i = r.get_I();
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
                r.set_I(true);
                note_i_edge(r, bus, old_i);
            }
            break;

        /** Misc --------------------------------- */

        case OP_BIT_ZP: /* BIT Zero Page */
            {
                alu_t N;
                read_direct(r, bus, N);
                alu_t T = get_A(r) & N;
                set_n_z_v_flags(r, T, N);
            }
            break;

        case OP_BIT_ABS: /* BIT Absolute */
            {
                alu_t N;
                read_abs(r, bus, N);
                alu_t T = get_A(r) & N;
                set_n_z_v_flags(r, T, N);
            }
            break;

        case OP_BIT_IMM: /* BIT Immediate */

            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_imm(r, bus, N);
                set_z_flag(r, get_A(r) & N);
            } else invalid_opcode(r, opcode);
            break;

        case OP_BIT_ZP_X: /* BIT Zero Page, X */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_direct_x(r, bus, N, get_X(r));
                alu_t T = get_A(r) & N;
                set_n_z_v_flags(r, T, N);
            } else invalid_opcode(r, opcode);
            break;

        case OP_BIT_ABS_X: /* BIT Absolute, X */
            if constexpr (CPUTraits::has_65c02_ops) {
                alu_t N;
                read_abs_x(r, bus, N, get_X(r));
                alu_t T = get_A(r) & N;
                set_n_z_v_flags(r, T, N);
            } else invalid_opcode(r, opcode);
            break;

        /* A bunch of stuff that is unimplemented in the 6502/65c02, but present in 65816 */

        case OP_INOP_02: /* INOP 02 */ /* OP_COP_S*/
            if constexpr (CPUTraits::has_65816_ops) {
                if constexpr (CPUTraits::e_mode) {
                    brk_cop(r, bus, COP_VECTOR);
                } else {
                    brk_cop(r, bus, N_COP_VECTOR);
                }
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_22: /* INOP 22 */ /* 4c. OP_JSL_ABSL Absolute Long */
            if constexpr (CPUTraits::has_65816_ops) {
                uint16_t eaddr = fetch_pc(r, bus); // cycle 2
                eaddr |= fetch_pc(r, bus) << 8; // cycle 3
                push_byte_new(r, bus, r.get_pb()); // cycle 4
                phantom_read(r, bus, r.sp);
                //incr_cycles(r, bus); // TODO: replace with phantom_read (0,S) // cycle 5
                uint16_t o_pc = r.pc;
                r.set_pb(fetch_pc(r, bus)); // cycle 6
                push_word_new(r, bus, o_pc); // cycle 7 and 8
                stack_fix_new(r);
                r.pc = eaddr;
                uint32_t eaddr_long = r.pb_24 | eaddr;
                TRACE(bus->trace_entry.operand = eaddr_long; bus->trace_entry.eaddr = eaddr_long; )
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            }
            break;

        case OP_INOP_42: /* INOP 42 */ /* OP_WDM_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                uint8_t N = fetch_pc(r, bus); // cycle 2
                TRACE(bus->trace_entry.operand = N; bus->trace_entry.f_data_sz = 1;)
                wdm_handler_t &wdm = bus->state->wdm_handlers[N];
                if (wdm.handler) {
                    bus->clk->commit_fast_cycles(r.fast_cycles_rem);
                    r.store_back(bus->state);
                    wdm.handler(bus->state, wdm.context);
                    r.load_from(bus->state);
                    r.fast_cycles_rem = bus->clk->begin_fast_cycles();
                    if constexpr (FetchCacheTraits::enabled) {
                        bus->state->invalidate_read_caches();
                    }
                    if ((bus->state->E != static_cast<uint8_t>(CPUTraits::e_mode)) ||
                        mode_mismatch(r) ||
                        (bus->state->mmu != bus->mmu)) {
                        reason = BatchExit::ModeChange;
                    }
                }
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            } else invalid_opcode(r, opcode);
            break;
            
        case OP_INOP_62: /* INOP 62 */ /* OP_PER_S */
            if constexpr (CPUTraits::has_65816_ops) {
                uint16_t offset = address_relative_long(r, bus);
                uint16_t target = r.pc + offset; 
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));
                push_word_new(r, bus, target);
                stack_fix_new(r);
                TRACE(bus->trace_entry.eaddr = target; )
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            } else invalid_opcode(r, opcode);
            break;
            
        case OP_INOP_82: /* INOP 82 */ /* OP_BRL_REL_L */
            if constexpr (CPUTraits::has_65816_ops) {
                uint16_t offset = address_relative_long(r, bus);
                r.pc += offset; 
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));

                TRACE(bus->trace_entry.eaddr = r.pc; )
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_C2: /* INOP C2 */ /* OP_REP_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                byte_t N;
                read_imm(r, bus, N);
                const bool old_i = r.get_I();
                r.p &= ~N;
                if constexpr (CPUTraits::e_mode) {
                    r.p |= 0x30; // "if e flag is 1 m and x flags are forced to 1". this will not change register width.
                    r.force_sp_page1();
                }
                note_i_edge(r, bus, old_i);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc)); // 2a
                if constexpr (!CPUTraits::e_mode) {
                    if (mode_mismatch(r)) {
                        reason = BatchExit::ModeChange;
                    }
                }
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_E2: /* INOP E2 */ /* SEP */
            if constexpr (CPUTraits::has_65816_ops) {
                byte_t N;
                read_imm(r, bus, N);

                const bool old_i = r.get_I();
                r.p |= N;
                if constexpr (CPUTraits::e_mode) {
                    r.p |= 0x30; // "if e flag is 1 m and x flags are forced to 1". this will not change register width.
                } else {
                    if (r.get_X_flag()) { // when switch to 8-bit index registers, x/y hi are forced to 0.
                        r.clear_xy_hi();
                    }
                }
                note_i_edge(r, bus, old_i);
                phantom_read_ign(r, bus, make_pc_long(r, r.pc)); // 2a
                if constexpr (!CPUTraits::e_mode) {
                    if (mode_mismatch(r)) {
                        reason = BatchExit::ModeChange;
                    }
                }
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 2);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_44: /* INOP 44 */
            if constexpr (CPUTraits::has_65816_ops) {
                move_memory(r, bus);
                set_X(r, static_cast<index_t>(get_X(r) - 1));
                set_Y(r, static_cast<index_t>(get_Y(r) - 1));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 3);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_54: /* INOP 54 */ /* OP_MVN_MOVE */
            if constexpr (CPUTraits::has_65816_ops) {
                move_memory(r, bus);
                set_X(r, static_cast<index_t>(get_X(r) + 1));
                set_Y(r, static_cast<index_t>(get_Y(r) + 1));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 4);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_D4: /* INOP D4 */ /* OP_PEI_S */
            if constexpr (CPUTraits::has_65816_ops) {
                uint16_t addr;
                read_direct(r, bus, addr); // read 16-bit immediate operand
                push_word_new(r, bus, addr);
                stack_fix_new(r);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 4);
            } else invalid_opcode(r, opcode);
            break;
            
        case OP_INOP_F4: /* INOP F4 */ /* OP_PEA_S */
            if constexpr (CPUTraits::has_65816_ops) {
                uint16_t addr;
                read_imm(r, bus, addr); // read 16-bit immediate operand
                push_word_new(r, bus, addr);
                stack_fix_new(r);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 2, 4);
            } else invalid_opcode(r, opcode);
            break;
            
        case OP_INOP_5C: /* INOP 5C */ /* 4b. OP_JMP_ABSL  OP_JML long */
            if constexpr (CPUTraits::has_65816_ops) {
                uint32_t addr = address_long(r, bus);
                r.pc = (uint16_t)addr;
                r.pb_24 = addr & 0x00FF0000u;
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 3, 8);
            } else invalid_opcode(r, opcode);
            break;
            
        case OP_INOP_DC: /* INOP DC */ /* 3a.Absolute Indirect (a)   JML [Absolute] */
            if constexpr (CPUTraits::has_65816_ops) {
                absaddr_t addr = fetch_pc(r, bus); // cycle 2.
                addr |= fetch_pc(r, bus) << 8; // cycle 3.

                // addr wraps around in bank 0, and bank number is forced to 0 for these reads. That's why 
                // it's 'absolute'.
                absaddr_t eaddr = bus_read(r, bus, addr); // cycle 4
                eaddr |= bus_read(r, bus, (uint16_t) (addr + 1)) << 8; // cycle 5
                r.set_pb(bus_read(r, bus, (uint16_t) (addr + 2))); // cycle 6
                r.pc = eaddr;

                TRACE(bus->trace_entry.operand = addr; bus->trace_entry.eaddr = eaddr; )
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 3, 4);
            } else invalid_opcode(r, opcode);
            break;
            
        case OP_INOP_FC: /* INOP FC */ /* OP_JSR_IND_X */ /* 2b. Absolute indexed indirect (a,x)     JSR (Indirect, X) */
            if constexpr (CPUTraits::has_65816_ops) {
                absaddr_t base = fetch_pc(r, bus); // cycle 2.
                
                push_word_new(r, bus, r.pc); // Cycles 3, 4: return address pushed is last byte of JSR instruction (PC after opcode and first byte of operand)

                base |= fetch_pc(r, bus) << 8; // Cycle 5: 2nd byte of operand
                
                phantom_read_ign(r, bus, make_pc_long(r, r.pc));

                absaddr_t indexed = base + get_X(r);
                
                absaddr_t indaddr = bus_read(r, bus, make_pb_addr(r, (uint16_t) indexed));
                indaddr |= bus_read(r, bus, make_pb_addr(r, (uint16_t) indexed) + 1) << 8; 

                r.pc = indaddr;
                stack_fix_new(r);

                TRACE(bus->trace_entry.operand = base; bus->trace_entry.eaddr = indaddr; )
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 3, 4);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_03: /* INOP 03 */ /* OP_ORA_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_13: /* INOP 13 */ /* OP_ORA_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_23: /* INOP 23 */ /* OP_AND_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_33: /* INOP 33 */ /* OP_AND_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_43: /* INOP 43 */ /* OP_EOR_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_53: /* INOP 53 */ /* OP_EOR_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_63: /* INOP 63 */ /* OP_ADC_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                add_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_73: /* INOP 73 */ /* OP_ADC_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                add_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_83: /* INOP 83 */ /* OP_STA_S */
            if constexpr (CPUTraits::has_65816_ops) {
                write_stack_relative(r, bus, get_A(r));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_93: /* INOP 93 */ /* OP_STA_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                write_stack_relative_y(r, bus, get_A(r));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_A3: /* INOP A3 */ /* OP_LDA_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_B3: /* INOP B3 */ /* OP_LDA_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_C3: /* INOP C3 */ /* OP_CMP_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_D3: /* INOP D3 */ /* OP_CMP_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_E3: /* INOP E3 */ /* OP_SBC_S */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative(r, bus, N);
                subtract_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_F3: /* INOP F3 */ /* OP_SBC_S_Y */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_stack_relative_y(r, bus, N);
                subtract_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_07: /* INOP 07 */ /* OP_ORA_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_17: /* INOP 17 */ /* OP_ORA_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a | N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_27: /* INOP 27 */ /* OP_AND_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_37: /* INOP 37 */ /* OP_AND_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a & N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_47: /* INOP 47 */ /* OP_EOR_IND_LONG */  
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_57: /* INOP 57 */ /* OP_EOR_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                r.a = static_cast<alu_t>(r.a ^ N);
                r.p = nz_flags(r.p, static_cast<alu_t>(r.a));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_67: /* INOP 67 */ /* OP_ADC_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                add_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_77: /* INOP 77 */ /* OP_ADC_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                add_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_87: /* INOP 87 */ /* OP_STA_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                write_direct_ind_long(r, bus, get_A(r));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_97: /* INOP 97 */ /* OP_STA_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                write_direct_ind_x_long(r, bus, get_A(r), get_Y(r));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_A7: /* INOP A7 */ /* OP_LDA_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_B7: /* INOP B7 */ /* OP_LDA_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                /* set_A(cpu, N); */
                r.a = N;
                set_n_z_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_C7: /* INOP C7 */ /* OP_CMP_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                compare_and_set_flags(r, get_A(r), N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_D7: /* INOP D7 */ /* OP_CMP_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                compare_and_set_flags(r, get_A(r), N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_E7: /* INOP E7 */ /* OP_SBC_IND_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_long(r, bus, N);
                subtract_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_F7: /* INOP F7 */ /* OP_SBC_IND_Y_LONG */
            if constexpr (CPUTraits::has_65816_ops) {
                alu_t N;
                read_direct_ind_x_long(r, bus, N, get_Y(r));
                subtract_and_set_flags(r, N);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_0B: /* INOP 0B */ /* OP_PHD_S */
            if constexpr (CPUTraits::has_65816_ops) {
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // 2
                push_word_new(r, bus, r.d);
                stack_fix_new(r);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_1B: /* INOP 1B */ /* OP_TCS_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                r.sp = r.c; // always 16-bit transfer.. 
                if constexpr (CPUTraits::e_mode) { // but in e-mode hi byte of S is forced to 0x01.
                    r.force_sp_page1();
                }
                // we do not set flags on TCS
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_2B: /* INOP 2B */ /* OP_PLD_S */
            if constexpr (CPUTraits::has_65816_ops) {
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // 2
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // 3
                pop_word_new(r, bus, r.d); // 4,5
                stack_fix_new(r);
                set_n_z_flags(r, r.d);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_3B: /* INOP 3B */ /* OP_TSC_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                transfer_s_reg(r, bus, r.c); // always transfer 16 bits no matter value of m flag.
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_4B: /* INOP 4B */ /* OP_PHK_S */
            if constexpr (CPUTraits::has_65816_ops) {
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // cycle 2
                push_byte_new(r, bus, r.get_pb()); // cycle 3
                stack_fix_new(r);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_5B: /* INOP 5B */ /* OP_TCD_IMP*/
            if constexpr (CPUTraits::has_65816_ops) {
                transfer_reg_reg(r, bus, r.c, r.d);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_6B: /* INOP 6B */ /* OP_RTL_S */
            if constexpr (CPUTraits::has_65816_ops) {
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                stack_rtl(r, bus);
                r.pc++;
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_7B: /* INOP 7B */ /* OP_TDC_IMP*/
            if constexpr (CPUTraits::has_65816_ops) {
                transfer_reg_reg(r, bus, r.d, r.c);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_8B: /* INOP 8B */ /* OP_PHB_S */
            if constexpr (CPUTraits::has_65816_ops) {
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r))); // cycle 2
                push_byte_new(r, bus, r.get_db()); // cycle 3
                stack_fix_new(r);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_9B: /* INOP 9B */ /* OP_TXY_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                index_t v;
                transfer_reg_reg(r, bus, get_X(r), v);
                set_Y(r, v);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_AB: /* INOP AB */ /* OP_PLB_S */
            if constexpr (CPUTraits::has_65816_ops) {
                // Two phantom cycles go here..
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                uint8_t db_val = pop_byte_new(r, bus); // "unsafe" pop.
                r.set_db(db_val);
                stack_fix_new(r);
                set_n_z_flags(r, db_val);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_BB: /* INOP BB */ /* OP_TYX_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                index_t v;
                transfer_reg_reg(r, bus, get_Y(r), v);
                set_X(r, v);
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_CB: /* INOP CB */ /* OP_WAI_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                // If IRQ is already asserted, do not pull RDY low — continue to next insn.
                if (!bus->state->irq_asserted) {
                    bus->state->rdy = true;
                }
                incr_cycles(r, bus); // ticks 2 cycles past the opcode.
                incr_cycles(r, bus);
                if (bus->state->rdy) {
                    reason = BatchExit::Stopped;
                }
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_DB: /* INOP DB */ /* OP_STP_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                //assert(false && "STP not implemented");
                bus->state->clock_stopped = true;
                incr_cycles(r, bus); // ticks 2 cycles past the opcode.
                incr_cycles(r, bus);
                reason = BatchExit::Stopped;
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_EB: /* INOP EB */ /* OP_XBA_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                r.c = static_cast<uint16_t>((r.c >> 8) | (r.c << 8));
                set_n_z_flags(r, r.get_a_lo());
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
            } else if constexpr (CPUTraits::has_65c02_ops) {
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode);
            break;

        case OP_INOP_FB: /* OP_XCE_IMP */
            if constexpr (CPUTraits::has_65816_ops) {
                const bool old_E = CPUTraits::e_mode;
                const uint8_t new_E = r.get_C();
                r.set_C(old_E);
                if (new_E) {
                    r.clear_xy_hi();
                    r.force_sp_page1();
                    r.p |= (FLAG_M_BIT | FLAG_X_BIT);
                }
                phantom_read_ign(r, bus, make_pc_long(r, _PC(r)));
                if (new_E != static_cast<uint8_t>(CPUTraits::e_mode)) {
                    bus->state->E = new_E;
                    reason = BatchExit::ModeChange;
                }
            } else if constexpr (CPUTraits::has_65c02_ops) { // invalid opcode
                invalid_nop(r, bus, 1, 1);
            } else invalid_opcode(r, opcode); // invalid opcode
            break;

            
        /* End of Opcodes -------------------------- */

        default:
            invalid_opcode(r, opcode);
            break;
    }

    TRACE(if (bus->state->trace) bus->state->trace_buffer->add_entry(bus->trace_entry);)
    rem--;
    if (reason != BatchExit::Limit) {
        break;
    }
    }

    bus->clk->commit_fast_cycles(r.fast_cycles_rem);
    r.store_back(ext_cpu);
    ext_cpu->batch_exit = nullptr;
    if (exit_reason) {
        *exit_reason = reason;
    }
    if (!ext_cpu->batch_end_actions.empty()) ext_cpu->run_batch_end_actions();
    return max_insns - rem;
}

};
