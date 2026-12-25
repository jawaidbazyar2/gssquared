#pragma once

#include <array>
#include <cstdint>
#include <functional>

// Single open-collector ADB data line. Call drive() and advance() in timestamp
// order, in absolute C14M ticks. No per-edge events on the machine clock.
class ADBBus {
public:
    enum class Driver : uint8_t { Host = 1, Keyboard = 2, Mouse = 4 };
    enum class Event { Low, High, GlobalReset, DeviceReset, Flush, Reserved,
                       Listen, Talk, Payload, NoResponse, Malformed };
    struct Packet {
        uint8_t command = 0;
        std::array<uint8_t, 8> data{};
        unsigned size = 0;
        unsigned address() const { return command >> 4; }
        unsigned reg() const { return command & 3; }
    };
    using Trace = std::function<void(uint64_t, Event, const Packet &)>;
    Trace trace;
    struct Stats {
        unsigned commands = 0, resets = 0, timeouts = 0, errors = 0;
        uint8_t last_command = 0;
    };
    const Stats &stats() const { return counts; }
    bool high() const { return drivers == 0; }
    void reset();

    // Returns true only when the resolved level changes.
    bool drive(Driver source, bool low, uint64_t now);
    void advance(uint64_t now);

    static constexpr uint64_t ticks(unsigned us) {
        return (uint64_t(us) * 14318180 + 500000) / 1000000;
    }

private:
    enum class Phase { Idle, Sync, Command, Stop, ListenStart, StartBit, Data, TalkWait };
    Phase phase = Phase::Idle;
    Stats counts;
    Packet packet;
    uint8_t drivers = 0;
    uint64_t falling = 0, rising = 0;
    unsigned bits = 0;
    bool reset_seen = false;

    void emit(uint64_t now, Event event) {
        if (trace) trace(now, event, packet);
    }
    void malformed(uint64_t now);
    void command(uint64_t now);
    void on_fall(uint64_t now);
    void on_rise(uint64_t now);
};
