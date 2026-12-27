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

#include "cpu_traits.hpp"
#include "base_6502.cpp"  // Include the template implementation
#include <memory>

template<typename TraceTraits = TraceRequested>
class CPU65816T : public BaseCPU {
private:
    // Native: index = _M<<1 | _X  (0=16/16, 1=16/8, 2=8/16, 3=8/8). E=1 is index 4.
    std::unique_ptr<BaseCPU> cores[5];
    BaseCPU *current_core;

    inline void update_current_core_if_needed(cpu_state* cpu) {
        current_core = cores[cpu->E ? 4 : ((cpu->_M << 1) | cpu->_X)].get();
    }

public:
    CPU65816T(NClock *clock) : BaseCPU(clock) {
        cores[0] = std::make_unique<CPU6502Core<CPU65816_N_16_16_Traits, TraceTraits>>(clock);
        cores[1] = std::make_unique<CPU6502Core<CPU65816_N_16_8_Traits, TraceTraits>>(clock);
        cores[2] = std::make_unique<CPU6502Core<CPU65816_N_8_16_Traits, TraceTraits>>(clock);
        cores[3] = std::make_unique<CPU6502Core<CPU65816_N_8_8_Traits, TraceTraits>>(clock);
        cores[4] = std::make_unique<CPU6502Core<CPU65816_E_8_8_Traits, TraceTraits>>(clock);
        current_core = cores[4].get();
    }

    int execute_next(cpu_state* cpu) override {
        // Check for mode changes (REP/SEP instructions, CLC/XCE)
        update_current_core_if_needed(cpu);
        return current_core->execute_next(cpu);
    }

    int execute_batch(cpu_state* cpu, int max_insns) override {
        update_current_core_if_needed(cpu);
        int executed = 0;
        while (executed < max_insns) {
            BatchExit reason = BatchExit::Limit;
            executed += current_core->execute_batch_core(cpu, max_insns - executed, &reason);
            if (reason == BatchExit::ModeChange) {
                update_current_core_if_needed(cpu);
                if (clock->batch_event_due()) break;
                continue;
            }
            break;
        }
        return executed;
    }

    void reset(cpu_state* cpu) override {
        cpu->clock_stopped = false;
        // fill in with register reset logic.
        current_core->reset(cpu);
        update_current_core_if_needed(cpu);
    }

    const char *get_name() override { return current_core->get_name(); }
};
