// Exercise the CPU through the live motherboard maps. Direct accesses must
// bypass virtual reads/writes and still observe a remap between two bytes.
#include "NClock.hpp"
#include "cpu.hpp"
#include "cpus/cpu_implementations.hpp"
#include "mmus/mmu_iigs.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

uint64_t debug_level = 0;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); std::exit(1); \
} } while (false)

template<class Board>
struct Probe : Board {
    using Board::Board;
    unsigned reads = 0, writes = 0;
    ReadRange get_read_range(uint32_t) override {
        CHECK(false && "CPU requested a read range");
        return {};
    }
    uint8_t read(uint32_t a) override {
        ++reads;
        return Board::read(a);
    }
    void write(uint32_t a, uint8_t v) override {
        ++writes;
        Board::write(a, v);
    }
};

static void start(cpu_state &s, MMU &mmu, NClock &clock) {
    s.cpun = createCPU(s.cpu_type, &clock);
    s.core = s.cpun.get();
    s.set_mmu(&mmu);
    s.reset();
    s._reset_pending = false;
    s.trace = false;
    s.full_pc = 0x8000;
    s.full_db = 0;
    s.a = s.x = s.y = s.d = 0;
    s.sp = 0x1ff;
    s.E = s.cpu_type != PROCESSOR_65816;
    s.p = s.E ? 0x34 : 0x04;
}

template<class Board>
static void check_apple_ii(Probe<Board> &mmu, processor_type type, uint8_t *rom_d000) {
    NClockII clock;
    mmu.set_clock(&clock);
    cpu_state cpu(type);
    start(cpu, mmu, clock);
    auto *ram = mmu.get_memory_base();
    const uint8_t program[] = {0xa9, 0x41, 0x8d, 0x00, 0x60, 0xad, 0x00, 0x60};
    std::memcpy(ram + 0x8000, program, sizeof(program));
    CHECK(cpu.core->execute_batch(&cpu, 3) == 3);
    CHECK(cpu.a == 0x41 && ram[0x6000] == 0x41 && !mmu.reads && !mmu.writes);
    CHECK(mmu.fast.read_pointer(0xd000) == rom_d000);
    CHECK(!mmu.fast.read_pointer(0xc100));

    // An observer must see opcode and operand fetches. Removing it restores
    // the current map, including changes made while it was active.
    unsigned count = 0;
    mmu.add_bus_observer(SLOT_2, [&](slot_bus_transfer_t &t) {
        CHECK(t.read && t.address == 0x8000 + count);
        ++count;
        return false;
    });
    cpu.full_pc = 0x8000;
    cpu.core->execute_next(&cpu);
    CHECK(count == 2 && mmu.reads == 2);
    mmu.map_page_read(0x61, ram + 0x7000, "split");
    mmu.remove_bus_observer(SLOT_2);
    CHECK(!mmu.fast.read_pointer(0x6000) && !mmu.fast.read_pointer(0x61ff));
    CHECK(mmu.fast.write_index(0x6000) == 0x6000);
    mmu.map_page_read(0x61, ram + 0x6100, "RAM");
    CHECK(mmu.fast.read_pointer(0x61ff) == ram + 0x61ff);
    cpu.full_pc = 0x8000;
    cpu.core->execute_next(&cpu);
    CHECK(mmu.reads == 2);
}

// Compare both ends of each 512-byte block against the existing 256-byte
// page tables. Auxiliary banks outside the built-in pair use the MMU.
static void check_iie_pages(MMU_IIe2 &e, uint8_t *rom) {
    NClockII clock;
    e.set_clock(&clock);
    e.install_ramworks();
    const auto base = reinterpret_cast<uintptr_t>(e.get_memory_base());
    for (unsigned bank : {0, 1, 127, 0}) {
        e.set_aux_bank(bank);
        for (unsigned sw = 0; sw < 64; ++sw) {
            e.set_80store(sw & 1);
            e.set_ramrd(sw & 2);
            e.set_ramwrt(sw & 4);
            e.set_altzp(sw & 8);
            e.set_page2(sw & 16);
            e.set_hires(sw & 32);
            for (unsigned lc = 0; lc < 8; ++lc) {
                e.ll.FF_BANK_1 = lc & 1;
                e.ll.FF_READ_ENABLE = !!(lc & 2);
                e.ll._FF_WRITE_ENABLE = !(lc & 4);
                e.compose_map(true);
                for (unsigned page = 0; page < 256; ++page) {
                    page_table_entry_t pte;
                    e.get_page_table_entry(page, &pte);
                    const auto a = (page << 8) + ((page & 1) ? 255 : 0);
                    const auto in_ram = [&](uint8_t *p) {
                        return (page & 0xf0) != 0xc0 &&
                               reinterpret_cast<uintptr_t>(p) - base < FastMemoryMap::pair_size;
                    };
                    const bool system_rom = page >= 0xd0 && pte.read_p == rom + ((page - 0xc0) << 8);
                    const bool direct = system_rom || in_ram(pte.read_p);
                    CHECK(e.fast.read_pointer(a) == (direct ? pte.read_p + (a & 255) : nullptr));
                    const auto w = e.fast.write_index(a);
                    CHECK((w < e.fast.ram_end) == in_ram(pte.write_p));
                    if (w < e.fast.ram_end) CHECK(e.fast.ram + w == pte.write_p + (a & 255));
                }
            }
        }
    }
}

