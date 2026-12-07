/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "cpus/cpu_65816_impl.hpp"

extern std::unique_ptr<BaseCPU> create65816(NClock *clock);

std::unique_ptr<BaseCPU> create65816_traced(NClock *clock) {
    if constexpr (TraceRequested::trace_enabled) {
        return create65816(clock);
    } else {
        return std::make_unique<CPU65816T<TraceEnabled>>(clock);
    }
}

std::unique_ptr<BaseCPU> create65816_untraced(NClock *clock) {
    if constexpr (!TraceRequested::trace_enabled) {
        return create65816(clock);
    } else {
        return std::make_unique<CPU65816T<TraceDisabled>>(clock);
    }
}
