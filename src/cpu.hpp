/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <cstdint>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include <SDL3/SDL.h>

#include "debugger/trace.hpp"
#include "cpus/processor_type.hpp"
#include "cpus/cpu_traits.hpp"
#include "mmus/mmu.hpp"

#define MAX_CPUS 1

// Emulation mode / 6502 Vectors
#define BRK_VECTOR    0xFFFE
#define IRQ_VECTOR    0xFFFE
#define RESET_VECTOR  0xFFFC
#define NMI_VECTOR    0xFFFA
#define ABORTB_VECTOR 0xFFF8
#define COP_VECTOR    0xFFF4

// Native mode / 65816 Vectors
#define N_IRQ_VECTOR    0xFFEE
#define N_NMI_VECTOR    0xFFEA
#define N_ABORTB_VECTOR 0xFFE8
#define N_BRK_VECTOR    0xFFE6
#define N_COP_VECTOR    0xFFE4

class BaseCPU;
struct cpu_state;

typedef void (*wdm_handler_func)(cpu_state *cpu, void *context);

struct wdm_handler_t {
    wdm_handler_func handler = nullptr;
    void *context = nullptr;
};

struct cpu_regs {
    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint16_t pc;  /* Program Counter - lower 16 bits of the 24-bit program counter */
                uint8_t pb;   /* Program Bank - upper 8 bits of the 24-bit program counter */
                uint8_t unused; /* Padding to align with 32-bit full_pc */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t unused; /* Padding to align with 32-bit full_pc */
                uint8_t pb;   /* Program Bank - upper 8 bits of the 24-bit program counter */
                uint16_t pc;  /* Program Counter - lower 16 bits of the 24-bit program counter */
            #else
                #error "Endianness not supported"
            #endif
        };
        uint32_t full_pc; /* Full 24-bit program counter (with 8 unused bits) */
    };

    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint16_t unused_db;  /* Program Counter - lower 16 bits of the 24-bit program counter */
                uint8_t db;   /* Program Bank - upper 8 bits of the 24-bit program counter */
                uint8_t unused_db_2; /* Padding to align with 32-bit full_pc */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t unused_db_2; /* Padding to align with 32-bit full_pc */
                uint8_t pb;   /* Program Bank - upper 8 bits of the 24-bit program counter */
                uint16_t unused_db;  /* Program Counter - lower 16 bits of the 24-bit program counter */
            #else
                #error "Endianness not supported"
            #endif
        };
        uint32_t full_db; /* Full 24-bit program counter (with 8 unused bits) */
    };
    //uint8_t db;   /* Data Bank register */

    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint8_t sp_lo;  /* Lower 8 bits of Stack Pointer */
                uint8_t sp_hi;  /* Upper 8 bits of Stack Pointer */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t sp_hi;  /* Upper 8 bits of Stack Pointer */
                uint8_t sp_lo;  /* Lower 8 bits of Stack Pointer */
            #else   
                #error "Endianness not supported"
            #endif
        };
        uint16_t sp;  /* Full 16-bit Stack Pointer */
    };

    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint8_t a_lo;  /* Lower 8 bits of Accumulator */
                uint8_t a_hi;  /* Upper 8 bits of Accumulator */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t a_hi;  /* Upper 8 bits of Accumulator */
                uint8_t a_lo;  /* Lower 8 bits of Accumulator */
            #else
                #error "Endianness not supported"
            #endif
        };
        uint16_t a;   /* Full 16-bit Accumulator */
    };
    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint8_t x_lo;  /* Lower 8 bits of X Index Register */
                uint8_t x_hi;  /* Upper 8 bits of X Index Register */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t x_hi;  /* Upper 8 bits of X Index Register */
                uint8_t x_lo;  /* Lower 8 bits of X Index Register */
            #else
                #error "Endianness not supported"
            #endif
        };
        uint16_t x;   /* Full 16-bit X Index Register */
    };
    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint8_t y_lo;  /* Lower 8 bits of Y Index Register */
                uint8_t y_hi;  /* Upper 8 bits of Y Index Register */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t y_hi;  /* Upper 8 bits of Y Index Register */
                uint8_t y_lo;  /* Lower 8 bits of Y Index Register */
            #else
                #error "Endianness not supported"
            #endif
        };
        uint16_t y;   /* Full 16-bit Y Index Register */
    };
    union {
        struct {
            #if SDL_BYTEORDER == SDL_LIL_ENDIAN
                uint8_t d_lo;  /* Lower 8 bits of Direct Page Register */
                uint8_t d_hi;  /* Upper 8 bits of Direct Page Register */
            #elif SDL_BYTEORDER == SDL_BIG_ENDIAN
                uint8_t d_hi;  /* Upper 8 bits of Direct Page Register */
                uint8_t d_lo;  /* Lower 8 bits of Y Index Register */
            #else
                #error "Endianness not supported"
            #endif
        };
        uint16_t d;   /* Full 16-bit Direct Page Register */
    };
    union {
        struct { // 6502 / 65c02 flags.
            uint8_t C : 1;  /* Carry Flag */
            uint8_t Z : 1;  /* Zero Flag */
            uint8_t I : 1;  /* Interrupt Disable Flag */
            uint8_t D : 1;  /* Decimal Mode Flag */
            uint8_t B : 1;  /* Break Command Flag */
            uint8_t _unused : 1;  /* Unused bit */
            uint8_t V : 1;  /* Overflow Flag */
            uint8_t N : 1;  /* Negative Flag */
        };
        struct { // 65816 flags
            uint8_t _C : 1;  /* Carry Flag */
            uint8_t _Z : 1;  /* Zero Flag */
            uint8_t _I : 1;  /* Interrupt Disable Flag */
            uint8_t _D : 1;  /* Decimal Mode Flag */
            uint8_t _X : 1;  /* Index Width Flag 1 = 8 bit, 0 = 16 bit */
            uint8_t _M : 1;  /* Accumulator Width Flag 1 = 8 bit, 0 = 16 bit */
            uint8_t _V : 1;  /* Overflow Flag */
            uint8_t _N : 1;  /* Negative Flag */
        };
        uint8_t p;  /* Processor Status Register */
    };
    uint8_t E : 1;  /* Emulation Flag */
};

