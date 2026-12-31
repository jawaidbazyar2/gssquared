#pragma once
#include <array>
#include <cstdint>

namespace iix {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;

struct Registers {
    u16 a{}, x{}, y{}, s = 0x1ff, d{}, pc{};
    u8 db{}, pb{}, p = 0x34;
    bool e = true;
    u32 address() const { return (u32(pb) << 16) | pc; }
    bool operator==(const Registers &) const = default;
};

struct Control {
    u32 user{}, supervisor{}, vbr{}, fault{};
    u16 ssp = 0x1ff;
    u8 priv = 1, signature{};
    bool enabled = false;
};

enum class Region { Hole, Ram, Device };
struct Bus {
    virtual ~Bus() = default;
    // Mapping remains stable during a step. Validated transactions cannot fail.
    virtual Region region(u32 pa) const = 0;
    virtual u8 read(u32 pa) = 0;
    virtual void write(u32 pa, u8 data) = 0;
};

enum class Access : u8 { Read, Write, Fetch, Illegal };
struct Fault {
    u32 info;
};
struct Translation {
    u32 pa;
    bool uncached;
};

enum class Event { Instruction, MoveBeat, Interrupt, Abort, Waiting, Stopped, DoubleFault };
struct Store {
    u32 pa;
    u8 data;
};
} // namespace iix
