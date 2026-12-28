/*
 *   The memories of installed cards for the debugger: the Monitor's dump, watch
 *   and list commands show them by name. They are outside the CPU's address
 *   space, and a read has no effect on the card.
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
        // Copy count bytes from start to out. The range is inside the space.
        std::function<void(uint32_t start, uint32_t count, uint8_t *out)> copy;
        // For the memory of a processor: lines of text for count instructions
        // from address, which moves to the next instruction.
        std::function<std::vector<std::string>(uint16_t &address, unsigned count)> list = {};
    };

    // A card adds its memories when it is installed, as it does its panels.
    void add(Space space) { spaces.push_back(std::move(space)); }
    const std::vector<Space> &entries() const { return spaces; }

    // Null when no installed card has a space of this name.
    const Space *find(const std::string &name) const {
        for (const auto &space : spaces)
            if (space.name == name) return &space;
        return nullptr;
    }

    // False when the space is not installed or the range is not inside it.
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
