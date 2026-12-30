/*
 *   Slot cards that watch the bus (MMU::add_bus_observer) or take it with DMA
 *   (MMU::assert_dma), tested with fake cards on a IIe and a IIgs. Every card
 *   must see every bus cycle. A card can hold RDY low, supply the byte of a
 *   read and keep a write from memory. Only slots with M2B0 get that signal.
 */

#include "NClock.hpp"
#include "cpu.hpp"
#include "cpus/cpu_implementations.hpp"
#include "mmus/iigs_memory.hpp"
#include "mmus/mmu_iie2.hpp"
#include "mmus/mmu_iigs.hpp"

#include <array>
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

// Test card that records every bus cycle it sees and holds RDY low for the
// first `hold` cycles. byte: answer every read with this byte. inhibit: keep
// every write from the Apple's memory. look_at: address to read from inside the
// observer, into looked.
struct Card {
    MMU &mmu;
    NClock &clock;
    SlotType_t slot;
    unsigned hold = 0;
    int byte = -1;
    bool inhibit = false;
    int look_at = -1;
    int looked = -1;
    std::vector<slot_bus_transfer_t> seen;

    Card(MMU &mmu, NClock &clock, SlotType_t slot) : mmu(mmu), clock(clock), slot(slot) {
        mmu.add_bus_observer(slot, [this](slot_bus_transfer_t &transfer) { return observe(transfer); });
    }
    ~Card() { mmu.remove_bus_observer(slot); }

    bool observe(slot_bus_transfer_t &transfer) {
        // Observers must run before the clock reaches the end of the cycle.
        CHECK(transfer.inspect || clock.get_c14m() < transfer.ticks);
        seen.push_back(transfer);
        if (look_at >= 0) looked = mmu.read(look_at);
        if (transfer.read && byte >= 0) {
            transfer.data = uint8_t(byte);
            transfer.driven = true;
        }
        if (!transfer.read && inhibit) transfer.driven = true;
        return seen.size() <= hold;
    }

    // True if the card got this many back-to-back bus cycles. first is the end
    // of the first one.
    bool got(uint64_t first, unsigned cycles) const {
        if (seen.size() != cycles) return false;
        for (unsigned i = 0; i < cycles; ++i)
            if (seen[i].ticks != fall_after(first, i)) return false;
        return true;
    }
};

// Write a byte while each card holds RDY low for its number of cycles. Returns
// the end of the first cycle.
static uint64_t write_held(MMU &mmu, NClock &clock, Card &a, Card &b, unsigned hold_a, unsigned hold_b) {
    a.seen.clear();
    b.seen.clear();
    a.hold = hold_a;
    b.hold = hold_b;
    mmu.write(0x2000, 0xa5);
    const uint64_t now = clock.get_c14m();
    clock.incr_cycles(); // done by the CPU core after each access
    for (const Card *card : {&a, &b})
        for (const auto &transfer : card->seen)
            CHECK(transfer.address == 0x2000 && transfer.data == 0xa5 && !transfer.read && !transfer.inspect);
    CHECK(!a.seen.empty() && !b.seen.empty() && a.seen[0].ticks == b.seen[0].ticks);
    const uint64_t first = a.seen[0].ticks;
    // Clock must be in the bus cycle where the last card releases RDY.
    const uint64_t last = fall_after(first, std::max(hold_a, hold_b));
    CHECK(now < last && slot_bus_cycle_end(now) >= last);
    return first;
}

// Soft switch that records the time of each access.
static constexpr uint16_t SWITCH = 0xc0c0;
static NClock *switch_clock;
static std::vector<uint64_t> switches;
static void add_switch(MMU_II &mmu) {
    mmu.set_C0XX_write_handler(SWITCH, {[](void *, uint32_t, uint8_t) { switches.push_back(switch_clock->get_c14m()); }, nullptr});
    mmu.set_C0XX_read_handler(SWITCH, {[](void *, uint32_t) -> uint8_t { switches.push_back(switch_clock->get_c14m()); return 0; }, nullptr});
}

