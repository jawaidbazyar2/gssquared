#pragma once

#include "cpu816.hpp"
#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>

namespace iix::gs2::detail {

#if defined(__GNUC__) || defined(__clang__)
#define IIX_LAMBDA __attribute__((always_inline))
#define IIX_INLINE inline __attribute__((always_inline))
#define IIX_COLD __attribute__((cold, noinline))
#else
#define IIX_LAMBDA
#define IIX_INLINE inline
#define IIX_COLD
#endif
#if defined(__clang__) && (defined(__aarch64__) || defined(__x86_64__)) && !defined(_WIN32)
#define IIX_CALL __attribute__((noinline, preserve_most))
#else
#define IIX_CALL
#endif

// GS2's ReadRange is a view of host storage, never a snapshot of its bytes.
// No permission to write, or even to read adjacent MMIO, follows from a hit.
template <unsigned N> IIX_INLINE u32 little(const u8 *p) {
    static_assert(N >= 1 && N <= 4);
    if constexpr (N == 1)
        return *p;
    u32 value = 0;
    if constexpr (std::endian::native == std::endian::little)
        std::memcpy(&value, p, N);
    else
        for (unsigned j = 0; j < N; ++j)
            value |= u32(p[j]) << (8 * j);
    return value;
}

struct Physical final : Bus {
    ::MMU &map;
    const Mapping &config;
    const u32 limit;
    Physical(::MMU &memory, const Mapping &mapping)
        : map(memory), config(mapping), limit(memory.get_address_space_size()) {}
    // The IIgs IRQ/BRK/COP vectors point into FPI ROM at $C071-$C07F.
    // Slot firmware at $C100-$CFFF can select C8 ROM on each access.
    // Both windows require individual, non-speculative bus reads.
    bool firmware(u32 pa) const {
        const u16 offset = u16(pa);
        return !config.classify && pa < limit && ((pa >> 17) == 0 || (pa >> 17) == 0x70) &&
               ((offset >= 0xc071 && offset <= 0xc07f) || (offset >= 0xc100 && offset <= 0xcfff)) &&
               map.get_megaii_mmu();
    }
    Region region(u32 pa) const override {
        if (pa >= limit)
            return config.expansion ? config.expansion->region(pa) : Region::Hole;
        if (config.classify)
            return config.classify(map, pa);
        // The standard GS map includes non-cacheable ROM too. Only the I/O
        // windows without a safe host view are devices in the default map.
        if ((pa & 0xf000) == 0xc000 && ((pa >> 17) == 0 || (pa >> 17) == 0x70) &&
            !map.get_read_range(pa).len)
            return Region::Device;
        return Region::Ram;
    }
    u8 read(u32 pa) override { return pa < limit ? map.read(pa) : config.expansion->read(pa); }
    void write(u32 pa, u8 data) override {
        if (pa < limit)
            map.write(pa, data);
        else
            config.expansion->write(pa, data);
    }
};

struct Host {
    CPU65816X &core;
    cpu_state &s;
    ::MMU &map;
    NClock &clock;
    Physical physical;
    BatchExit reason = BatchExit::Limit;
    Host(CPU65816X &core, cpu_state &s, NClock &clock)
        : core(core), s(s), map(*s.mmu), clock(clock), physical(map, core.mapping) {}

