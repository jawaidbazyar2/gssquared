#pragma once

#include "cpus/mos65xx/Speculation.hpp"
#include "debugger/trace.hpp"

class MMU;

std::vector<system_trace_entry_t> speculate_memory(MMU &mmu, processor_type model,
                                                   mos65xx::ListingCursor &cursor, size_t count);
