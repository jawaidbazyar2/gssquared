#include "instructions.hpp"
#include <stdexcept>

namespace iix::gs2::detail {
using Mode = CPU65816X::Mode;

template <> void Engine<true>::trap(unsigned offset, bool software) {
    try {
        if (h.core.mode == Mode::Enhanced) {
            if (!(ctl.priv & 1))
                std::swap(r.s, ctl.ssp);
            ctl.priv = (ctl.priv << 1) | 1;
        }
        if (!r.e)
            push(r.pb);
        push16(r.pc);
        push(r.e && !software ? r.p & ~0x10 : r.p);
        r.pb = 0;
        r.p = (r.p | Irq) & ~Decimal;
        u32 v = ctl.enabled ? ctl.vbr + offset : 0xffe4 + offset + (r.e ? 16 : 0);
        if (h.physical.region(v) != Region::Ram || h.physical.region(v + 1) != Region::Ram)
            throw Fault{};
        commit();
        r.pc = vector_pull(v, ctl.enabled);
        physical(r.address(), Access::Fetch, false);
    } catch (Fault) {
        // Incomplete frames are still speculative. A second fault stops
        // the CPU and must never drain their validated prefix.
        count = 0;
        fatal = true;
    }
}
template <> void Engine<true>::wdm() {
    u8 sig = fetch();
    // The host FST occupies $FF. A translated user must not call supervisor hooks.
    auto &mode = h.core.mode;
    const auto hook = h.s.wdm_handlers[sig];
    if (hook.handler && (sig == 0xff || mode == Mode::Stock) && (!ctl.enabled || (ctl.priv & 1))) {
        publish();
        hook.handler(&h.s, hook.context);
        h.s.invalidate_read_caches();
        reload();
        h.reason = BatchExit::EventChanged;
        return;
    }
    if (mode == Mode::Stock)
        return;
    if (mode == Mode::Standard) {
        // Legacy firmware builds synthetic RTI frames. Leave PRIV and
        // SSP inert until software explicitly opts in via ENHN.
        if (sig == 0xc0) {
            mode = Mode::Enhanced;
            h.core.mmu.flush();
            return;
        }
        if (sig != 0xc1 && sig != 0xc4 && sig != 0xc5 && sig != 0xc8 && sig != 0xca)
            return;
    }
    if (sig < 0xc0) {
        fetch();
        if (sig < 0x80)
            fetch();
        return;
    }
    auto setAL = [&](u8 value) { r.a = (r.a & 0xff00) | value; };
    if (sig == 0xc1) {
        setAL(0x1f);
        return;
    }
    if (!(ctl.priv & 1))
        return;
    u32 value = (u32(r.x) << 16) | r.a;
    auto load = [&](u32 data) {
        r.a = data;
        r.x = data >> 16;
    };
    switch (sig) {
    case 0xc2:
        if (!r.e) {
            ctl.enabled = true;
            h.core.mmu.flush();
        }
        break;
    case 0xc3:
        ctl.enabled = false;
        h.core.mmu.flush();
        break;
    case 0xc4:
        ctl.user = value & ~1023u;
        h.core.mmu.root(false);
        break;
    case 0xc5:
        ctl.supervisor = value & ~1023u;
        h.core.mmu.root(true);
        break;
    case 0xc6:
        load(ctl.user);
        break;
    case 0xc7:
        load(ctl.supervisor);
        break;
    case 0xc8:
        ctl.vbr = value & ~15u;
        break;
    case 0xc9:
        load(ctl.vbr);
        break;
    case 0xca:
        ctl.ssp = r.x;
        break;
    case 0xcb:
        r.x = ctl.ssp;
        break;
    case 0xcc:
        ctl.priv = r.a | 1;
        break;
    case 0xcd:
        setAL(ctl.priv);
        break;
    case 0xce:
        h.core.mmu.invalidate(value & 0xffffff);
        break;
    case 0xcf:
        setAL(ctl.signature);
        break;
    case 0xd0:
        load(ctl.fault);
        break;
    }
}

// The two translations checked for byte one also cover byte two only
// inside the same pages. A partial transfer must end before a possible
// fault, index wrap or side effect. MVP visits the high byte first.
template <> bool Engine<true>::move_pair(Translation source, Translation target, int delta) {
    if (!r.a || source.uncached || target.uncached)
        return false;
    const bool down = delta < 0;
    const unsigned mask = (r.p & 0x10) ? 0xff : 0xfff;
    const unsigned edge = down ? 0 : mask;
    if ((r.x & mask) == edge || (r.y & mask) == edge)
        return false;

    auto ordinary = [&](u32 pa) {
        if (pa >= h.physical.limit || pa + delta >= h.physical.limit || (pa >> 17) == 0x70 ||
            ((pa >> 17) == 0 && (pa & 0xf000) == 0xc000) ||
            (pa >= 0xf00000 && h.map.get_megaii_mmu()))
            return false;
        return !h.core.mapping.classify || h.physical.region(pa + delta) == Region::Ram;
    };
    if (!ordinary(source.pa) || !ordinary(target.pa))
        return false;
    const unsigned first = down ? 1 : 0, second = 1 - first;
    const u32 src = source.pa - first, dst = target.pa - first;
    // Direct read views exclude handler-only pages. Distinct physical
    // addresses can still alias the same host RAM. Never bypass GS2 writes.
    const auto *from = h.range<false, 2>(src);
    const auto *to = h.range<false, 2>(dst);
    if (!from || !to)
        return false;
    auto aliases = [&](u32 pa, const u8 *view) {
        if (target.pa == pa || to + first == view)
            return true;
        // The IIgs maps shadowed banks through handlers. RAMRD and
        // RAMWRT can select different halves of any shadowed bank pair.
        return (target.pa ^ pa) == 0x10000 && h.map.get_megaii_mmu() &&
               !h.map.get_page_base_address(target.pa >> 16);
    };
    if (aliases(source.pa + delta, from + second))
        return false;

    // A write to the opcode or either operand must precede the next
    // fetch. 4 KiB aliases and PC wrap preserve only the low 12 bits.
    const unsigned offset = (r.y - opcode_pc) & 0xfff;
    if (offset < 3) {
        auto code = physical(bank(r.pb) | u16(opcode_pc + offset), Access::Fetch, false);
        if (code.uncached || code.pa >= h.physical.limit || aliases(code.pa, h.range<true, 1>(code.pa)))
            return false;
    }
    data(src);
    if ((src & 15) == 15)
        data(src + 1);
    h.clock.note_cached_read();
    const u16 value = little<2>(from);
    trace_data(bank(r.db) | (r.y - first), value, false, true);
    stores[count++] = {target.pa, u8(value >> (8 * first))};
    stores[count++] = {target.pa + delta, u8(value >> (8 * second))};
    return true;
}

// These operations can switch context, stop, or fault after more
// than one access. They never use speculative instruction bytes.
template <> Event Engine<true>::system_op(u8 op) {
    const bool E = r.e;
    auto illegal = [&](unsigned cause) {
        throw Fault{opcode_pc | (u32(0x30 | cause | ((ctl.priv & 1) ? 0 : 128)) << 24)};
    };
    switch (op) {
    case 0:
    case 2:
        ctl.signature = fetch();
        trap(op == 2 ? 0 : (E ? 10 : 2), true);
        return Event::Interrupt;
    case 0x40:
        r.p = pull();
        r.pc = pull16();
        if (!E)
            r.pb = pull();
        if (h.core.mode == Mode::Enhanced && (ctl.priv & 1)) {
            ctl.priv >>= 1;
            if (!(ctl.priv & 1))
                std::swap(r.s, ctl.ssp);
        }
        break;
    case 0x42:
        wdm();
        break;
    case 0x44:
    case 0x54: {
        u8 dest = fetch(), src = fetch();
        r.db = dest;
        const auto source = physical(bank(src) | r.x, Access::Read);
        const auto target = physical(bank(dest) | r.y, Access::Write);
        int delta = op == 0x54 ? 1 : -1;
        if (!move_pair(source, target, delta)) {
            u8 value = checked_read(source);
            trace_data(bank(dest) | r.y, value, true, true);
            stores[count++] = {target.pa, value};
        }
        const int bytes = int(count);
        r.x += delta * bytes;
        r.y += delta * bytes;
        r.a -= bytes;
        if (r.a != 0xffff) {
            r.pc -= 3;
            return Event::MoveBeat;
        }
        break;
    }
    case 0xcb:
        if (ctl.enabled && !(ctl.priv & 1)) {
            trap(8, true);
            return Event::Interrupt;
        }
        if (!h.s.irq_asserted) {
            h.s.rdy = true;
            h.reason = BatchExit::Stopped;
        }
        break;
    case 0xdb:
        if (ctl.enabled && !(ctl.priv & 1))
            illegal(5);
        h.s.clock_stopped = true;
        h.reason = BatchExit::Stopped;
        break;
    case 0xfb:
        if (ctl.enabled && (r.p & Carry))
            illegal(6);
        r.e = r.p & Carry;
        r.p = (r.p & ~Carry) | E;
        break;
    default:
        throw std::logic_error("unhandled 65816X opcode");
    }
    return Event::Instruction;
}

// The enhanced processor samples the current level at an instruction
// boundary. User code cannot mask the supervisor interrupt.
static bool irq_pending(Host &h) {
    return h.s.irq_asserted && (!(h.s.p & Irq) || (h.core.ctl.enabled && !(h.core.ctl.priv & 1)));
}

template <> Event Engine<true>::checked_step(bool irq) {
    auto &s = h.s;
    auto &t = s.trace_entry;
    t = {};
    t.cycle = h.clock.get_cycles();
    t.pc = r.pc;
    t.pb = r.pb;
    t.db = r.db;
    t.a = r.a;
    t.x = r.x;
    t.y = r.y;
    t.sp = r.s;
    t.d = r.d;
    t.p = r.p;
    if (h.core.nmi || irq) {
        t.f_irq = 1;
        s.rdy = false;
        bool nmi = h.core.nmi;
        h.core.nmi = false;
        trap(nmi ? 6 : 10, false);
        t.eaddr = r.address();
        tick(8 + extra + service + h.core.mmu.take_walk_clocks());
        return fatal ? Event::DoubleFault : Event::Interrupt;
    }
    if (s.rdy && !s.irq_asserted) {
        t.opcode = 0xcb; // Waiting, not a new BRK in the debugger.
        tick();
        h.reason = BatchExit::Stopped;
        return Event::Waiting;
    }
    s.rdy = false;
    normalize();
    const auto before = r;
    const auto old = ctl;
    opcode_pc = r.address();
    u8 op = 0;
    try {
        op = fetch();
        Event event;
        switch (r.e ? 4 : (r.p >> 4) & 3) {
        case 0:
            event = execute<false, false, false>(op);
            break;
        case 1:
            event = execute<false, false, true>(op);
            break;
        case 2:
            event = execute<false, true, false>(op);
            break;
        case 3:
            event = execute<false, true, true>(op);
            break;
        default:
            event = execute<true, true, true>(op);
            break;
        }
        if (fatal) {
            tick(8 + extra + service + h.core.mmu.take_walk_clocks());
            return Event::DoubleFault;
        }
        normalize();
        auto cost = schedule[before.e ? 7 : ((before.p >> 4) & 3)][op];
        if (block_move(op) && count == 2)
            cost.clocks = 1;
        if (event != Event::Interrupt)
            commit();
        retire(cost, before.p);
        return event;
    } catch (Fault f) {
        const u8 move_bank = r.db;
        r = before;
        ctl = old;
        count = 0;
        if (block_move(op) && ((f.info >> 28) & 3) < 2)
            r.db = move_bank;
        ctl.fault = f.info;
        trap(4, false);
        tick(8 + extra + service + h.core.mmu.take_walk_clocks());
        return fatal ? Event::DoubleFault : Event::Abort;
    }
}

static void checked(Host &h, unsigned already_served = 0) {
    auto &s = h.s;
    Engine<true> e(h);
    e.service = already_served;
    auto old_p = s.p;
    if (s.reset_asserted || s.clock_stopped) {
        e.tick();
        h.reason = BatchExit::Stopped;
        if (h.core.last_event != Event::DoubleFault)
            h.core.last_event = Event::Stopped;
    } else if (s._reset_pending) {
        s._reset_pending = false;
        e.tick(7);
        for (unsigned i = 0; i < 3; i++) {
            e.checked_read({e.r.s, false});
            e.r.s = 0x100 | u8(e.r.s - 1);
        }
        e.r.pc = e.vector_pull(RESET_VECTOR);
    } else {
        h.core.last_event = e.checked_step(irq_pending(h));
        if (e.fatal) {
            s.clock_stopped = true;
            h.reason = BatchExit::Stopped;
        }
        if (s.trace && s.trace_buffer && h.core.last_event != Event::Waiting)
            s.trace_buffer->add_entry(s.trace_entry);
    }
    e.note_i(old_p);
    e.publish();
}

template <bool E, bool M, bool X, bool VM = false> static int fast(Host &h, int limit) {
    Engine<false, VM> e(h);
    e.normalize();
    e.r.e = E;
    int done = 0;
    auto &s = h.s;
    // The live level was just sampled. A new edge from a clock or bus
    // callback requests another sample before the next instruction.
    s.irq_active = false;
    u32 base = 0x80000000, epoch = 0;
    uint64_t window = 0;
    while (done < limit) {
        // No speculative device reads or fetches across a PB wrap.
        if (e.r.pc > 0xfffc) [[unlikely]]
            break;
        u32 addr = e.r.address();
        if constexpr (VM) {
            if ((addr & 4095) > 4092)
                break;
            u32 base_pa = e.template cached_page<Access::Fetch>(addr);
            if (!base_pa)
                break;
            addr = (base_pa & ~4095u) | (addr & 4095);
        }
        if constexpr (IIX_FETCH_BYTES == 8) {
            u32 skip = addr - base;
            if (skip <= 4 && epoch == h.map.get_read_map_epoch()) {
                e.packet = window >> (8 * skip);
            } else if (const auto p = e.r.pc <= 0xfff8 && (!VM || (addr & 4095) <= 4088)
                                          ? h.range<true, 8>(addr)
                                          : nullptr) {
                std::memcpy(&window, p, 8);
                if constexpr (std::endian::native != std::endian::little)
                    window = little<4>(p) | (uint64_t(little<4>(p + 4)) << 32);
                base = addr;
                epoch = h.map.get_read_map_epoch();
                e.packet = window;
            } else {
                auto p4 = h.range<true, 4>(addr);
                if (!p4)
                    break;
                e.packet = little<4>(p4);
            }
        } else {
            const auto p = h.range<true, 4>(addr);
            if (!p) [[unlikely]]
                break;
            if constexpr (IIX_FETCH_BYTES == 1) {
                e.code = p;
                e.packet = *p;
            } else
                e.packet = little<4>(p);
        }
        auto cost = schedule[E ? 7 : 2 * M + X][u8(e.packet)];
        if (cost.slow) [[unlikely]]
            break;
        // A three-byte JSL frame is the largest possible packed push.
        if constexpr (VM)
            if (cost.writes && (e.r.s & 4095) < 2)
                break;
        e.service = Pipeline::probe(h.core.pipe.code, addr);
        const u16 pc = e.r.pc, sp = e.r.s;
        const u8 p_before = e.r.p;
        h.clock.note_cached_read();
        u8 op = e.fetch();
        try {
            e.template execute<E, M, X>(op);
        } catch (Retry) {
            // A miss can only change PC, S and flags before its last
            // checked access. No data or device callback has committed.
            e.r.pc = pc;
            e.r.s = sp;
            e.r.p = p_before;
            e.publish();
            checked(h, e.service);
            return done + 1;
        }
        if constexpr (E) {
            e.r.s = 0x100 | u8(e.r.s);
            e.r.p |= 0x30;
        }
        // A write through GS2 can also hit an alias or shadow mapping.
        if constexpr (IIX_FETCH_BYTES == 8)
            if (cost.writes)
                base = 0x80000000;
        e.retire(cost, p_before);
        if ((p_before ^ e.r.p) & (Irq | 0x30)) [[unlikely]] {
            e.normalize();
            e.note_i(p_before);
            ++done;
            break;
        }
        ++done;
        if (h.reason != BatchExit::Limit)
            break;
    }
    if (done)
        h.core.last_event = Event::Instruction;
    e.publish();
    return done;
}

static int run(Host &h, int limit) {
    auto &s = h.s;
    int done = 0;
    while (done < limit && h.reason == BatchExit::Limit) {
        int used = 0;
        if (!s.trace && !s._reset_pending && !s.reset_asserted && !s.rdy && !s.clock_stopped &&
            !h.core.nmi && !irq_pending(h) && !h.core.mapping.classify &&
            h.physical.limit >= 0x1000000 && !h.clock.uses_phase0()) {
            if (h.core.ctl.enabled) {
                if (!s.E)
                    switch ((s.p >> 4) & 3) {
                    case 0:
                        used = fast<false, false, false, true>(h, limit - done);
                        break;
                    case 1:
                        used = fast<false, false, true, true>(h, limit - done);
                        break;
                    case 2:
                        used = fast<false, true, false, true>(h, limit - done);
                        break;
                    case 3:
                        used = fast<false, true, true, true>(h, limit - done);
                        break;
                    }
            } else
                switch (s.E ? 4 : (s.p >> 4) & 3) {
                case 0:
                    used = fast<false, false, false>(h, limit - done);
                    break;
                case 1:
                    used = fast<false, false, true>(h, limit - done);
                    break;
                case 2:
                    used = fast<false, true, false>(h, limit - done);
                    break;
                case 3:
                    used = fast<false, true, true>(h, limit - done);
                    break;
                default:
                    used = fast<true, true, true>(h, limit - done);
                    break;
                }
        }
        if (!used) {
            checked(h);
            used = 1;
        }
        done += used;
        if (h.clock.batch_event_due())
            h.reason = BatchExit::EventChanged;
    }
    return done;
}
} // namespace iix::gs2::detail