    // Resolve a single demand. Preserve the second range across ordinary
    // misses. A changed epoch invalidates both slots of the affected port.
    IIX_CALL const u8 *refill(u32 pa, bool code, unsigned n) const {
        auto &c = s.read_caches;
        auto &a = code ? c.icache0 : c.dread0;
        auto &b = code ? c.icache1 : c.dread1;
        auto &epoch = code ? c.icache_epoch : c.dread_epoch;
        if (epoch != map.get_read_map_epoch()) {
            a = {};
            b = {};
            epoch = map.get_read_map_epoch();
        }
        if (pa - b.base < b.len)
            std::swap(a, b);
        else if (pa - a.base >= a.len) {
            auto block = map.get_read_range(pa);
            if (!block.len)
                return nullptr;
            b = a;
            a = block;
        }
        u32 offset = pa - a.base;
        return offset < a.len && a.len - offset >= n ? a.ptr + offset : nullptr;
    }
    template <bool Code, unsigned N> IIX_INLINE const u8 *range(u32 pa) const {
        const auto &c = s.read_caches;
        const auto &a = Code ? c.icache0 : c.dread0;
        const u32 off = pa - a.base;
        if ((Code ? c.icache_epoch : c.dread_epoch) == map.get_read_map_epoch() && off < a.len &&
            (N == 1 || a.len - off >= N)) [[likely]]
            return a.ptr + off;
        return refill(pa, Code, N);
    }
    IIX_CALL u32 slow_clock(u32 remaining, unsigned n) {
        do {
            n -= remaining;
            remaining = clock.slow_tick_fast_cycles();
            if (clock.batch_event_due() || s.irq_active || core.nmi || s._reset_pending)
                reason = BatchExit::EventChanged;
        } while (n >= remaining);
        return remaining - n;
    }
    // Each byte on the slow bus must consume its own GS2 SYNC request
    // before the next handler runs. E0/E1 include executable slow RAM.
    template <bool Write> IIX_COLD u8 transfer(u32 pa, u8 value = 0) {
        const bool slow = physical.region(pa) == Region::Device ||
                          ((pa >> 17) == 0x70 && pa < physical.limit && !map.get_read_range(pa).len);
        const bool phase = slow && clock.uses_phase0();
        if (phase)
            clock.phase0_low();
        if constexpr (Write)
            physical.write(pa, value);
        else
            value = physical.read(pa);
        if (slow) {
            if (phase)
                clock.phase0_high();
            else
                clock.incr_cycles();
            reason = BatchExit::EventChanged;
        }
        return value;
    }
    u8 external_read(u32 pa, u32 &rem) {
        clock.commit_fast_cycles(rem);
        u8 value = transfer<false>(pa);
        rem = clock.begin_fast_cycles();
        return value;
    }
    IIX_INLINE void store_byte(u32 pa, u8 data) {
        if ((pa & 0xf000) == 0xc000 || (pa >> 17) == 0x70) [[unlikely]]
            transfer<true>(pa, data);
        else
            map.write(pa, data);
        if (s.irq_active || core.nmi || s._reset_pending)
            reason = BatchExit::EventChanged;
    }
    IIX_CALL u32 store(u32 pa, u8 data, u32 rem) {
        clock.commit_fast_cycles(rem);
        store_byte(pa, data);
        return clock.begin_fast_cycles();
    }
    // Both writes reach GS2 in bus order, including shadows and I/O.
    template <bool Down> IIX_CALL u32 pair(u32 low, u32 high, u16 value, u32 rem) {
        clock.commit_fast_cycles(rem);
        if constexpr (Down) {
            store_byte(high, value >> 8);
            store_byte(low, value);
        } else {
            store_byte(low, value);
            store_byte(high, value >> 8);
        }
        return clock.begin_fast_cycles();
    }
};

IIX_INLINE void import_regs(const cpu_state &s, Registers &r) {
    r.a = s.a;
    r.x = s.x;
    r.y = s.y;
    r.s = s.sp;
    r.d = s.d;
    r.pc = s.pc;
    r.db = s.db;
    r.pb = s.pb;
    r.p = s.p;
    r.e = s.E;
}
IIX_INLINE void export_regs(cpu_state &s, const Registers &r) {
    s.full_pc = r.address();
    s.full_db = u32(r.db) << 16;
    s.a = r.a;
    s.x = r.x;
    s.y = r.y;
    s.sp = r.s;
    s.d = r.d;
    s.p = r.p;
    s.E = r.e;
}
} // namespace iix::gs2::detail