struct cpu_state : public cpu_regs {
    bool clock_stopped = false; /* if set, the clock is stopped */

    uint8_t halt = 0; /* == 1 is HLT instruction halt; == 2 is user halt */

    bool dma_asserted = false; /* live /DMA line */
    bool irq_asserted = false; /* live IRQ line */
    bool irq_active = false; /* a stamp may still disagree with the live level at the penultimate */
    uint64_t irq_change_cycle = 0; /* architectural cycle of the last real IRQ-line edge */
    uint64_t irq_change_cycle_prev = 0; /* stamp restored when a same-cycle edge cancels */
    uint64_t i_change_cycle = 0; /* architectural cycle of the last I-bit edge */
    uint64_t reset_asserted = 0; /** bits 0-10 correspond to various RESET sources. */
    bool _reset_pending = false; /* if set, the CPU is in the process of resetting */
    BatchExit *batch_exit = nullptr; /* exit reason of the running batch; null between batches */

    //uint64_t irq_sample1 = 0; /* IRQ level at the start of the last cycle */
    //uint64_t irq_sample0 = 0; /* IRQ level at the start of the current cycle */

    //bool ICHANGE = false; /* if set, the I flag has changed */
    //bool EFFI = 0; /* if set, the E flag has changed */
    bool rdy = false; /* if set, the RDY signal is asserted */

    MMU *mmu = nullptr; // cpu only needs to know about base interface with read() and write().