// Check the composed rows against the FPI's ordinary page resolver and
// writes, including every combination of display shadow inhibit bits.
static void check_iigs_rows(MMU_IIgs &gs) {
    gs.reset(true);
    auto *ram = gs.get_memory_base();
    auto *video = gs.megaii->get_memory_base();
    constexpr unsigned switches[] = {0xc000, 0xc002, 0xc004, 0xc008, 0xc054, 0xc056};
    for (unsigned sw = 0; sw < 64; ++sw) {
        for (unsigned i = 0; i < 6; ++i) gs.write_c0xx(switches[i] + ((sw >> i) & 1), 0);
        for (unsigned lc = 0; lc < 8; ++lc) {
            gs.set_lc_bank1(lc & 1);
            gs.set_lc_read_enable(lc & 2);
            gs.set_lc_write_enable(!(lc & 4)); // active-low latch
            gs.bsr_map_memory();
            for (unsigned sh = 0; sh < 128; ++sh) {
                gs.set_shadow_register(sh);
                for (unsigned page = 0; page < 512; ++page) {
                    const auto a = (page << 8) + ((page & 1) ? 255 : 0);
                    const auto *p = gs.resolve_shadow_read_page(page >> 8, page & 255);
                    CHECK(gs.fast.read_pointer(a) == (p ? p + (a & 255) : nullptr));

                    const auto index = gs.fast.write_index(a);
                    const bool mirrored = index >= FastMemoryMap::mirror;
                    const auto w = mirrored ? index - FastMemoryMap::mirror : index;
                    const auto lo = a & 0xffff;
                    if (!(sh & SHADOW_INH_IOLC) && lo >= 0xc000 && (lo < 0xd000 || !(lc & 4))) {
                        CHECK(!mirrored && w >= gs.fast.ram_end);
                        continue; // Never trigger I/O during the comparison.
                    }
                    CHECK(w < FastMemoryMap::pair_size);
                    ram[w] = video[w] = 0;
                    gs.write(a, 0x96);
                    CHECK(ram[w] == 0x96 && video[w] == (mirrored ? 0x96 : 0));
                }
            }
        }
    }
}

struct SwitchClock : NClockIIgs {
    SwitchClock() : NClockIIgs(CLOCK_SET_US, CLOCK_2_8MHZ) {}
    MMU_IIgs *board = nullptr;
    uint64_t when = 0;
    uint16_t sw = 0;
    void slow_incr_cycles() override {
        NClockIIgs::slow_incr_cycles();
        if (get_cycles() == when) board->write_c0xx(sw, 0);
    }
};

