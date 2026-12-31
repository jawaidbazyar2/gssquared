#include "ADB_Bus.hpp"
#include <algorithm>

// Apple IIgs Hardware Reference, table 6-8. The final stop bit has no
// following falling edge, so check its low time against the full cell range.
namespace {
bool between(uint64_t duration, unsigned min_us, unsigned max_us) {
    return duration >= ADBBus::ticks(min_us) && duration <= ADBBus::ticks(max_us);
}
}

void ADBBus::attach(Driver driver, ADBEndpoint &device) {
    for (auto &slot : slots)
        if (slot.driver == driver) slot.device = &device;
}

ADBBus::Slot *ADBBus::addressed() {
    for (auto &slot : slots)
        if (slot.device && slot.device->wire_address() == packet.address()) return &slot;
    return nullptr;
}

void ADBBus::reset() {
    next = UINT64_MAX;
    transmitting = 0;
    for (auto &slot : slots) if (slot.device) slot.device->wire_reset();
    phase = Phase::Idle;
    counts = {};
    packet = {};
    drivers = bits = 0;
    falling = rising = 0;
    reset_seen = false;
}

void ADBBus::malformed(uint64_t now) {
    ++counts.errors;
    phase = Phase::Idle;
    emit(now, Event::Malformed);
}

void ADBBus::notify(uint64_t now) {
    if (line_changed) line_changed(high());
    emit(now, high() ? Event::High : Event::Low);
}

// Schedule from the command stop edge to avoid accumulating rounding errors.
// Only one transmission can be active, so no event queue is needed.
void ADBBus::transmit() {
    const auto now = next;
    const unsigned cell = edge / 2;
    const unsigned stop = 1 + packet.size * 8;
    if (edge++ % 2 == 0) {
        const bool one = cell == 0 || (cell < stop &&
            (packet.data[(cell - 1) / 8] & (0x80 >> ((cell - 1) % 8))));
        drivers |= transmitting;
        next = origin + ticks(200 + cell * 100 + (one ? 35 : 65));
    } else {
        drivers &= ~transmitting;
        if (cell == stop) {
            next = UINT64_MAX;
            transmitting = 0;
            phase = Phase::Idle;
            ++counts.replies;
        } else next = origin + ticks(200 + (cell + 1) * 100);
    }
    notify(now);
    if (phase == Phase::Idle) emit(now, Event::Reply);
}

void ADBBus::advance(uint64_t now) {
    while (next != UINT64_MAX && next <= now) {
        if (phase == Phase::Reply) {
            transmit();
        } else {
            // Release the extended command stop bit. The host may still
            // be holding the line low, for instance during a reset.
            const auto release = next;
            next = UINT64_MAX;
            drivers &= ~transmitting;
            transmitting = 0;
            if (high()) {
                notify(release);
                rising = release;
                on_rise(release);
            }
        }
    }
    if (phase == Phase::Reply) return;
    if (!high()) {
        if (!reset_seen && now - falling >= ticks(2800)) {
            reset_seen = true;
            phase = Phase::Idle;
            packet = {};
            for (auto &slot : slots) if (slot.device) slot.device->wire_reset();
            ++counts.resets;
            emit(falling + ticks(2800), Event::GlobalReset);
        }
        return;
    }
    if (phase == Phase::Idle) return;
    if (phase == Phase::TalkWait || phase == Phase::ListenStart) {
        if (now - rising <= ticks(260)) return;
        const auto timeout = rising + ticks(260) + 1;
        if (phase == Phase::TalkWait) {
            ++counts.timeouts;
            phase = Phase::Idle;
            emit(timeout, Event::NoResponse);
        } else malformed(timeout);
        return;
    }
    // A final zero at a byte boundary could also begin another byte.
    // Wait beyond the maximum high portion of a bit before committing it.
    if (now - rising <= ticks(91)) return;
    const auto end = rising + ticks(91) + 1;
    if (phase == Phase::Data && bits >= 16 && bits % 8 == 0 &&
        between(rising - falling, 42, 91)) {
        phase = Phase::Idle;
        if (auto *slot = addressed()) {
            ADB_Register data{packet.size};
            std::copy_n(packet.data.begin(), packet.size, data.data);
            slot->device->wire_listen(packet.reg(), data);
        }
        emit(end, Event::Payload);
    } else malformed(end);
}