namespace iix::gs2 {
std::unique_ptr<BaseCPU> create65816X(NClock *clock) {
    return create65816X(clock, {});
}
std::unique_ptr<BaseCPU> create65816X(NClock *clock, Mapping map) {
    return std::make_unique<CPU65816X>(clock, map);
}

void CPU65816X::reset(cpu_state *s) {
    mode = Mode::Standard;
    ctl = {};
    mmu.flush();
    pipe = {};
    nmi = false;
    last_event = Event::Instruction;
    s->clock_stopped = s->rdy = false;
    s->d = 0;
    s->full_db = 0;
    s->full_pc = s->pc;
    s->sp_hi = 1;
    s->x_hi = 0;
    s->y_hi = 0;
    s->E = 1;
    s->p = (s->p | 0x34) & ~8;
    s->invalidate_read_caches();
    s->_reset_pending = true;
}

int CPU65816X::execute_next(cpu_state *s) {
    issue(s, 1, nullptr, true);
    return 0;
}
int CPU65816X::execute_batch(cpu_state *s, int limit) {
    return execute_batch_core(s, limit, nullptr);
}
int CPU65816X::execute_batch_core(cpu_state *s, int limit, BatchExit *exit) {
    return issue(s, limit, exit, false);
}
int CPU65816X::issue(cpu_state *s, int limit, BatchExit *exit, bool single_step) {
    if (exit)
        *exit = BatchExit::Limit;
    if (limit <= 0)
        return 0;
    if (s->dma_asserted) {
        s->dma_turn();
        if (exit)
            *exit = BatchExit::EventChanged;
        return 1;
    }
    detail::Host h(*this, *s, *clock);
    // GS2 sizes a batch for at most eight CPU clocks per instruction.
    // Leave room for a line refill and page walks. Longer transactions
    // yield at their own retirement boundary.
    const int safe =
        limit == 1 ? 1 : std::max(1, clock->max_safe_batch_insns(std::min(limit, 1024) * 8) / 8);
    int result;
    {
        struct ActiveBatch {
            cpu_state &state;
            BatchExit *previous;
            ~ActiveBatch() { state.batch_exit = previous; }
        } active{*s, s->batch_exit};
        s->batch_exit = &h.reason;
        // GS2 uses execute_next for stepping and breakpoint checks. It
        // needs the last access even when trace history is switched off.
        if (single_step) {
            detail::checked(h);
            result = 1;
        } else {
            result = detail::run(h, safe);
        }
    }
    if (exit)
        *exit = h.reason == BatchExit::Limit && result < limit ? BatchExit::EventChanged : h.reason;
    if (!s->batch_end_actions.empty())
        s->run_batch_end_actions();
    return result;
}
} // namespace iix::gs2
