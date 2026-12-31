#pragma once

#include "cpus/mos65xx/Speculation.hpp"

class MMU;
struct cpu_state;

// Snapshot the live PC and decode flags once, before walking forward.
mos65xx::ListingCursor live_listing_cursor(const cpu_state &cpu);

std::vector<mos65xx::TraceEntry> speculate_memory(MMU &mmu, processor_type model,
                                                   mos65xx::ListingCursor &cursor, std::size_t count);
