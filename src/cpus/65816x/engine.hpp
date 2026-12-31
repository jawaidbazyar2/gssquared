#pragma once
#include "bus.hpp"
#include "schedule.hpp"

namespace iix::gs2::detail {
constexpr unsigned Carry = 1, Zero = 2, Irq = 4, Decimal = 8, Overflow = 64, Negative = 128;
constexpr u32 bank(u8 b) {
    return u32(b) << 16;
}
constexpr u16 word(u8 lo, u8 hi) {
    return lo | (hi << 8);
}

// Compile the same instruction semantics for a flat batch and for checked
// transactions. The latter can roll back a fault and never reads ahead.
struct Retry {};
template <bool Checked, bool Translated = false> struct Engine {
    Host &h;
    // A translated batch only runs with resident, permission-checked pages.
    // Any other case restarts in the transactional path before touching I/O.
    u32 context;
    template <Access A> IIX_INLINE u32 cached_page(u32 va) { return h.core.mmu.page<A>(va, context); }
    template <Access A> IIX_INLINE u32 mapped(u32 va) {
        auto base = cached_page<A>(va);
        if (!base) [[unlikely]]
            retry();
        return (base & ~4095u) | (va & 4095);
    }
    [[noreturn]] IIX_COLD static void retry() { throw Retry{}; }
    Registers r;
    u32 rem, packet = 0;
    const u8 *code = nullptr;
    Control &ctl;
    std::array<Store, 4> stores;
    unsigned count = 0;
    u32 opcode_pc = 0;
    bool fatal = false;
    // Keep timing from completed cache probes when a permission slow
    // path has to replay an otherwise side-effect-free instruction.
    unsigned service = 0, extra = 0, redirect = 0;
    u32 pending;
    u8 prev_flags;
    u8 pending_redirect;
    u32 posted = ~0u;
    IIX_INLINE void data(u32 pa) {
        auto &p = h.core.pipe;
        service += Pipeline::probe(p.data, pa);
        // A load from the just-posted location can forward. Another
        // access to that line must wait for a drain and a fresh lookup.
        if (((pending ^ pa) >> 4) == 0) {
            if (pending != pa && pending != ~0u)
                service += 7;
            pending = ~0u;
        }
    }
    IIX_INLINE void retire(Issue cost, u8 old_p) {
        extra += pending_redirect;
        // A posted write and a new fetch word can contend on issue.
        pending_redirect = cost.redirect + redirect + (cost.writes && (r.pc & 3) == 0);
        redirect = 0;
        prev_flags = old_p;
        // The move port completes its writes with the transfer. Only
        // ordinary posted stores can stall a later load of the same line.
        pending = cost.writes ? posted : ~0u;
        posted = ~0u;

        if constexpr (Checked)
            extra += h.core.mmu.take_walk_clocks();
        tick(cost.clocks + extra + service);
        extra = service = 0;
    }

    explicit Engine(Host &host)
        : h(host), context((host.core.ctl.priv & 1) ? 1 : 2), rem(host.clock.begin_fast_cycles()),
          ctl(host.core.ctl) {
        import_regs(host.s, r);
        pending = h.core.pipe.pending;
        prev_flags = h.core.pipe.prev_flags;
        pending_redirect = h.core.pipe.redirect;
    }
    IIX_INLINE void normalize() {
        if (r.e) {
            r.s = 0x100 | (r.s & 255);
            r.p |= 0x30;
        }
        if (r.p & 0x10) {
            r.x &= 255;
            r.y &= 255;
        }
    }
    IIX_INLINE void tick(unsigned n = 1) {
        if constexpr (Checked) {
            if (n > 64)
                h.reason = BatchExit::EventChanged;
            if (h.clock.uses_phase0()) {
                for (unsigned j = 0; j < n; ++j)
                    h.clock.incr_cycles();
                return;
            }
        }
        if (rem > n) [[likely]]
            rem -= n;
        else
            rem = h.slow_clock(rem, n);
    }
    IIX_INLINE void publish() {
        h.core.pipe.pending = pending;
        h.core.pipe.prev_flags = prev_flags;
        h.core.pipe.redirect = pending_redirect;
        export_regs(h.s, r);
        h.clock.commit_fast_cycles(rem);
    }
    IIX_INLINE void reload() {
        import_regs(h.s, r);
        rem = h.clock.begin_fast_cycles();
    }
    IIX_INLINE void note_i(u8 old) {
        if ((old ^ r.p) & Irq) {
            h.s.i_change_cycle = h.clock.get_cycles_with_rem(rem);
            h.s.irq_active = true;
        }
    }
    Translation physical(u32 va, Access access, bool allow_device = true) {
        auto tr = h.core.mmu.translate(h.physical, ctl, va, access);
        if (!allow_device && h.physical.region(tr.pa) == Region::Device &&
            !(access == Access::Fetch && h.physical.firmware(tr.pa)))
            throw Fault{(va & 0xffffff) |
                        (u32(7 | (unsigned(access) << 4) | ((ctl.priv & 1) ? 0 : 128)) << 24)};
        return tr;
    }
    // The host MMU supplies device callbacks. Only demands known to be
    // cacheable can use the host's read ranges.
    u8 checked_read(Translation tr, bool code = false) {
        if (code) {
            if (r.address() == opcode_pc)
                service += Pipeline::probe(h.core.pipe.code, tr.pa);
        } else
            data(tr.pa);
        const u8 *p = nullptr;
        if (!tr.uncached && tr.pa < h.physical.limit)
            p = code ? h.range<true, 1>(tr.pa) : h.range<false, 1>(tr.pa);
        u8 value;
        if (p) {
            h.clock.note_cached_read();
            value = *p;
        } else {
            value = h.external_read(tr.pa, rem);
        }

        return value;
    }
    void commit() {
        for (unsigned j = 0; j < count; ++j) {
            auto [pa, value] = stores[j];
            posted = j ? std::min(posted, pa) : pa;
            h.clock.commit_fast_cycles(rem);
            h.transfer<true>(pa, value);
            rem = h.clock.begin_fast_cycles();
        }
        count = 0;
    }
    template <unsigned N> IIX_INLINE u32 read_fast(u32 va, bool device = true) {
        va &= 0xffffff;
        if constexpr (Translated) {
            if (N > 1 && (va & 4095) > 4096 - N) [[unlikely]]
                retry();
            va = mapped<Access::Read>(va);
        }
        data(va);
        if constexpr (N > 1)
            if ((va & 15) > 16 - N)
                data((va + N - 1) & 0xffffff);
        if constexpr (!IIX_WIDE_DATA && N > 1) {
            u32 v = 0;
            for (unsigned i = 0; i < N; ++i) {
                auto addr = (va + i) & 0xffffff;
                const u8 *p = h.range<false, 1>(addr);
                v |= (p ? u32(*p) : read_slow<1>(addr, device)) << (i * 8);
            }
            return v;
        }
        if constexpr (N == 3) {
            if ((va & 4095) <= 4092) {
                if (auto p = h.range<false, 4>(va)) [[likely]]
                    return little<4>(p) & 0xffffff;
            } else if (auto p = h.range<false, 3>(va))
                return little<3>(p);
        } else if (auto p = h.range<false, N>(va)) [[likely]]
            return little<N>(p);
        return read_slow<N>(va, device);
    }
    template <unsigned N> IIX_INLINE u32 read_slow(u32 va, bool device) {
        if constexpr (Translated)
            retry();
        auto result = uncached<N>(h, va, rem, device);
        rem = result.rem;
        return result.data;
    }
    struct Result {
        u32 data, rem;
    };
    template <unsigned N> IIX_CALL static Result uncached(Host &h, u32 va, u32 rem, bool device) {
        u32 data = 0;
        for (unsigned i = 0; i < N; i++) {
            u32 pa = (va + i) & 0xffffff;
            u8 v;
            if (auto p = h.range<false, 1>(pa)) {
                h.clock.note_cached_read();
                v = *p;
            } else {
                if (!device && h.physical.region(pa) == Region::Device)
                    retry();
                v = h.external_read(pa, rem);
                h.reason = BatchExit::EventChanged;
            }
            data |= u32(v) << (i * 8);
        }
        return {data, rem};
    }
    IIX_INLINE u8 read(u32 va, bool device = true) {
        if constexpr (Checked)
            return checked_read(physical(va, Access::Read, device));
        else
            return read_fast<1>(va, device);
    }
    IIX_INLINE void write(u32 va, u8 value) {
        if constexpr (Checked) {
            assert(count < stores.size());
            stores[count++] = {physical(va, Access::Write).pa, value};
        } else {
            if constexpr (Translated)
                va = mapped<Access::Write>(va & 0xffffff);
            posted = va & 0xffffff;
            rem = h.store(va & 0xffffff, value, rem);
        }
    }
    template <bool Down> IIX_INLINE void write_word(u32 low, u32 high, u16 value) {
        low &= 0xffffff;
        high &= 0xffffff;
        if constexpr (Translated) {
            // Both translations must be resident before the first store.
            low = mapped<Access::Write>(low);
            high = mapped<Access::Write>(high);
        }
        posted = low;
        rem = h.pair<Down>(low, high, value, rem);
    }
    IIX_INLINE u8 fetch() {
        u8 v;
        if constexpr (Checked) {
            v = checked_read(physical(r.address(), Access::Fetch, false), true);
            auto &entry = h.s.trace_entry;
            u16 pos = r.pc - u16(opcode_pc);
            if (pos == 0)
                entry.opcode = v;
            else if (pos <= 3) {
                entry.operand |= u32(v) << ((pos - 1) * 8);
                entry.f_op_sz = pos;
            }
        } else if constexpr (IIX_FETCH_BYTES == 1) {
            v = *code++;
        } else {
            v = packet;
            packet >>= 8;
        }
        ++r.pc;
        return v;
    }
    IIX_INLINE u16 operand() {
        if constexpr (!Checked && IIX_FETCH_BYTES != 1) {
            u16 v = packet;
            packet >>= 16;
            r.pc += 2;

            return v;
        }
        u8 lo = fetch();
        return word(lo, fetch());
    }
    IIX_INLINE void push(u8 data, bool legacy = true) {
        write(r.s--, data);
        if (legacy && r.e)
            r.s = 0x100 | (r.s & 255);
    }
    IIX_INLINE u8 pull(bool legacy = true) {
        ++r.s;
        if (legacy && r.e)
            r.s = 0x100 | (r.s & 255);
        return read(r.s, false);
    }
    IIX_INLINE void push16(u16 v, bool legacy = true) {
        // Crossing a 32-bit word consumes a second store-queue slot.
        if ((r.s & 3) == 0)
            ++redirect;
        if (!(r.s & 0xfff) || (r.e && !u8(r.s)))
            extra += 4;
        if constexpr (Checked) {
            push(v >> 8, legacy);
            push(v, legacy);
        } else {
            u16 high = r.s--;
            if (legacy && r.e)
                r.s = 0x100 | u8(r.s);
            write_word<true>(r.s--, high, v);
            if (legacy && r.e)
                r.s = 0x100 | u8(r.s);
        }
    }
    IIX_INLINE u16 pull16(bool legacy = true) {
        if (!r.e && (r.s & 15) == 14)
            extra += 2;
        if constexpr (!Checked) {
            if (r.s < 0xfffe && (!legacy || !r.e || u8(r.s) < 254)) {
                r.s += 2;
                return read_fast<2>(r.s - 1, false);
            }
        }
        u8 lo = pull(legacy);
        return word(lo, pull(legacy));
    }
    void trace_data(u32 va, u16 value, bool byte, bool write) {
        auto &t = h.s.trace_entry;
        t.eaddr = va & 0xffffff;
        t.data = byte ? u8(value) : value;
        t.f_write = write;
        t.f_data_sz = !byte;
    }
    // A vector pull can select IIgs ROM even when ordinary reads at
    // $00:FFxx see language-card RAM. A relocated VBR is physical memory.
    u16 vector_pull(u32 address, bool relocated = false) {
        auto byte = [&](u32 pa) {
            if (relocated || pa >= h.physical.limit)
                return checked_read({pa, true});
            data(pa);
            h.clock.commit_fast_cycles(rem);
            u8 value = h.map.vp_read(pa);
            rem = h.clock.begin_fast_cycles();
            return value;
        };
        u8 lo = byte(address);
        return word(lo, byte(address + 1));
    }
    void trap(unsigned offset, bool software);
    void wdm();
    bool move_pair(Translation source, Translation target, int delta);
    Event system_op(u8 op);
    template <bool E, bool M, bool X> Event execute(u8);
    Event checked_step(bool irq);
};

} // namespace iix::gs2::detail
