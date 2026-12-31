#include "cpu816.hpp"
namespace iix::gs2 {
void TranslationCache::remember(const Leaf &leaf, u32 va, Access type) {
    if (leaf.nc || (type == Access::Fetch && leaf.nx))
        return;
    u32 base = leaf.base | (leaf.large ? (va & 0xf000) : 0);
    // Only straightforward RAM pages on the host bus qualify. Even if
    // a soft switch is currently mapping RAM, the I/O area can change.
    if (base >= 0x1000000 || ((base & 0xf000) == 0xc000 && ((base >> 17) == 0 || (base >> 17) == 0x70)))
        return;
    auto &index = type == Access::Fetch ? fetch_pages : data_pages;
    index[va >> 12] = base | (leaf.supervisor ? 1 : 2) | (leaf.writable ? 4 : 0);
}
void TranslationCache::forget(Index &index, const Leaf &leaf) {
    if (!leaf.valid)
        return;
    const unsigned pages = leaf.large ? 16 : 1;
    const unsigned first = (leaf.tag >> 12) & ~(pages - 1);
    for (unsigned i = 0; i < pages; i++)
        if ((index[first + i] & 3) == (leaf.supervisor ? 1 : 2))
            index[first + i] = 0;
}
void TranslationCache::flush() {
    fetch_pages.fill(0);
    data_pages.fill(0);
    walk_clocks = 0;
    itlb = {};
    dtlb = {};
}
void TranslationCache::root(bool supervisor) {
    for (auto *t : {&itlb, &dtlb})
        for (auto &row : t->rows)
            if (row.supervisor == supervisor) {
                forget(t == &itlb ? fetch_pages : data_pages, row);
                row.valid = false;
            }
}
void TranslationCache::invalidate(u32 va) {
    for (auto *t : {&itlb, &dtlb})
        for (auto &row : t->rows)
            if (row.covers(va)) {
                forget(t == &itlb ? fetch_pages : data_pages, row);
                row.valid = false;
            }
}
Translation TranslationCache::translate(Bus &bus, const Control &c, u32 va, Access type) {
    va &= 0xffffff;
    const bool sup = c.priv & 1;
    auto fault = [&](unsigned cause) {
        throw Fault{va | (u32(cause | (sup ? 0 : 128) | (unsigned(type) << 4)) << 24)};
    };
    auto check = [&](bool w, bool nx) {
        if (type == Access::Write && !w)
            fault(2);
        if (type == Access::Fetch && nx)
            fault(3);
    };
    auto result = [&](u32 pa, bool nc) {
        auto kind = bus.region(pa);
        if (kind == Region::Hole)
            fault(4);
        return Translation{pa, nc || kind == Region::Device || (pa & 0xfffef000) == 0xe0c000};
    };
    if (!c.enabled)
        return result(va, false);
    auto &t = type == Access::Fetch ? itlb : dtlb;
    for (const Leaf &row : t.rows) {
        if (row.valid && row.supervisor == sup && row.covers(va)) {
            check(row.writable, row.nx);
            auto tr = result(row.base | (va & (row.large ? 65535 : 4095)), row.nc);
            if (!tr.uncached)
                remember(row, va, type);
            return tr;
        }
    }
    constexpr u32 V = 1u << 31, S = 1u << 30, W = 1u << 29, NC = 1u << 28, NX = 1u << 27;
    auto pte = [&](u32 addr) {
        walk_clocks += 8;
        u32 word = 0;
        for (unsigned i = 0; i < 4; i++) {
            if (bus.region(addr + i) != Region::Ram)
                fault(0x44);
            word |= u32(bus.read(addr + i)) << (8 * i);
        }
        if (!(word & V))
            fault(1);
        check(word & W, word & NX);
        return word;
    };
    u32 l1 = pte((sup ? c.supervisor : c.user) + ((va >> 16) * 4));
    bool large = l1 & S;
    u32 leaf = large ? l1 : pte(((l1 & 0x3ffffff) << 6) | ((va >> 10) & 60));
    Leaf entry{large ? leaf << 16 : leaf << 12,
               va,
               true,
               sup,
               large,
               bool(l1 & leaf & W),
               bool((l1 | leaf) & NX),
               bool((l1 | leaf) & NC)};
    auto out = result(entry.base | (va & (large ? 65535 : 4095)), entry.nc);
    if (!out.uncached)
        remember(entry, va, type);
    for (auto &row : t.rows)
        if (!row.valid) {
            row = entry;
            return out;
        }
    auto &victim = t.rows[t.next++ % 32];
    forget(type == Access::Fetch ? fetch_pages : data_pages, victim);
    victim = entry;
    return out;
}
} // namespace iix::gs2