    // Range slots live here, not in the CPU register snapshot. The cold miss
    // path updates them through this pointer so fetch_pc/bus_read stay small
    // enough to inline, and so the miss call does not take the address of the
    // architectural registers.
    struct ReadCaches {
        ReadRange icache0{};
        ReadRange icache1{};
        ReadRange icache2{};
        ReadRange dread0{};
        ReadRange dread1{};
        ReadRange dread2{};
        uint32_t icache_epoch = 0;
        uint32_t dread_epoch = 0;
    };
    ReadCaches read_caches;

    void invalidate_read_caches() {
        read_caches.icache0.len = 0;
        read_caches.icache1.len = 0;
        read_caches.icache2.len = 0;
        read_caches.dread0.len = 0;
        read_caches.dread1.len = 0;
        read_caches.dread2.len = 0;
    }
    
    processor_type cpu_type = PROCESSOR_6502;

    std::unique_ptr<BaseCPU> cpun; // CPU instance.
    BaseCPU *core = nullptr;

    /* Tracing & Debug */
    /* These are CPU controls, leave them here */
    bool trace = false;
    system_trace_buffer *trace_buffer = nullptr;
    system_trace_entry_t trace_entry;

    /* WDM ($42) operand dispatch — 256 handlers keyed by signature byte */
    wdm_handler_t wdm_handlers[256] = {};

    cpu_state(processor_type cpu_type, size_t trace_capacity = kDefaultTraceBufferCapacity);
    ~cpu_state();

    void set_processor(processor_type new_cpu_type);
    void reset();
    // End the running batch after the current instruction. Does nothing between
    // batches.
    void end_batch() { if (batch_exit) *batch_exit = BatchExit::EventChanged; }
    
    void set_mmu(MMU *mmu) {
        this->mmu = mmu;
        mmu->set_cpu_handlers([this] { end_batch(); }, [this](bool level) {
            dma_asserted = level;
            if (level) end_batch();
        });
        invalidate_read_caches();
    }
    // Run the slot card that has the bus (/DMA) instead of one instruction.
    void dma_turn();
    void set_wdm_handler(uint8_t operand, wdm_handler_t handler);

    // Run action now, or, if a batch is running, end it and run action after
    // it. A batch works on a copy of the registers and writes it back at the
    // end, so changes to registers have to wait.
    void after_batch(std::function<void()> action);
    void run_batch_end_actions();
    std::vector<std::function<void()>> batch_end_actions;
};

#define HLT_INSTRUCTION 1
#define HLT_USER 2

#define FLAG_C        0b00000001 /* 0x01 */
#define FLAG_Z        0b00000010 /* 0x02 */
#define FLAG_I        0b00000100 /* 0x04 */
#define FLAG_D        0b00001000 /* 0x08 */
#define FLAG_B        0b00010000 /* 0x10 */
#define FLAG_UNUSED   0b00100000 /* 0x20 */
#define FLAG_V        0b01000000 /* 0x40 */
#define FLAG_N        0b10000000 /* 0x80 */

inline void BaseCPU::set_irq_level(cpu_state *cpu, bool level) {
    if (level == cpu->irq_asserted)
        return;
    const uint64_t c = clock->get_cycles();
    if (c == cpu->irq_change_cycle) {
        cpu->irq_asserted = level;
        cpu->irq_change_cycle = cpu->irq_change_cycle_prev;
        cpu->irq_active = true;
        return;
    }
    cpu->irq_change_cycle_prev = cpu->irq_change_cycle;
    cpu->irq_asserted = level;
    cpu->irq_change_cycle = c;
    cpu->irq_active = true;
}

inline void BaseCPU::note_i_changed(cpu_state *cpu, bool old_i) {
    const bool now = (cpu->p & FLAG_I) != 0;
    if (now == old_i)
        return;
    cpu->i_change_cycle = clock->get_cycles();
    cpu->irq_active = true;
}

extern struct cpu_state *CPUs[MAX_CPUS];

const char* processor_get_name(int processor_type);
