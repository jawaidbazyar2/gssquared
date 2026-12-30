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

#include <cstdio>
#include <time.h>
#include <cstdlib>
#include <utility>

#include "cpu.hpp"

cpu_state::cpu_state(processor_type cpu_type, size_t trace_capacity) {
    full_db = 0;
    full_pc = 0; // was 0x400 from original tests, ha!
    //sp = rand() & 0xFF; // simulate a random stack pointer
    sp = 0x00; // reset will do 3 false reads while decrementing this.
    a = 0;
    x = 0;
    y = 0;
    p = 0;
    d = 0;
    /* cycles = 0; */ // moved to clock.
    
    trace = true;
    trace_buffer = new system_trace_buffer(trace_capacity, cpu_type);
}

void cpu_state::set_processor(processor_type new_cpu_type) {
    cpu_type = new_cpu_type;
    trace_buffer->set_cpu_type(new_cpu_type);
}

void cpu_state::reset() {
    halt = 0; // if we were STPed etc.
    clock_stopped = false;
    const bool old_i = (p & FLAG_I) != 0;
    I = 1; // set interrupt flag.
    //skip_next_irq_check = 0;
    //ICHANGE = false;
    //EFFI = 0;
    rdy = false;
    //pc = read_word(RESET_VECTOR);
    core->reset(this);
    if (core)
        core->note_i_changed(this, old_i);
}

void cpu_state::after_batch(std::function<void()> action) {
    if (!batch_exit) {
        action();
        return;
    }
    batch_end_actions.push_back(std::move(action));
    end_batch();
}

void cpu_state::run_batch_end_actions() {
    for (auto &action : std::exchange(batch_end_actions, {})) action();
}

void cpu_state::set_wdm_handler(uint8_t operand, wdm_handler_t handler) {
    wdm_handlers[operand] = handler;
}

void cpu_state::dma_turn() {
    BatchExit reason = BatchExit::Limit;
    batch_exit = &reason;
    mmu->run_dma(full_pc);
    batch_exit = nullptr;
    if (!batch_end_actions.empty()) run_batch_end_actions();
}

cpu_state::~cpu_state() {
    if (trace_buffer != nullptr) {
        delete trace_buffer;
    }
}