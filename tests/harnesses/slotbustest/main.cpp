/*
 *   Slot cards that watch the slot bus of one machine together (MMU::
 *   add_bus_observer): each one gets each access, they share RDY, M2B0 goes to
 *   the slots that have it, and a card can go without the others.
 */

#include "NClock.hpp"
#include "mmus/iigs_memory.hpp"
#include "mmus/mmu_iie2.hpp"
#include "mmus/mmu_iigs.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

uint64_t debug_level = 0;

#define CHECK(condition) \
    do { if (!(condition)) { std::printf("line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (0)

static uint64_t fall_after(uint64_t fall, unsigned periods) {
    while (periods--) fall = slot_bus_next_fall(fall);
    return fall;
}

// A card that records the accesses it gets. It holds the first cycle of an
// access for some bus periods, and can supply the byte of a read.
struct Card {
    MMU &mmu;
    NClock &clock;
    SlotType_t slot;
    unsigned hold = 0;
    bool ask_for_time = false;
    int byte = -1;
    std::vector<slot_bus_transfer_t> seen;

    Card(MMU &mmu, NClock &clock, SlotType_t slot) : mmu(mmu), clock(clock), slot(slot) {
        mmu.add_bus_observer(slot, [this](slot_bus_transfer_t &transfer) { return observe(transfer); });
    }
    ~Card() { mmu.remove_bus_observer(slot); }

    uint64_t observe(slot_bus_transfer_t &transfer) {
        // A card gets a cycle before the Apple's time reaches its end.
        CHECK(transfer.inspect || clock.get_c14m() < transfer.ticks);
        seen.push_back(transfer);
        if (transfer.read && byte >= 0) {
            transfer.data = uint8_t(byte);
            transfer.driven = true;
        }
        if (seen.size() > 1) return 0;
        const uint64_t end = fall_after(transfer.ticks, hold);
        if (ask_for_time && hold) mmu.advance_bus_hold(end);
        return end - transfer.ticks;
    }

    // It got these bus periods of the access, counted from the first one.
    bool got(uint64_t first, const std::vector<unsigned> &periods) const {
        if (seen.size() != periods.size()) return false;
        for (size_t i = 0; i < periods.size(); ++i)
            if (seen[i].ticks != fall_after(first, periods[i])) return false;
        return true;
    }
};

// Write with these holds, in bus periods. Returns the end of the first period.
static uint64_t write_held(MMU &mmu, NClock &clock, Card &a, Card &b, unsigned hold_a, unsigned hold_b) {
    a.seen.clear();
    b.seen.clear();
    a.hold = hold_a;
    b.hold = hold_b;
    mmu.write(0x2000, 0xa5);
    const uint64_t now = clock.get_c14m();
    clock.incr_cycles(); // the CPU's own step
    for (const Card *card : {&a, &b})
        for (const auto &transfer : card->seen)
            CHECK(transfer.address == 0x2000 && transfer.data == 0xa5 && !transfer.read && !transfer.inspect);
    CHECK(!a.seen.empty() && !b.seen.empty() && a.seen[0].ticks == b.seen[0].ticks);
    const uint64_t first = a.seen[0].ticks;
    // The CPU is in the bus period in which the last card lets go of RDY.
    const uint64_t last = fall_after(first, std::max(hold_a, hold_b));
    CHECK(now < last && slot_bus_cycle_end(now) >= last);
    return first;
}

static void check_cards(MMU &mmu, NClock &clock) {
    Card b(mmu, clock, SLOT_5);
    {
        Card a(mmu, clock, SLOT_3);
        for (const bool ask : {false, true}) {
            a.ask_for_time = b.ask_for_time = ask;
            // Enough accesses to meet the long bus period of a line at each place.
            for (int i = 0; i < 130; ++i) {
                uint64_t first = write_held(mmu, clock, a, b, 0, 0);
                CHECK(a.got(first, {0}) && b.got(first, {0}));
                // A card gets the cycles that another card makes the CPU repeat.
                first = write_held(mmu, clock, a, b, 3, 0);
                CHECK(a.got(first, {0}) && b.got(first, {0, 1, 2, 3}));
                first = write_held(mmu, clock, a, b, 0, 3);
                CHECK(a.got(first, {0, 1, 2, 3}) && b.got(first, {0}));
                // Its own hold covers the first of them.
                first = write_held(mmu, clock, a, b, 1, 3);
                CHECK(a.got(first, {0, 2, 3}) && b.got(first, {0}));
            }
        }
        // One card supplies the byte of a read.
        a.hold = b.hold = 0;
        for (Card *card : {&a, &b}) {
            card->byte = 0x5a;
            CHECK(mmu.read(0xc0b0) == 0x5a);
            clock.incr_cycles();
            card->byte = -1;
        }
        // The debugger shows the same byte, and no time passes.
        b.ask_for_time = false;
        b.byte = 0x3c;
        b.hold = 2;
        b.seen.clear();
        const uint64_t now = clock.get_c14m();
        {
            MMUDebugAccess debug_access(&mmu);
            CHECK(mmu.read(0xc0b0) == 0x3c);
        }
        CHECK(b.seen.size() == 1 && b.seen[0].inspect && clock.get_c14m() == now);
        b.byte = -1;
        b.hold = 0;
    }
    // Card a is gone; card b still watches.
    b.seen.clear();
    mmu.write(0x2000, 1);
    CHECK(b.seen.size() == 1);
    clock.incr_cycles();
}

static void check_m2b0(MMU &mmu, NClock &clock, SlotType_t with, SlotType_t without) {
    Card a(mmu, clock, with), b(mmu, clock, without);
    mmu.write(0xe12000, 1);
    CHECK(a.seen.size() == 1 && a.seen[0].m2b0);
    CHECK(b.seen.size() == 1 && !b.seen[0].m2b0);
    mmu.write(0xe02000, 1);
    CHECK(a.seen.size() == 2 && !a.seen[1].m2b0);
}

int main() {
    {
        std::vector<uint8_t> rom(16 * 1024);
        MMU_IIe2 mmu(256, 128 * 1024, rom.data());
        for (const auto mode : {CLOCK_1_024MHZ, CLOCK_2_8MHZ}) {
            NClockII clock(CLOCK_SET_US, mode);
            mmu.set_clock(&clock);
            check_cards(mmu, clock);
        }
        CHECK(mmu.get_read_range(0x2000).ptr != nullptr);
    }
    for (const size_t rom_size : {128 * 1024, 256 * 1024}) {
        std::vector<uint8_t> rom(rom_size);
        MMU_IIe2 megaii(256, 128 * 1024, rom.data() + rom_size - 0x4000, false);
        MMU_IIgs mmu(256, int(iigs_memory::fast_ram_bytes(rom_size)), uint32_t(rom_size), rom.data(), &megaii);
        mmu.init_map();
        NClockIIgs clock;
        mmu.set_clock(&clock);
        check_cards(mmu, clock);
        // ROM 01 has M2B0 only in slot 3, ROM 03 in slots 1 to 6.
        if (mmu.is_rom03_machine()) check_m2b0(mmu, clock, SLOT_4, SLOT_7);
        else check_m2b0(mmu, clock, SLOT_3, SLOT_4);
    }
    std::printf("slot bus observers OK\n");
    return 0;
}