// screen maps to $2000 in slot bus RAM. On a IIgs, $00/2000 would read fast
// RAM.
static void check_cards(MMU &mmu, NClock &clock, uint32_t screen) {
    Card b(mmu, clock, SLOT_5);
    {
        Card a(mmu, clock, SLOT_3);
        // A line's last bus cycle is longer. 130 accesses put it in every part
        // of a hold.
        for (int i = 0; i < 130; ++i) {
            // A card also sees cycles that only the other card holds.
            for (const auto &[hold_a, hold_b] : std::vector<std::pair<unsigned, unsigned>>{{0, 0}, {3, 0}, {0, 3}, {1, 3}}) {
                const uint64_t first = write_held(mmu, clock, a, b, hold_a, hold_b);
                const unsigned cycles = 1 + std::max(hold_a, hold_b);
                CHECK(a.got(first, cycles) && b.got(first, cycles));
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
        // Card a keeps a write from memory, even while card b holds the access.
        for (const unsigned hold : {0, 3}) {
            write_held(mmu, clock, a, b, 0, hold);
            CHECK(mmu.read(screen) == 0xa5);
            a.inhibit = true;
            a.seen.clear();
            b.seen.clear();
            mmu.write(0x2000, 0x11);
            clock.incr_cycles();
            a.inhibit = false;
            CHECK(b.seen.size() == 1 + hold && b.seen[0].data == 0x11);
            CHECK(mmu.read(screen) == 0xa5);
        }
        // Card b still holds each access for 3 cycles. A soft switch is hit in
        // every one, including the first.
        switch_clock = &clock;
        for (const bool read : {false, true}) {
            unsigned held_cycles = 0;
            mmu.set_held_cycle_handler([&] { ++held_cycles; });
            switches.clear();
            b.seen.clear();
            if (read) mmu.read(SWITCH);
            else mmu.write(SWITCH, 0);
            clock.incr_cycles();
            mmu.set_held_cycle_handler({});
            // At 2.8 MHz, more than one CPU cycle fits in a bus cycle.
            CHECK(held_cycles >= b.hold && switches.size() == held_cycles + 1);
            const uint64_t first = b.seen[0].ticks, last = fall_after(first, b.hold);
            CHECK(switches.front() < first);
            CHECK(switches.back() < last && slot_bus_cycle_end(switches.back()) >= last);
        }
        b.hold = 0;
        switches.clear();
        a.inhibit = true;
        mmu.write(SWITCH, 0);
        clock.incr_cycles();
        a.inhibit = false;
        CHECK(switches.size() == 1);
        // Cards can tell CPU accesses from card accesses, and RDY doesn't stop
        // a card's access.
        a.seen.clear();
        b.seen.clear();
        const uint64_t dma_start = clock.get_c14m();
        b.hold = 3;
        {
            MMUAccess dma(&mmu, MMU::accessor_t::CARD);
            mmu.write(0x2000, 0x22);
        }
        b.hold = 0;
        CHECK(clock.get_c14m() == dma_start);
        CHECK(a.seen.size() == 1 && a.seen[0].dma && b.seen.size() == 1 && b.seen[0].dma);
        CHECK(mmu.read(screen) == 0x22 && !a.seen[1].dma);
        // A card with the bus makes one bus cycle per access. Another card's
        // RDY adds no cycles, not even to the cycle given to the CPU.
        for (const unsigned hold : {0, 3}) {
            mmu.set_dma_handler(SLOT_6, [&] {
                b.seen.clear();
                mmu.dma_write_memory(0x2000, 0x44);
                CHECK(b.seen.back().dma && mmu.dma_read_memory(0x2000) == 0x44);
                b.seen.clear();
                mmu.dma_refresh_cpu();
                CHECK(!b.seen[0].dma && b.seen[0].read && b.seen[0].address == 0x3000);
                mmu.deassert_dma(SLOT_6);
            });
            b.hold = hold;
            const uint64_t before = clock.get_cycles();
            mmu.assert_dma(SLOT_6);
            mmu.run_dma(screen + 0x1000);
            CHECK(clock.get_cycles() == before + 3 && mmu.read(screen) == 0x44);
        }
        b.hold = 0;
        // A read by an observer is not a new bus cycle for the cards.
        a.seen.clear();
        b.seen.clear();
        a.look_at = int(screen);
        mmu.read(screen + 0x1000);
        a.look_at = -1;
        CHECK(a.looked == 0x44 && a.seen.size() == 1 && b.seen.size() == 1);
        // Debugger gets the byte supplied by the card, and no time passes.
        b.byte = 0x3c;
        b.hold = 2;
        b.seen.clear();
        const uint64_t now = clock.get_c14m();
        {
            MMUAccess debug_access(&mmu, MMU::accessor_t::DEBUGGER);
            CHECK(mmu.read(0xc0b0) == 0x3c);
        }
        CHECK(b.seen.size() == 1 && b.seen[0].inspect && clock.get_c14m() == now);
        b.byte = -1;
        b.hold = 0;
    }
    // With card a removed, card b still sees every cycle.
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

// A hold must end the CPU batch after its instruction, because the batch limit
// (NClock::max_safe_batch_insns()) doesn't account for holds.
static void check_batch(MMU_IIgs &mmu, NClockIIgs &clock) {
    const std::vector<std::vector<uint8_t>> held_instructions = {
        {0x8d, 0xb0, 0xc0},       // STA $C0B0
        {0x8f, 0x00, 0x20, 0xe0}, // STA $E02000
        {0xaf, 0x00, 0x20, 0xe0}, // LDA $E02000
    };
    cpu_state cpu(PROCESSOR_65816);
    cpu.cpun = createCPU(PROCESSOR_65816, &clock);
    cpu.core = cpu.cpun.get();
    cpu.set_mmu(&mmu);
    cpu.reset();
    cpu._reset_pending = false;
    Card card(mmu, clock, SLOT_3);
    for (const unsigned hold : {0u, 1u, 40u}) {
        for (const auto &instruction : held_instructions) {
            uint32_t address = 0x800;
            for (const uint8_t byte : instruction) mmu.write(address++, byte);
            while (address < 0xa00) mmu.write(address++, 0xea); // NOP
            cpu.E = 0;
            cpu.p = 0x30;
            cpu.db = 0;
            cpu.full_pc = 0x800;
            card.seen.clear();
            card.hold = hold;
            CHECK(cpu.cpun->execute_batch(&cpu, 128) == (hold ? 1 : 128));
            CHECK(card.seen.size() == 1 + hold);
        }
    }
    mmu.set_cpu_handlers(nullptr, nullptr);
}

// Card that copies 16 bytes with DMA, one byte per handler call.
static std::vector<SlotType_t> turns;
struct CopyCard {
    MMU &mmu;
    SlotType_t slot;
    uint16_t from = 0x0400, to = 0x0500;
    int left = 0;
    std::function<void()> each_turn;

    CopyCard(MMU &mmu, SlotType_t slot) : mmu(mmu), slot(slot) {
        mmu.set_dma_handler(slot, [this] { turn(); });
    }
    ~CopyCard() { mmu.set_dma_handler(slot, nullptr); }
    void start() {
        from = 0x0400;
        to = 0x0500;
        left = 16;
        mmu.assert_dma(slot);
    }
    void turn() {
        turns.push_back(slot);
        mmu.dma_write_memory(to++, mmu.dma_read_memory(from++));
        if (!--left) mmu.deassert_dma(slot);
        if (each_turn) each_turn();
    }
};

// Writing $C0D0 starts the card in slot 5, writing $C0D1 starts both cards.
static std::array<CopyCard *, 2> copy_cards;
static void add_copy_registers(MMU_II &mmu) {
    mmu.set_C0XX_write_handler(0xc0d0, {[](void *, uint32_t, uint8_t) { copy_cards[0]->start(); }, nullptr});
    mmu.set_C0XX_write_handler(0xc0d1, {[](void *, uint32_t, uint8_t) { for (CopyCard *card : copy_cards) card->start(); }, nullptr});
}

static void check_dma(MMU &mmu, NClock &clock, processor_type type) {
    cpu_state cpu(type);
    cpu.cpun = createCPU(type, &clock);
    cpu.core = cpu.cpun.get();
    // Connect with a request already pending. A second requester must
    // keep /DMA asserted until the last slot releases the bus.
    mmu.assert_dma(SLOT_5);
    cpu.set_mmu(&mmu);
    CHECK(cpu.dma_asserted);
    mmu.assert_dma(SLOT_2);
    mmu.deassert_dma(SLOT_5);
    CHECK(cpu.dma_asserted);
    mmu.deassert_dma(SLOT_2);
    CHECK(!cpu.dma_asserted);
    cpu.trace = false;
    CopyCard low(mmu, SLOT_2), high(mmu, SLOT_5);
    copy_cards = {&high, &low};
    const std::vector<SlotType_t> low_turns(16, SLOT_2), high_turns(16, SLOT_5);
    auto both = [](std::vector<SlotType_t> first, const std::vector<SlotType_t> &next) {
        first.insert(first.end(), next.begin(), next.end());
        return first;
    };
    // Program: STA $C0xx (reg), LDA #$01, STA $0600, JMP to itself.
    auto prepare = [&](uint8_t reg) {
        const uint8_t program[] = {0x8d, reg, 0xc0, 0xa9, 0x01, 0x8d, 0x00, 0x06, 0x4c, 0x08, 0x03};
        for (size_t i = 0; i < sizeof program; ++i) mmu.write(0x0300 + i, program[i]);
        for (int i = 0; i < 16; ++i) {
            mmu.write(0x0400 + i, 0x80 + i);
            mmu.write(0x0500 + i, 0);
        }
        mmu.write(0x0600, 0);
        cpu.reset();
        cpu._reset_pending = false;
        cpu.full_pc = 0x0300;
        turns.clear();
    };
    auto copied = [&] {
        for (int i = 0; i < 16; ++i) if (mmu.read(0x0500 + i) != 0x80 + i) return false;
        return true;
    };
    // Alternate clock events and CPU batches, like the frame loop.
    auto run = [&] {
        for (int i = 0; i < 100; ++i) {
            clock.process_due();
            cpu.cpun->execute_batch(&cpu, clock.max_safe_batch_insns(128));
        }
    };

    // A card gets the bus right after the write that starts it. After its last
    // cycle, the CPU continues with its next instruction.
    prepare(0xd0);
    CHECK(cpu.cpun->execute_batch(&cpu, 128) == 1 && turns.empty() && cpu.pc == 0x0303);
    const uint64_t start = clock.get_cycles(), ticks = clock.get_c14m();
    for (int i = 0; i < 16; ++i) {
        CHECK(cpu.dma_asserted && mmu.dma_asserted(SLOT_5));
        CHECK(cpu.cpun->execute_batch(&cpu, 128) == 1);
    }
    CHECK(turns == high_turns && copied());
    CHECK(clock.get_cycles() == start + 32 && cpu.pc == 0x0303 && mmu.read(0x0600) == 0);
    // All 32 cycles of the card are 1 MHz bus cycles, at every IIgs speed.
    if (type == PROCESSOR_65816) CHECK(slot_bus_cycle_end(ticks) + 31 * 14 <= clock.get_c14m() + 14
                                       && clock.get_c14m() <= ticks + 33 * 14 + 2);
    CHECK(!cpu.dma_asserted && !mmu.dma_asserted());
    run();
    CHECK(cpu.pc == 0x0308 && mmu.read(0x0600) == 1);

    // If two cards ask for the bus at the same time, the lower slot goes first.
    prepare(0xd1);
    run();
    CHECK(turns == both(low_turns, high_turns) && cpu.pc == 0x0308);

    // A card that has the bus keeps it, even if a card in a lower slot asks for
    // it.
    prepare(0xd0);
    high.each_turn = [&] { if (high.left == 12) low.start(); };
    run();
    high.each_turn = nullptr;
    CHECK(turns == both(high_turns, low_turns) && cpu.pc == 0x0308);

    // A card can also ask for the bus from a clock event, or from its observer
    // when it sees an address. Either way the CPU stops after its current
    // instruction.
    prepare(0x00);
    clock.c14m.schedule_after(C14mTicks{300}, [](uint64_t, void *card) { static_cast<CopyCard *>(card)->start(); }, 1, &low);
    run();
    CHECK(turns == low_turns && copied() && cpu.pc == 0x0308);
    prepare(0x00);
    mmu.write(0x0306, 0x20); // STA $2000
    mmu.write(0x0307, type == PROCESSOR_65816 ? 0xc1 : 0x20);
    mmu.add_bus_observer(SLOT_6, [&](slot_bus_transfer_t &transfer) {
        if (!transfer.read && !transfer.dma && transfer.address != 0xc000) low.start();
        return false;
    });
    CHECK(cpu.cpun->execute_batch(&cpu, 128) == 3 && turns.empty() && cpu.pc == 0x0308);
    mmu.remove_bus_observer(SLOT_6);
    run();
    CHECK(turns == low_turns && copied());

    // A reset during a DMA handler call must wait until the call ends
    // (cpu_state::after_batch).
    prepare(0xd0);
    bool reset = false;
    high.each_turn = [&] {
        if (high.left != 8) return;
        cpu.after_batch([&] {
            CHECK(!cpu.batch_exit && turns.size() == 8);
            cpu.reset();
            mmu.deassert_dma(SLOT_5);
        });
        cpu.after_batch([&] {
            CHECK(!cpu.dma_asserted && !mmu.dma_asserted());
            reset = true;
        });
        CHECK(!reset && cpu.dma_asserted && mmu.dma_asserted());
    };
    // Stop at the reset boundary. The blank ROM vectors to randomized RAM.
    CHECK(cpu.cpun->execute_batch(&cpu, 128) == 1 && cpu.dma_asserted);
    for (int i = 0; i < 8; ++i) {
        clock.process_due();
        CHECK(cpu.dma_asserted && cpu.cpun->execute_batch(&cpu, 128) == 1);
    }
    CHECK(reset && turns.size() == 8 && !cpu.dma_asserted && !mmu.dma_asserted());
    mmu.set_cpu_handlers(nullptr, nullptr);
}

int main() {
    {
        std::vector<uint8_t> rom(16 * 1024);
        MMU_IIe2 mmu(256, 128 * 1024, rom.data());
        // Only changes to the combined line should reach the CPU.
        std::vector<bool> levels;
        mmu.set_cpu_handlers(nullptr, [&](bool level) { levels.push_back(level); });
        mmu.assert_dma(SLOT_2);
        mmu.assert_dma(SLOT_2);
        mmu.assert_dma(SLOT_5);
        mmu.deassert_dma(SLOT_2);
        mmu.deassert_dma(SLOT_5);
        mmu.deassert_dma(SLOT_5);
        CHECK(levels == std::vector<bool>({false, true, false}));
        mmu.set_cpu_handlers(nullptr, nullptr);

        add_switch(mmu);
        add_copy_registers(mmu);
        for (const auto mode : {CLOCK_1_024MHZ, CLOCK_2_8MHZ}) {
            NClockII clock(CLOCK_SET_US, mode);
            mmu.set_clock(&clock);
            check_cards(mmu, clock, 0x2000);
            check_dma(mmu, clock, PROCESSOR_65C02);
        }
        CHECK(mmu.get_read_range(0x2000).ptr != nullptr);
    }
    for (const size_t rom_size : {128 * 1024, 256 * 1024}) {
        std::vector<uint8_t> rom(rom_size);
        MMU_IIe2 megaii(256, 128 * 1024, rom.data() + rom_size - 0x4000, false);
        add_switch(megaii);
        add_copy_registers(megaii);
        MMU_IIgs mmu(256, int(iigs_memory::fast_ram_bytes(rom_size)), uint32_t(rom_size), rom.data(), &megaii);
        mmu.init_map();
        NClockIIgs clock;
        mmu.set_clock(&clock);
        check_cards(mmu, clock, 0xe02000);
        // A slot has only 16 address lines, so $C037 supplies the bank of a
        // card's access.
        mmu.write(0xe0c037, 0xe1);
        mmu.dma_write_memory(0x2000, 0x77);
        CHECK(mmu.read(0xe12000) == 0x77 && mmu.read(0xe0c037) == 0xe1);
        mmu.write(0xe0c037, 0);
        // At every CPU speed, each of these takes one 1 MHz bus cycle: write
        // and read of fast RAM, read of ROM, and the cycle given to the CPU.
        for (const auto mode : {CLOCK_FREE_RUN, CLOCK_1_024MHZ, CLOCK_2_8MHZ}) {
            clock.set_clock_mode(mode);
            const uint64_t start = clock.get_c14m();
            mmu.dma_write_memory(0x1000, 0x12);
            CHECK(mmu.dma_read_memory(0x1000) == 0x12);
            mmu.dma_read_memory(0xf800);
            mmu.dma_refresh_cpu();
            CHECK(clock.get_c14m() == start + 4 * 14);
            check_dma(mmu, clock, PROCESSOR_65816);
        }
        // ROM 01 has M2B0 only in slot 3, ROM 03 in slots 1-6.
        if (mmu.is_rom03_machine()) check_m2b0(mmu, clock, SLOT_4, SLOT_7);
        else check_m2b0(mmu, clock, SLOT_3, SLOT_4);
        check_batch(mmu, clock);
    }
    std::printf("slot bus observers OK\n");
    return 0;
}
