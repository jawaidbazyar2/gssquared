#pragma once

#include <type_traits>
#include "NClock.hpp"

struct cpu_state;

enum class BatchExit {
    Limit,
    ModeChange,
    Stopped,
    EventChanged,
};

// Base interface for all CPU implementations
class BaseCPU {
private:
    const char *name = nullptr;
protected:
    NClock *clock = nullptr;

public:
    BaseCPU(NClock *clock) { this->clock = clock; }
    virtual ~BaseCPU() = default;
    virtual int execute_next(cpu_state *cpu) = 0;
    virtual int execute_batch(cpu_state *cpu, int max_insns) {
        int executed = 0;
        while (executed < max_insns) {
            execute_next(cpu);
            executed++;
        }
        return executed;
    }
    virtual int execute_batch_core(cpu_state *cpu, int max_insns, BatchExit *exit_reason) {
        int executed = execute_batch(cpu, max_insns);
        if (exit_reason) *exit_reason = BatchExit::Limit;
        return executed;
    }
    virtual void reset(cpu_state *cpu) = 0;
    virtual const char *get_name() = 0;
    virtual void set_clock(NClock *clock) { this->clock = clock; }

    // IRQ line edges. Callers run only after a clock commit or after cpu.add,
    // so get_cycles() is the architectural cycle. A second edge with the same
    // cycle restores the previous stamp: a raise and a clear in one flush
    // never reach a sample.
    void set_irq_level(cpu_state *cpu, bool level);

    // I-bit edge outside the instruction batch (reset, debugger). The batch
    // is committed, so get_cycles() matches the architectural cycle.
    void note_i_changed(cpu_state *cpu, bool old_i);
};

// cpu_traits.hpp
struct CPU6502Traits {
    static constexpr const char *name = "6502";
    static constexpr bool has_indirect_bug = true;
    static constexpr bool has_65c02_ops = false;
    static constexpr bool has_bbr_bbs = false;
    
    static constexpr bool has_65816_ops = false;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = false;
    static constexpr bool full_phantom_reads = false;
};

struct CPU65C02Traits {
    static constexpr const char *name = "65C02";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = false;
    
    static constexpr bool has_65816_ops = false;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = false;
    static constexpr bool full_phantom_reads = false;
};

struct CPUR65C02Traits {
    static constexpr const char *name = "R65C02";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = true;
    
    static constexpr bool has_65816_ops = false;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = false; 
    static constexpr bool full_phantom_reads = false;
};

struct CPUWDC65C02Traits {
    static constexpr const char *name = "WDC65C02";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = true;
    
    static constexpr bool has_65816_ops = false;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = false;
    static constexpr bool full_phantom_reads = false;
};

struct CPU65816_E_8_8_Traits {
    static constexpr const char *name = "65816 Emulation";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = false;
   
    static constexpr bool has_65816_ops = true;
    static constexpr bool e_mode = true;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = false;
    static constexpr bool full_phantom_reads = false;
};

struct CPU65816_N_8_8_Traits {
    static constexpr const char *name = "65816 Native M8 X8";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = false;
   
    static constexpr bool has_65816_ops = true;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = false;
    static constexpr bool full_phantom_reads = false;
};

struct CPU65816_N_8_16_Traits {
    static constexpr const char *name = "65816 Native M8 X16";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = false;
   
    static constexpr bool has_65816_ops = true;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = false;
    static constexpr bool x_16 = true;
    static constexpr bool full_phantom_reads = false;
};

struct CPU65816_N_16_8_Traits {
    static constexpr const char *name = "65816 Native M16 X8";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = false;
   
    static constexpr bool has_65816_ops = true;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = true;
    static constexpr bool x_16 = false;
    static constexpr bool full_phantom_reads = false;
};

struct CPU65816_N_16_16_Traits {
    static constexpr const char *name = "65816 Native M16 X16";
    static constexpr bool has_indirect_bug = false;
    static constexpr bool has_65c02_ops = true;
    static constexpr bool has_bbr_bbs = false;
   
    static constexpr bool has_65816_ops = true;
    static constexpr bool e_mode = false;
    static constexpr bool m_16 = true;
    static constexpr bool x_16 = true;
    static constexpr bool full_phantom_reads = false;
};

// Traits for enabling/disabling trace

struct TraceEnabled {
    static constexpr bool trace_enabled = true;
};

struct TraceDisabled {
    static constexpr bool trace_enabled = false;
};

// Build default: web has no debugger, so leave TRACE() stores out of the cores.
// Native keeps them so runtime cpu->trace still records. Override per core with
// TraceEnabled / TraceDisabled.
#if defined(GS2_TRACE_REQUESTED)
using TraceRequested = std::conditional_t<(GS2_TRACE_REQUESTED != 0), TraceEnabled, TraceDisabled>;
#elif defined(__EMSCRIPTEN__)
using TraceRequested = TraceDisabled;
#else
using TraceRequested = TraceEnabled;
#endif

// Traits for 2-slot instruction fetch range caching (see Docs/CPUPerformance12.md).
// FetchCacheNone:   always calls mmu->read() per byte.
// FetchCacheStatic: caches contiguous read ranges without checking MMU epoch (flat/static maps).
// FetchCacheEpoch:  caches contiguous read ranges and validates MMU read_map_epoch.
struct FetchCacheNone {
    static constexpr bool enabled = false;
    static constexpr bool check_epoch = false;
    static constexpr const char *mode_name = "none";
};

struct FetchCacheStatic {
    static constexpr bool enabled = true;
    static constexpr bool check_epoch = false;
    static constexpr const char *mode_name = "static";
};

struct FetchCacheEpoch {
    static constexpr bool enabled = true;
    static constexpr bool check_epoch = true;
    static constexpr const char *mode_name = "epoch";
};

// Build default: FetchCacheEpoch (safe for all bank-switching MMUs).
// Override via -DGS2_FETCH_CACHE_MODE=0 (none) / 1 (static) / 2 (epoch) or per-core template arg.
struct FetchCacheRequested {
#if defined(GS2_FETCH_CACHE_MODE)
    static constexpr bool enabled = (GS2_FETCH_CACHE_MODE != 0);
    static constexpr bool check_epoch = (GS2_FETCH_CACHE_MODE == 2);
    static constexpr const char *mode_name =
        (GS2_FETCH_CACHE_MODE == 0) ? "none" : ((GS2_FETCH_CACHE_MODE == 1) ? "static" : "epoch");
#else
    static constexpr bool enabled = true;
    static constexpr bool check_epoch = true;
    static constexpr const char *mode_name = "epoch";
#endif
};