static void check_iigs(unsigned rom_size) {
    std::vector<uint8_t> rom(rom_size);
    SwitchClock clock;
    MMU_IIe2 mega(256, 0x20000, rom.data() + rom_size - 0x4000, false);
    Probe<MMU_IIgs> gs(256, 0x40000, rom_size, rom.data(), &mega);
    clock.board = &gs;
    mega.set_clock(&clock);
    gs.init_map();
    gs.set_clock(&clock);
    CHECK(!mega.fast.ram);
    auto *ram = gs.get_memory_base();
    std::memset(ram, 0, gs.get_memory_size());
    cpu_state cpu(PROCESSOR_65816);
    start(cpu, gs, clock);

    // LDA $6000 and STA $6000 resolve the high byte after the clock event.
    // Run code in linear bank 2 so only the data address changes.
    const uint8_t program[] = {0xad, 0x00, 0x60, 0x8d, 0x00, 0x60};
    std::memcpy(ram + 0x28000, program, sizeof(program));
    cpu.full_pc = 0x28000;
    ram[0x6000] = 0x81;
    ram[0x16001] = 0x92;
    const auto *original_reads = gs.fast.low;
    const auto *original_writes = gs.fast.writes;
    clock.when = clock.get_cycles() + 4;
    clock.sw = 0xc003; // RAMRD
    cpu.core->execute_next(&cpu);
    CHECK(clock.get_cycles() == clock.when + 1 && cpu.a == 0x9281);
    CHECK(gs.fast.low != original_reads && gs.fast.writes == original_writes);
    clock.when += 5;
    clock.sw = 0xc005; // RAMWRT
    cpu.a = 0x3412;
    cpu.core->execute_next(&cpu);
    CHECK(clock.get_cycles() == clock.when + 1 && !gs.reads && !gs.writes);
    CHECK(ram[0x6000] == 0x12 && ram[0x6001] == 0);
    CHECK(ram[0x16000] == 0 && ram[0x16001] == 0x34);
    CHECK(gs.fast.writes != original_writes);

    // Inhibit only the first Mega II copy. Both bytes still reach fast AUX.
    auto *video = mega.get_memory_base();
    video[0x10400] = video[0x10401] = 0x77;
    unsigned count = 0;
    gs.add_bus_observer(SLOT_3, [&](slot_bus_transfer_t &t) {
        CHECK(!t.read && !t.m2b0 && t.address == 0x400 + count);
        t.driven = count++ == 0;
        return false;
    });
    ram[0x28005] = 0x04; // STA $0400
    cpu.full_pc = 0x28003;
    cpu.core->execute_next(&cpu);
    CHECK(count == 2 && ram[0x10400] == 0x12 && ram[0x10401] == 0x34);
    CHECK(video[0x10400] == 0x77 && video[0x10401] == 0x34);
    gs.remove_bus_observer(SLOT_3);
    gs.write_c0xx(0xc002, 0);
    gs.write_c0xx(0xc004, 0);
    CHECK(gs.fast.low == original_reads && gs.fast.writes == original_writes);

    // A 16-bit LDA must make two separate I/O cycles. Supply each byte
    // on the slot bus and check that the clock advanced between them.
    count = 0;
    uint64_t first_tick = 0;
    gs.add_bus_observer(SLOT_3, [&](slot_bus_transfer_t &t) {
        CHECK(t.read && t.address == 0xc000 + count);
        if (count == 0) first_tick = t.ticks;
        else CHECK(t.ticks == slot_bus_next_fall(first_tick));
        t.data = count++ == 0 ? 0x34 : 0x12;
        t.driven = true;
        return false;
    });
    ram[0x28002] = 0xc0; // LDA $C000
    cpu.full_pc = 0x28000;
    cpu.core->execute_next(&cpu);
    CHECK(count == 2 && cpu.a == 0x1234);
    gs.remove_bus_observer(SLOT_3);

    // SHADOW_ALL applies the same aux selection relative to each pair.
    gs.write_c0xx(0xc003, 0);
    gs.write_c0xx(0xc005, 0);
    CHECK(gs.fast.read_pointer(0x2a000) == ram + 0x2a000);
    gs.write(0xc036, SPEED_CPU | SPEED_SHADOW_ALL);
    CHECK(gs.fast.read_pointer(0xa000) == ram + 0x1a000);
    CHECK(gs.fast.read_pointer(0x2a000) == ram + 0x3a000);
    CHECK(gs.fast.write_index(0x2a000) == 0x3a000);
    gs.write(0xc036, SPEED_CPU);
    CHECK(gs.fast.read_pointer(0x2a000) == ram + 0x2a000);
    CHECK(gs.fast.write_index(0x2a000) == 0x2a000);
    gs.write_c0xx(0xc002, 0);
    gs.write_c0xx(0xc004, 0);

    // ROMs require individual clock requests except during free run.
    gs.set_lc_read_enable(false);
    auto *ff = rom.data() + rom_size - 0x10000;
    CHECK(!gs.fast.read_pointer(0xffd000) && !gs.fast.read_pointer(0xd000));
    clock.set_clock_mode(CLOCK_FREE_RUN);
    CHECK(gs.fast.read_pointer(0xffd000) == ff + 0xd000);
    CHECK(gs.fast.read_pointer(0xd000) == ff + 0xd000);
    gs.read(0xc028);
    const unsigned offset = rom_size == 0x20000 ? 0x9000 : 0xd000;
    CHECK(gs.fast.read_pointer(0xd000) == ff + offset);

    // Unlike RAM, the LC ROM stays fixed for every shadowed bank pair.
    ff[offset] = 0xab;
    ff[offset + 1] = 0xcd;
    const uint8_t load_rom[] = {0xaf, 0x00, 0xd0, 0x02}; // LDA $02D000
    std::memcpy(ram + 0x28000, load_rom, sizeof(load_rom));
    gs.write(0xc036, SPEED_CPU | SPEED_SHADOW_ALL);
    cpu.full_pc = 0x28000;
    gs.reads = 0;
    cpu.core->execute_next(&cpu);
    CHECK(cpu.a == 0xcdab && !gs.reads);
    clock.set_clock_mode(CLOCK_2_8MHZ);
    CHECK(!gs.fast.read_pointer(0xffd000) && !gs.fast.read_pointer(0xd000));
    check_iigs_rows(gs);
}

int main() {
    std::vector<uint8_t> rom(0x4000);
    Probe<MMU_II> ii(256, 0xc000, rom.data());
    check_apple_ii(ii, PROCESSOR_6502, rom.data());
    Probe<MMU_IIe2> iie(256, 0x20000, rom.data());
    check_apple_ii(iie, PROCESSOR_65C02, rom.data() + 0x1000);
    check_iie_pages(iie, rom.data());
    check_iigs(0x20000);
    check_iigs(0x40000);
}
