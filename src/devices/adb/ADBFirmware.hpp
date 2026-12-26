#pragma once

#include "cpus/m740/M5074x.hpp"
#include "KeyGLU.hpp"
#include "ADB_Bus.hpp"
#include <algorithm>
#include <utility>

// IIgs board wiring. All host timestamps are absolute C14M ticks.
class ADBFirmware final : private m740::M5074x::Pins {
    using MCU = m740::M5074x;
    MCU cpu;
    KeyGLU glu;
    ADBBus bus;
    uint8_t p2_input = 0;
    uint64_t epoch = 0, deadline = 0;
    uint8_t p0 = 0, direction = 0;
    bool strobe = false;
    bool reset_low = false;
    enum class Action { Read, Write, Drive, ResetOnly };
    struct Transfer {
        uint64_t cycle;
        uint8_t reg, value;
        Action action;
        bool reset = false;
    };
    Transfer pending{};
    bool deferred = false;

    void transfer(Transfer t) {
        if (t.action != Action::Drive) reset_low = t.reset;
        switch (t.action) {
            case Action::ResetOnly: break;
            case Action::Read: cpu.set_input(MCU::Port::P0, glu.micro_read(t.reg)); break;
            case Action::Write: glu.micro_write(t.reg, t.value); break;
            case Action::Drive:
                bus.drive(ADBBus::Driver::Host, t.value != 0, epoch + t.cycle * 16);
                if (bus.next_event() != UINT64_MAX) cpu.request_yield();
                break;
        }
    }

    void commit(Transfer t) {
        // Only the final instruction can cross a deadline. Each instruction
        // writes at most one port, so one pending pin change suffices.
        if (t.cycle > deadline) {
            pending = t;
            deferred = true;
        } else transfer(t);
    }

    void port_changed(MCU::Port port, uint8_t levels, uint8_t mask, uint64_t cycle) override {
        if (port == MCU::Port::P0) {
            p0 = levels;
            direction = mask;
        } else if (port == MCU::Port::P2) {
            const bool low = (mask & 0x10) && !(levels & 0x10);
            // P2.5 is an active-low motherboard reset. Both direction and
            // latch changes matter, including writes that also strobe KeyGLU.
            const bool reset = (mask & 0x20) && !(levels & 0x20);
            if (low && !strobe) {
                commit({cycle, uint8_t(levels & 15), p0,
                        direction == 0xFF ? Action::Write : Action::Read, reset});
            } else if (reset != reset_low) {
                commit({cycle, 0, 0, Action::ResetOnly, reset});
            }
            strobe = low;
        } else if (port == MCU::Port::P3) {
            // P3.3 drives an inverting open-collector stage.
            commit({cycle, 0, uint8_t(levels & mask & 8), Action::Drive});
        }
    }

    void reset_bus() {
        bus.reset();
        cpu.set_input(MCU::Port::P2, p2_input | 0x80);
        cpu.set_cntr(true);
    }

    void cntr_changed(bool, bool, uint64_t) override {}

public:
    ADBFirmware() {
        bus.line_changed = [this](bool high) {
            cpu.set_input(MCU::Port::P2, p2_input | (high ? 0x80 : 0));
            cpu.set_cntr(high);
        };
    }
    void attach(ADBBus::Driver driver, ADBEndpoint &device) { bus.attach(driver, device); }
    ADBFirmware(const ADBFirmware &) = delete;
    ADBFirmware &operator=(const ADBFirmware &) = delete;

    bool load(const uint8_t *rom, size_t size, uint64_t now) {
        if (!rom || (size != 3072 && size != 4096)) return false;
        cpu.connect(nullptr);
        cpu.load_rom(rom, size);
        epoch = now;
        deadline = 0;
        glu = {};
        deferred = false;
        // Disconnected IIe keyboard matrix, idle ADB and inactive reset.
        cpu.set_input(MCU::Port::P1, 0xFF);
        cpu.set_input(MCU::Port::P3, size == 3072 ? 0x07 : 0);
        p2_input = size == 3072 ? 0x60 : 0x20;
        reset_bus();
        cpu.connect(this);
        return true;
    }

    void sync(uint64_t now) {
        const auto target = (now - epoch) / 16;
        if (target == deadline) {
            bus.advance(now);
            return;
        }
        deadline = target;
        if (deferred && pending.cycle <= deadline) {
            transfer(pending);
            deferred = false;
        }
        while (cpu.cycles() < deadline) {
            // Use the same whole-cycle boundary as sync(edge) would.
            // Otherwise a short batch ending just after an edge can sample
            // a different level from a long batch spanning the same edge.
            const auto until = std::min(now, bus.next_event());
            const auto limit = (until - epoch) / 16;
            auto state = cpu.run_until(limit);
            bus.advance(cpu.cycles() >= limit ? until : epoch + cpu.cycles() * 16);
            if (state == MCU::State::InvalidOpcode || state == MCU::State::NoRom) break;
        }
        bus.advance(now);
    }

    void reset(bool cold, uint64_t now) {
        sync(now);
        glu = {};
        if (cold) {
            epoch = now;
            deadline = 0;
            deferred = false;
            reset_bus();
            cpu.power_on();
        }
    }

    void set_vbl(bool active, uint64_t now) {
        sync(now);
        glu.set_vbl(active);
        cpu.set_int(!active);
    }

    uint8_t read(uint16_t address, uint64_t now) {
        sync(now);
        return glu.host_read(address);
    }
    void write(uint16_t address, uint8_t value, uint64_t now) {
        sync(now);
        glu.host_write(address, value);
    }

    void set_trace(ADBBus::Trace trace) { bus.trace = std::move(trace); }
    const ADBBus &adb_bus() const { return bus; }
    bool reset_asserted() const { return reset_low; }
    const KeyGLU &registers() const { return glu; }
    const MCU &controller() const { return cpu; }
};
