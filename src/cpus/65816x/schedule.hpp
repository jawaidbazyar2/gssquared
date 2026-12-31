#pragma once
#include "timing.hpp"
#include "cpu816.hpp"

// Reduce the actual IIx control store to issue costs at compile time.
// Costs describe a warm staged core, with space in the posted store queue.
// A registered read takes a request and a reply. The last micro-op retires
// on its own completion edge, with no separate fetch or retirement charge.
namespace iix::gs2::detail {
constexpr bool block_move(u8 op) { return op == 0x44 || op == 0x54; }
constexpr bool barrier(u8 op) {
    switch (op) {
    case 0:
    case 2:
    case 0x28:
    case 0x40:
    case 0x42:
    case 0x6c:
    case 0x7c:
    case 0xcb:
    case 0xdb:
    case 0xdc:
    case 0xfb:
    case 0xfc:
        return true;
    default:
        return false;
    }
}
constexpr bool exceptional(u8 op) {
    switch (op) {
    case 0:
    case 2:
    case 0x40:
    case 0x42:
    case 0x44:
    case 0x54:
    case 0xcb:
    case 0xdb:
    case 0xfb:
    case 0xfc:
        return true;
    default:
        return false;
    }
}
struct Issue {
    u8 clocks;
    u8 redirect;
    bool slow;
    bool writes;
};
constexpr Issue issue(unsigned flags, u8 op) {
    using namespace timing;
    unsigned cycles = barrier(op) ? 2 : 0; // FETCH and MAP
    bool writes = false;
    for (unsigned pc = entry[flags * 256 + op];; pc++) {
        unsigned word = micro[pc];
        unsigned part = (word >> 12) & 3;
        switch ((word >> 27) & 15) {
        case READ:
            cycles += 2;
            break;
        case WRITE:
            writes = true;
            cycles++;
            break;
        case PTR0:
            // Direct and stack-relative addresses have an early base.
            cycles += ((op & 31) == 1 || op == 0x6c || op == 0x7c || op == 0xdc || op == 0xfc) ? 3 : 2;
            break;
        case PTR1:
        case PTR2:
            break; // folded pointer
        case POP:
            if (flags & 4)
                cycles += 3;
            else if (!part || op == 0x40)
                cycles += 2;
            break;
        case PUSH:
            writes = true;
            if (!part || op == 0 || op == 2)
                cycles++;
            break;
        case ALU:
            // A packed call redirects at PUSH[0].
            if (!writes)
                cycles++;
            break;
        case MOVE_R:
        case MOVE_W:
            // Byte fallback has separate read and write clocks. The move
            // port overlaps them on a RAM pair. Neither path competes for
            // the ordinary posted-store slot on every repeat of the PC.
            cycles++;
            break;
        case VECTOR:
            cycles += 3;
            break;
        default:
            cycles++;
            break; // EA
        }
        if (word >> 31)
            break;
    }
    // Following a redirect, any lost issue slots belong to the next
    // instruction. A call or direct jump can itself retire in one clock.
    unsigned redirect = 0;
    if (op == 0x60 || op == 0x6b)
        redirect = 1;
    if (op == 0x20 || op == 0x22 || op == 0x5b || op == 0x2b || op == 0xab || op == 0x1b || op == 0x9a)
        redirect = 1;
    if (op == 0x4c || op == 0x5c || op == 0x82)
        redirect = 2;
    return {u8(cycles), u8(redirect), exceptional(op), writes};
}
inline constexpr auto schedule = [] {
    std::array<std::array<Issue, 256>, 8> table{};
    for (unsigned f : {0, 1, 2, 3, 7})
        for (unsigned op = 0; op < 256; ++op)
            table[f][op] = issue(f, op);
    return table;
}();
static_assert([] {
    for (unsigned f : {0, 1, 2, 3, 7}) {
        unsigned single = 0;
        for (const auto &cost : schedule[f])
            single += cost.clocks == 1;
        if (single != 78)
            return false;
    }
    return true;
}());
} // namespace iix::gs2::detail
