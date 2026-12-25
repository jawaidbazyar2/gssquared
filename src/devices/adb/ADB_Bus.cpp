#include "ADB_Bus.hpp"

// Apple IIgs Hardware Reference, table 6-8. The final stop bit has no
// following falling edge, so check its low time against the full cell range.
namespace {
bool between(uint64_t duration, unsigned min_us, unsigned max_us) {
    return duration >= ADBBus::ticks(min_us) && duration <= ADBBus::ticks(max_us);
}
}

void ADBBus::reset() {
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

void ADBBus::advance(uint64_t now) {
    if (!high()) {
        if (!reset_seen && now - falling >= ticks(2800)) {
            reset_seen = true;
            phase = Phase::Idle;
            packet = {};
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
        emit(end, Event::Payload);
    } else malformed(end);
}

bool ADBBus::drive(Driver source, bool low, uint64_t now) {
    advance(now);
    bool previous = high();
    if (low) drivers |= static_cast<uint8_t>(source);
    else drivers &= ~static_cast<uint8_t>(source);
    if (previous == high()) return false;
    emit(now, high() ? Event::High : Event::Low);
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
            // No responding peripherals yet. Do not decode replies as commands.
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
        if (++bits == 8) phase = Phase::Stop;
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
    } else if (op >= 8) {
        phase = Phase::ListenStart;
        emit(now, Event::Listen);
    } else if (op == 1) emit(now, Event::Flush);
    else if (op == 0) emit(now, Event::DeviceReset);
    else emit(now, Event::Reserved);
}
