#pragma once

#include <array>
#include <cstdint>

// Feature markers for harnesses that also build against older MMUs.
#define GS2_FAST_MEMORY_MAP 1
#define GS2_FMM_POINTERS 1

class MMU;

// CPU view of side-effect-free RAM and ROM. Owned and published by the MMU on the
// emulation thread. Look up each byte afresh, even in the middle of a word.
// Each 128K bank pair shares one 256-entry row per direction. Reads
// add the guest address to a host base. Writes use signed RAM offsets.
struct FastMemoryMap {
    static constexpr uint32_t shift = 9;
    static constexpr uint32_t slots = 256;
    static constexpr uint32_t pair_size = slots << shift;
    // A 24-bit guest address plus a slow or mirror tag is outside RAM.
    // Subtracting mirror recovers the RAM index only for mirrored writes.
    static constexpr int32_t slow = 0x1000000; // outside even a full 24-bit RAM
    static constexpr int32_t mirror = 0x2000000; // translated, still needs a bus operation
    using Row = std::array<int32_t, slots>;
    static inline constexpr Row identity{};

    uint8_t *ram = nullptr;
    const int32_t *writes = identity.data();
    uint32_t mapped_end = 0;  // exclusive, upper installed banks are linear
    uint32_t ram_end = 0;     // zero disables the view

    // IIgs-only aliases to the MMU's ROM mappings in free-run mode.
    // The CPU does not remember a previous address or translation.
    bool direct_rom = false;
    const uint8_t *lc_rom = nullptr;
    void (*shadow_store)(MMU *, uint32_t guest, uint32_t translated, uint8_t) = nullptr;

    // Low holds 512-byte blocks in the first pair, also used with a pair
    // offset for SHADOW_ALL. High holds linear 64 KiB banks and system ROM.
    // Zero delegates a read to the MMU's ordinary bus methods.
    using Pages = std::array<uintptr_t, slots>;
    static inline constexpr Pages disabled{};
    const uintptr_t *low = disabled.data();
    Pages high{};

    inline void disable() {
        ram_end = 0;
        low = disabled.data();
        high.fill(0);
    }

    // Only form a C++ pointer after adding back the guest address.
    // The mapping is specific to hosts with a flat byte address space.
    // For example, every linear RAM block has the same integer base.
    // A block remapped to AUX adds 65536 to that base. A zero bias would
    // conservatively take the slow path even if the page were readable.
    static inline uintptr_t bias(const uint8_t *p, uint32_t base) {
        return p ? reinterpret_cast<uintptr_t>(p) - base : 0;
    }

    inline uintptr_t read_base(uint32_t addr) const {
        return addr < mapped_end
            ? low[(addr >> shift) & (slots - 1)] : high[addr >> 16];
    }
    // For checking the composed map without touching the emulated bus.
    inline const uint8_t *read_pointer(uint32_t addr) const {
        const uintptr_t base = read_base(addr);
        return base ? reinterpret_cast<const uint8_t *>(base + addr) : nullptr;
    }

    inline uint32_t write_index(uint32_t address) const {
        const uint32_t page = (address >> shift) & (slots - 1);
        // The cast makes a negative LC delta a defined unsigned subtraction.
        return address < mapped_end ? address + uint32_t(writes[page]) : address;
    }
};
