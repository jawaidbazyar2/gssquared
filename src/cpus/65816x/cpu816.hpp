#pragma once

#include "factory.hpp"
#include "iix.hpp"
#include <cpu.hpp>
#include <memory>

namespace iix::gs2 {

// GS2 supplies its ordinary bus and cached read ranges through cpu_state::mmu.
// A machine with additional physical banks can provide backing above that bus.
// The optional classifier must have no side effects and stay stable during a step.
struct Mapping {
    Region (*classify)(::MMU &, u32 pa) = nullptr;
    Bus *expansion = nullptr;
};

class TranslationCache {
    struct Leaf {
        u32 base{}, tag{};
        bool valid{}, supervisor{}, large{}, writable{}, nx{}, nc{};
        bool covers(u32 va) const { return ((va ^ tag) >> (large ? 16 : 12)) == 0; }
    };
    struct TLB {
        std::array<Leaf, 32> rows{};
        unsigned next{};
    };
    TLB itlb{}, dtlb{};
    // Index the resident leaves by 4 KiB virtual page for frequent CPU
    // lookups. These indices cannot outlive their owning TLB entries.
    using Index = std::array<u32, 4096>;
    Index fetch_pages{}, data_pages{};
    static void forget(Index &, const Leaf &);
    void remember(const Leaf &, u32 va, Access);
    unsigned walk_clocks = 0;

  public:
    // A zero result requests full validation. The low bits otherwise
    // encode privilege and write permission. PA zero is a legal page.
    template <Access A> u32 page(u32 va, u32 context) const {
        const auto entry = (A == Access::Fetch ? fetch_pages : data_pages)[va >> 12];
        constexpr u32 mask = A == Access::Write ? 7 : 3;
        if ((entry & mask) != (context | (A == Access::Write ? 4 : 0)))
            return 0;
        return entry;
    }
    unsigned take_walk_clocks() {
        unsigned n = walk_clocks;
        walk_clocks = 0;
        return n;
    }
    void flush();
    void root(bool supervisor);
    void invalidate(u32 va);
    Translation translate(Bus &, const Control &, u32, Access);
};

// Timing tags contain no data and never authorize a memory access.
struct Pipeline {
    std::array<u32, 1024> code{}, data{};
    u32 pending = ~0u;
    u8 prev_flags{}, redirect{};
    static unsigned probe(std::array<u32, 1024> &tags, u32 pa) {
        u32 line = pa >> 4;
        auto &tag = tags[line & 1023];
        if (tag == line + 1)
            return 0;
        tag = line + 1;
        return 9;
    }
};

// A separate factory keeps the stock 65816 selectable in the host.
class CPU65816X final : public BaseCPU {
  public:
    // The timing engine is always the IIx engine. Standard is the reset
    // instruction set. Stock is for comparison with an unextended 65816.
    enum class Mode { Stock, Standard, Enhanced };
    explicit CPU65816X(NClock *clock, Mapping mapping = {}) : BaseCPU(clock), mapping(mapping) {}
    int execute_next(cpu_state *) override;
    int execute_batch(cpu_state *, int limit) override;
    int execute_batch_core(cpu_state *, int limit, BatchExit *) override;
    void reset(cpu_state *) override;
    const char *get_name() override { return "Apple IIx 65816X"; }

    const Mapping mapping;
    Control ctl{};
    Pipeline pipe;
    TranslationCache mmu;
    Mode mode = Mode::Standard;
    bool nmi = false; // set once per rising edge
    Event last_event = Event::Instruction;

  private:
    int issue(cpu_state *, int limit, BatchExit *, bool single_step);
};

[[nodiscard]] std::unique_ptr<BaseCPU> create65816X(NClock *clock, Mapping mapping);

} // namespace iix::gs2
