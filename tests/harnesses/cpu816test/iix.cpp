// Use only the public C++17 factory and the normal GS2 batch interface.
#include "cpus/65816x/factory.hpp"
#include "cpu.hpp"
#include <algorithm>
#include <cstdio>
#include <vector>

uint64_t debug_level = 0;

int main() {
    NClock clock;
    MMU map(256, 65536);
    std::vector<uint8_t> ram(4 * 65536);
    for (unsigned bank = 0; bank < 4; ++bank)
        map.map_page_both(bank, ram.data() + bank * 65536, "RAM");
    map.set_clock(&clock);
    cpu_state cpu(PROCESSOR_65816, 64);
    cpu.set_processor(PROCESSOR_65816);
    cpu.set_mmu(&map);
    cpu.cpun = iix::gs2::create65816X(&clock);
    cpu.core = cpu.cpun.get();
    cpu.trace = false;
    auto run = [&](int steps) {
        while (steps) {
            clock.process_due();
            int limit = clock.max_safe_batch_insns(std::min(128, steps));
            int done = cpu.core->execute_batch(&cpu, limit);
            if (done < 1 || done > limit || cpu.clock_stopped)
                return false;
            steps -= done;
        }
        return true;
    };

    // Three writable 64 KiB leaves. Virtual bank 02 writes to physical 03.
    ram[0x1003] = ram[0x1007] = ram[0x100b] = 0xe0;
    ram[0x1004] = 1;
    ram[0x1008] = 3;
    ram[0xfffd] = 0x80;
    const uint8_t program[] = {
        0x18, 0xfb, 0xc2, 0x30,             // Native, 16-bit A/X/Y
        0xa9, 0, 0x12, 0x42, 0xc1,         // LDA #$1200, CPUID
        0xa2, 0, 0, 0xa9, 0, 0x10,         // X:A = $00001000
        0x42, 0xc5, 0x42, 0xc0, 0x42, 0xc2 // Set supervisor root, ENHN, MMUE
    };
    std::copy_n(program, sizeof(program), &ram[0x8000]);
    cpu.reset();
    cpu.core->execute_next(&cpu);
    if (!run(5) || cpu.a != 0x121f || !run(5) || cpu.full_pc != 0x8000 + sizeof(program)) {
        std::puts("65816X initialization or CPUID failed");
        return 1;
    }

    constexpr int size = 1024;
    for (int i = 0; i < size; ++i)
        ram[0x14000 + i] = uint8_t((i * 103) ^ (i >> 5));
    for (bool reverse : {false, true}) {
        ram[0x8100] = reverse ? 0x44 : 0x54;
        ram[0x8101] = 2;
        ram[0x8102] = 1;
        for (bool warm : {false, true}) {
            std::fill_n(&ram[0x36000], size, 0);
            cpu.full_pc = 0x8100;
            cpu.a = size - 1;
            cpu.x = reverse ? 0x43ff : 0x4000;
            cpu.y = reverse ? 0x63ff : 0x6000;
            const auto start = clock.get_cycles();
            if (!run(size / 2) || cpu.full_pc != 0x8103 || cpu.a != 0xffff || cpu.db != 2 ||
                cpu.x != (reverse ? 0x3fff : 0x4400) || cpu.y != (reverse ? 0x5fff : 0x6400) ||
                !std::equal(&ram[0x14000], &ram[0x14000 + size], &ram[0x36000]) ||
                !std::all_of(&ram[0x26000], &ram[0x26000 + size], [](uint8_t v) { return v == 0; }) ||
                (warm && clock.get_cycles() - start != size / 2)) {
                std::printf("Translated %s failed on the %s pass\n", reverse ? "MVP" : "MVN",
                            warm ? "warm" : "first");
                return 1;
            }
        }
    }
    std::puts("CPUID and remapped MVN/MVP passed, 1024 warm bytes in 512 clocks each");
}
