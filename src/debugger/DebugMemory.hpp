/*
 *   Slot card memory for the debugger. A card registers each memory under a
 *   name, for example the RAM of its own processor. Monitor commands dump,
 *   watch and list accept that name.
 *
 *   This memory is not in the CPU's address space, so the debugger reads it
 *   through a function of the card, which must not change card state.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class DebugMemory {
public:
    struct Space {
        std::string name;
        uint32_t size;
        // Copy count bytes from start to out. Callers only ask for a range
        // inside the memory.
        std::function<void(uint32_t start, uint32_t count, uint8_t *out)> copy;
        // Processor memory only: disassemble count instructions at address, one
        // line each, and move address past them.
        std::function<std::vector<std::string>(uint16_t &address, unsigned count)> list = {};
    };

    // Called by a card when it is installed.
    void add(Space space) { spaces.push_back(std::move(space)); }
    const std::vector<Space> &entries() const { return spaces; }

    // Returns null if no installed card has this memory.
    const Space *find(const std::string &name) const {
        for (const auto &space : spaces)
            if (space.name == name) return &space;
        return nullptr;
    }

    // Returns false if no card has this memory or the range doesn't fit.
    bool read(const std::string &name, uint32_t start, uint32_t count, std::vector<uint8_t> &bytes) const {
        const Space *space = find(name);
        if (!space || !count || start >= space->size || count > space->size - start) return false;
        bytes.resize(count);
        space->copy(start, count, bytes.data());
        return true;
    }

private:
    std::vector<Space> spaces;
};
