#pragma once

#include <array>
#include <cstdint>

// Shared latches between the IIgs and its ADB controller. Each side has
// its own register numbering and status/acknowledgement sequence.
class KeyGLU {
    enum Register { Key, Command, MouseX, MouseY, Status, AnyDown, Modifiers, Data };
    enum Full { KeyFull = 0x10, DataFull = 0x20, CommandFull = 0x40, MouseFull = 0x80 };
    std::array<uint8_t, 16> regs{};
    uint8_t enables = 0;
    bool next_y = false;
    bool command_seen = false, data_seen = false;
    bool vbl = false;
    uint32_t key_writes = 0;

public:
    uint32_t key_write_count() const { return key_writes; }
    uint8_t modifiers() const { return regs[Modifiers]; }
    void set_vbl(bool active) { vbl = active; }
    bool input_irq() const {
        return ((enables & 4) && (regs[Status] & KeyFull)) ||
               (vbl && (enables & 0x40) && (regs[Status] & MouseFull));
    }
    bool data_irq() const { return (enables & 0x10) && (regs[Status] & DataFull); }

    uint8_t status() const {
        const auto flags = regs[Status];
        return enables | (flags & (MouseFull | DataFull)) | ((flags & KeyFull) >> 1) |
               (next_y ? 2 : 0) | ((flags & CommandFull) >> 6);
    }

    uint8_t host_read(uint16_t address) {
        if (address >= 0xC000 && address <= 0xC00F)
            return (regs[Key] & 0x7F) | ((regs[Status] & KeyFull) ? 0x80 : 0);
        switch (address) {
            case 0xC010:
                regs[Status] &= ~KeyFull;
                return (regs[Key] & 0x7F) | (regs[AnyDown] & 0x80);
            case 0xC024:
                next_y = !next_y;
                if (!next_y) regs[Status] &= ~MouseFull;
                return regs[next_y ? MouseX : MouseY];
            case 0xC025: return regs[Modifiers];
            case 0xC026:
                if (data_seen) regs[Status] &= ~DataFull;
                data_seen = false;
                return regs[Data];
            case 0xC027:
                data_seen = regs[Status] & DataFull;
                return status();
            default: return 0xFF;
        }
    }

    void host_write(uint16_t address, uint8_t value) {
        switch (address) {
            case 0xC010: regs[Status] &= ~KeyFull; break;
            case 0xC026:
                regs[Command] = value;
                regs[Status] |= CommandFull;
                command_seen = false;
                break;
            case 0xC027: enables = value & 0x54; break;
        }
    }

    uint8_t micro_read(uint8_t reg) {
        reg &= 15;
        if (reg == Status) command_seen = regs[Status] & CommandFull;
        if (reg == Command && command_seen) {
            regs[Status] &= ~CommandFull;
            command_seen = false;
        }
        return regs[reg];
    }

    void micro_write(uint8_t reg, uint8_t value) {
        reg &= 15;
        if (reg == Status || reg == Command) return;
        regs[reg] = value;
        switch (reg) {
            case Key: ++key_writes; regs[Status] |= KeyFull; break;
            case MouseX:
                next_y = false;
                regs[Status] |= MouseFull;
                break;
            case AnyDown: regs[Status] = (regs[Status] & ~1) | (value >> 7); break;
            case Data:
                regs[Status] |= DataFull;
                data_seen = false;
                break;
        }
    }
};