bool ADBBus::drive(Driver source, bool low, uint64_t now) {
    advance(now);
    bool previous = high();
    if (low) drivers |= static_cast<uint8_t>(source);
    else drivers &= ~static_cast<uint8_t>(source);
    if (low && phase == Phase::Reply) {
        // A new host assertion interrupts a response.
        drivers &= ~transmitting;
        transmitting = 0;
        next = UINT64_MAX;
        phase = Phase::Idle;
        falling = now;
        reset_seen = false;
    }
    if (previous == high()) return false;
    notify(now);
    if (high()) {
        rising = now;
        on_rise(now);
    } else {
        on_fall(now);
        falling = now;
        reset_seen = false;
    }
    return true;
}

void ADBBus::on_fall(uint64_t now) {
    switch (phase) {
        case Phase::Idle: return;
        case Phase::Sync:
            if (!between(now - rising, 42, 91)) return malformed(now);
            phase = Phase::Command;
            bits = 0;
            return;
        case Phase::ListenStart:
            if (!between(now - rising, 140, 260)) return malformed(now);
            phase = Phase::StartBit;
            return;
        case Phase::TalkWait:
            // An externally driven reply is not a new command.
            phase = Phase::Idle;
            return;
        case Phase::Stop: return malformed(now);
        default: break;
    }

    const auto period = now - falling;
    const auto low = rising - falling;
    if (!between(period, 70, 130)) return malformed(now);
    // Allow two MCU cycles of quantization at the duty-cycle boundaries.
    const bool one = low * 2 < period;
    const unsigned duty = one ? 30 : 60;
    constexpr unsigned margin = 2 * 16 * 100;
    if (low * 100 + margin < period * duty || low * 100 > period * (duty + 10) + margin)
        return malformed(now);

    if (phase == Phase::Command) {
        packet.command = (packet.command << 1) | one;
        if (++bits == 8) {
            phase = Phase::Stop;
            for (auto &slot : slots) {
                if (slot.device && slot.device->wire_address() != packet.address() &&
                    slot.device->service_requested())
                    transmitting |= static_cast<uint8_t>(slot.driver);
            }
            if (transmitting) {
                drivers |= transmitting;
                next = now + ticks(200);
                ++counts.requests;
                emit(now, Event::ServiceRequest);
            }
        }
    } else if (phase == Phase::StartBit) {
        if (!one) return malformed(now);
        phase = Phase::Data;
        bits = 0;
    } else {
        if (bits >= packet.data.size() * 8) return malformed(now);
        auto &byte = packet.data[bits / 8];
        byte = (byte << 1) | one;
        packet.size = ++bits / 8;
    }
}

void ADBBus::on_rise(uint64_t now) {
    if (reset_seen) return;
    const auto low = now - falling;
    if (between(low, 560, 1040)) {
        packet = {};
        phase = Phase::Sync;
    } else if (phase == Phase::Stop) {
        if (between(low, 42, 91) || between(low, 140, 260)) command(now);
        else malformed(now);
    } else if (phase != Phase::Idle && !between(low, 21, 91)) {
        malformed(now);
    }
}

void ADBBus::command(uint64_t now) {
    ++counts.commands;
    counts.last_command = packet.command;
    phase = Phase::Idle;
    const unsigned op = packet.command & 15;
    if (op >= 12) {
        phase = Phase::TalkWait;
        emit(now, Event::Talk);
        if (auto *slot = addressed()) {
            const auto reply = slot->device->wire_talk(packet.reg());
            if (reply.size < 2 || reply.size > packet.data.size()) return;
            packet.size = reply.size;
            std::copy_n(reply.data, reply.size, packet.data.begin());
            phase = Phase::Reply;
            transmitting = static_cast<uint8_t>(slot->driver);
            origin = now;
            edge = 0;
            next = now + ticks(200);
        }
    } else if (op >= 8) {
        phase = Phase::ListenStart;
        emit(now, Event::Listen);
    } else if (op == 1) {
        if (auto *slot = addressed()) slot->device->wire_flush();
        emit(now, Event::Flush);
    } else if (op == 0) {
        if (auto *slot = addressed()) slot->device->wire_reset();
        emit(now, Event::DeviceReset);
    } else emit(now, Event::Reserved);
}
