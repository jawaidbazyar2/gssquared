#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace m740 {

class M5074x {
public:
    enum Flag : uint8_t { C=1, Z=2, I=4, D=8, B=16, T=32, V=64, N=128 };
    enum class State { NoRom, Running, Stopped, InvalidOpcode };
    struct Registers {
        uint16_t pc = 0;
        uint8_t a = 0, x = 0, y = 0, s = 0, p = I;
    };

    enum class Port : uint8_t { P0, P1, P2, P3 };
    struct Pins {
        virtual ~Pins() = default;
        // Only bits in drive_mask are driven. A zero mask releases the port.
        virtual void port_changed(Port port, uint8_t levels, uint8_t drive_mask, uint64_t cycle) = 0;
        virtual void cntr_changed(bool high, bool driving, uint64_t cycle) = 0;
    };
    void connect(Pins *sink); // Non-owning. Synchronizes initial output levels.
    void set_input(Port port, uint8_t levels) { ports[static_cast<size_t>(port)].input = levels; }
    void set_int(bool high);
    void set_cntr(bool high);

    // Copies a raw 3 or 4 KiB ROM and powers on. Invalid images leave state intact.
    bool load_rom(const uint8_t *image, size_t size);
    void power_on();
    const Registers &regs() const { return r; }
    State state() const { return status; }
    uint64_t cycles() const { return elapsed; }

    uint8_t read(uint16_t address) const;
    void write(uint16_t address, uint8_t value);
    unsigned step();
    // Absolute MCU cycle target. A final instruction can cross the deadline.
    State run_until(uint64_t target);
    // A pin callback can introduce an earlier external event mid-batch.
    void request_yield() { yield_requested = true; }

private:
    bool yield_requested = false;
    Registers r;
    State status = State::NoRom;
    uint64_t elapsed = 0;
    std::array<uint8_t, 96> ram{};
    std::array<uint8_t, 4096> rom{};
    struct PortState {
        uint8_t input = 0, latch = 0, direction = 0;
        uint8_t driven() const { return latch & direction; }
        uint8_t read() const { return driven() | (input & ~direction); }
    };
    std::array<PortState, 4> ports{};
    Pins *pins = nullptr;
    bool int_high = true, cntr_high = true, pulse_high = true;
    uint8_t irq = 0, control = 0;
    uint8_t stale_irq = 0, stale_x = 0;

    struct Counter {
        uint8_t reload = 0, value = 0;
        bool delay = false;
        void load(uint8_t n) { reload = value = n; delay = false; }
        bool tick(bool prescaler = false);
    };
    Counter pre12, timer1, timer2, pre_x, timer_x;
    enum XMode { Timer = 0, Pulse = 4, Events = 8, Width = 12 };
    XMode mode() const { return XMode(control & 0x0C); }
    unsigned until_tick = 4;
    bool restarting = false;
    void notify_port(size_t index);
    void tick_x();
    void advance(unsigned cycles);
    uint16_t pending_vector() const;
    unsigned interrupt(uint16_t vector);

    void flag(Flag bit, bool set);
    uint8_t nz(uint8_t value);
    uint8_t arithmetic(uint8_t lhs, uint8_t rhs, bool subtract);
    void push(uint8_t value) { write(r.s--, value); }
    uint8_t pop() { return read(++r.s); }
    uint16_t word(uint16_t address) const;
};

} // namespace m740
