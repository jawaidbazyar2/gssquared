#pragma once

#include <cstdint>

struct ADB_Register {
    uint32_t size = 0;
    uint8_t data[8]{};
    uint8_t onscreen_mask = 0; // Host metadata, never serialized.
};

// A physical device on the wire. The existing high-level controller keeps
// its own register conventions, in particular X,Y ordering for mouse data.
class ADBEndpoint {
    const uint8_t initial_address;
    uint8_t address;
    bool sr_enabled = true;

protected:
    virtual ADB_Register report(uint8_t reg) = 0;
    virtual bool pending_input() const = 0;
    virtual void discard_input() = 0;
    virtual uint8_t handler_id() const { return 1; }
    virtual void set_handler(uint8_t) {}
    virtual void listen_data(uint8_t, const ADB_Register &) {}

public:
    explicit ADBEndpoint(uint8_t addr) : initial_address(addr), address(addr) {}
    virtual ~ADBEndpoint() = default;
    uint8_t wire_address() const { return address; }
    bool service_requested() const { return sr_enabled && pending_input(); }
    void wire_flush() { discard_input(); }
    virtual void wire_reset() {
        address = initial_address;
        sr_enabled = true;
        set_handler(1);
        discard_input();
    }
    ADB_Register wire_talk(uint8_t reg) {
        if (reg == 3)
            return {2, {uint8_t(address | (sr_enabled ? 0x20 : 0)), handler_id()}};
        return report(reg);
    }
    void wire_listen(uint8_t reg, const ADB_Register &data) {
        if (reg != 3) return listen_data(reg, data);
        if (data.size != 2) return;
        // IIgs Hardware Reference, tables 6-12 and 6-13. No address
        // collisions are modeled. Reserved handlers are never stored.
        switch (data.data[1]) {
            case 0: sr_enabled = data.data[0] & 0x20; [[fallthrough]];
            case 0xFE: address = data.data[0] & 15; break;
            case 0xFD: case 0xFF: break;
            default: set_handler(data.data[1]); break;
        }
    }
};
