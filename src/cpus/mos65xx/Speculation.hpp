#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "cpus/mos65xx/Disassembler.hpp"
#include "cpus/mos65xx/TraceEntry.hpp"

namespace mos65xx {

struct ListingCursor {
    uint32_t address = 0;
    DecodeContext context{};
    std::optional<bool> carry = std::nullopt;  // Known at a live stop or after an explicit flag change.
};

using Peek = std::function<std::optional<uint8_t>(uint32_t)>;

// Walk sequentially. A missing byte leaves the cursor at the incomplete
// instruction. Speculative records always store operands in memory order.
std::vector<TraceEntry> speculate(processor_type model, ListingCursor &cursor,
                                  std::size_t count, const Peek &peek);

} // namespace mos65xx
