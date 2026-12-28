/*
 *   Emulated time for the Z8S180 processor and board devices.
 *   The board converts its own clock ticks to this type. The CPU and its serial
 *   ports compare deadlines with it; as_seconds gives a device the value in
 *   seconds. A deadline is the emulated instant when a device
 *   must run next. It has no relation to the host computer's wall clock.
 *
 *   An attosecond is 10^-18 seconds. Values store whole seconds and an
 *   attosecond fraction. PHI is the Z180 clock; a half-PHI is half a clock
 *   period. Integer periods are truncated once, so splitting work into
 *   scheduler slices does not add rounding at each instruction. The never
 *   value means no pending event, rather than a large physical delay.
 *
 *   These are software types, owned by the CPU or device containing them.
 *   Hardware clock rules are in Zilog
 *   UM005004-0918 pp. 19-30; the representation and rounding here are model
 *   choices.
 */

#pragma once
#include <algorithm>
#include <cstring>
#include <cassert>
#include <cstdint>
#include <functional>

// An oscillator rate in Hz with its period in attoseconds, truncated once.
// Conversions use the stored period instead of a division for each call.
struct Z180Rate {
    uint32_t hz = 0;
    uint64_t period = 0;
    Z180Rate(uint32_t hz = 0) : hz(hz), period(hz ? 1'000'000'000'000'000'000ULL / hz : 0) {}
};

// A value containing an emulated instant or duration. Arithmetic returns new
// values; it neither advances a device nor schedules a callback.
class Z180Time {
public:
    static constexpr int64_t units_per_second = 1'000'000'000'000'000'000LL;
    static const Z180Time zero, never;
    // Integer emulator time, not a chip register; fraction stays in [0, 10^18)
    // so comparison and addition do not need wide arithmetic in the bus hot path.
    constexpr Z180Time(int64_t seconds = 0, int64_t units = 0)
        : whole(seconds + units / units_per_second), fraction(units % units_per_second) {
        if (fraction < 0) { --whole; fraction += units_per_second; }
    }
    // Split whole seconds before multiplying a truncated tick period; this
    // keeps oscillator rounding independent of the caller execution batch size.
    static Z180Time from_ticks(uint64_t ticks, Z180Rate rate) {
        if (!rate.hz) return never;
        if (ticks < rate.hz) return normalized(0, ticks * rate.period);
        return normalized(ticks / rate.hz, (ticks % rate.hz) * rate.period);
    }
    // Convert changed binary64 deadlines exactly; this is not a per-cycle path.
    static Z180Time from_seconds(double seconds) {
        assert(seconds >= 0);
        if (seconds >= 1'000'000'000.0) return never;
        uint64_t bits;
        std::memcpy(&bits, &seconds, sizeof(bits));
        // Decode IEEE-754 binary64 into integer mantissa times a power of two.
        // Round any discarded fraction upward so a deadline cannot fire early.
        unsigned const exponent = (bits >> 52) & 0x7ff;
        uint64_t const mantissa = (bits & ((uint64_t(1) << 52) - 1)) | (exponent ? uint64_t(1) << 52 : 0);
        unsigned const shift = exponent ? 1075 - exponent : 1074;
        unsigned __int128 const product = (unsigned __int128)mantissa * units_per_second;
        if (shift >= 128) return Z180Time(0, product != 0);
        unsigned __int128 const units = (product >> shift) + ((product & (((unsigned __int128)1 << shift) - 1)) != 0);
        return normalized(int64_t(units / units_per_second), int64_t(units % units_per_second));
    }
    // Round a deadline forward to a clock edge so an access cannot happen early.
    uint64_t ceil_ticks(Z180Rate rate) const {
        return uint64_t(seconds()) * rate.hz + (uint64_t(attoseconds()) + rate.period - 1) / rate.period;
    }
    // Count only complete periods when converting elapsed time to a clock budget.
    uint64_t floor_ticks(Z180Rate rate) const {
        return uint64_t(seconds()) * rate.hz + uint64_t(attoseconds()) / rate.period;
    }
    // Return the period of rate clocks per second; zero rate yields never.
    static Z180Time from_hz(uint32_t rate) { return from_ticks(1, rate); }
    // Whole signed seconds, truncated toward zero for callers using a signed fraction.
    int64_t seconds() const { return whole + (whole < 0 && fraction != 0); }
    // Signed remainder after seconds(), in units of 10^-18 seconds.
    int64_t attoseconds() const { return whole < 0 && fraction ? fraction - units_per_second : fraction; }
    // The time in seconds for a device that counts in them. Rounding can put it
    // just below the deadline that from_seconds made of the same value.
    double as_seconds() const { return double(whole) + double(fraction) / units_per_second; }
    // Test the reserved no-deadline range, beginning at one billion seconds.
    bool is_never() const { return whole >= 1'000'000'000; }
    // Add durations (or a duration to an instant), carrying the fraction; never propagates.
    friend Z180Time operator+(Z180Time a, Z180Time b) {
        if (a.is_never() || b.is_never()) return never;
        int64_t units = a.fraction + b.fraction;
        int64_t seconds = a.whole + b.whole;
        if (units >= units_per_second) { units -= units_per_second; ++seconds; }
        return normalized(seconds, units);
    }
    // Subtract instants/durations and borrow a second when needed; never on the left propagates.
    friend Z180Time operator-(Z180Time a, Z180Time b) {
        if (a.is_never()) return never;
        int64_t units = a.fraction - b.fraction;
        int64_t seconds = a.whole - b.whole;
        if (units < 0) { units += units_per_second; --seconds; }
        return normalized(seconds, units);
    }
    // Compare normalized values, including the never sentinel.
    friend bool operator==(Z180Time a, Z180Time b) { return a.whole == b.whole && a.fraction == b.fraction; }
    // True when the two instants/durations differ.
    friend bool operator!=(Z180Time a, Z180Time b) { return !(a == b); }
    // Order by whole seconds, then fraction; finite times precede never.
    friend bool operator<(Z180Time a, Z180Time b) {
        return a.whole < b.whole || (a.whole == b.whole && a.fraction < b.fraction);
    }
    // True when a follows b in emulated time.
    friend bool operator>(Z180Time a, Z180Time b) { return b < a; }
    // True when a is no later than b.
    friend bool operator<=(Z180Time a, Z180Time b) { return !(b < a); }
    // True when a is no earlier than b.
    friend bool operator>=(Z180Time a, Z180Time b) { return !(a < b); }

private:
    int64_t whole, fraction;
    // Construct from an already normalized fraction, avoiding another division.
    static Z180Time normalized(int64_t seconds, int64_t units) {
        Z180Time t;
        t.whole = seconds; t.fraction = units;
        return t;
    }
};
inline const Z180Time Z180Time::zero{};
inline const Z180Time Z180Time::never{1'000'000'000};

// Device-owned deadline record. The owner checks deadline and calls its own handler.
// period=never makes a one-shot timer. now must be bound before adjust.
struct Z180Timer {
    Z180Time deadline = Z180Time::never, period = Z180Time::never;
    std::function<Z180Time()> now;
    // Schedule a peripheral relative to its emulated clock, not wall-clock time.
    // delay is relative to now(); repeat is the interval or never for one shot.
    void adjust(Z180Time delay, Z180Time repeat = Z180Time::never) {
        deadline = now() + delay;
        period = repeat;
    }
    // Return whether this device has scheduled a finite deadline.
    bool enabled() const { return !deadline.is_never(); }
    // Advance from the previous deadline so repeated events do not accumulate
    // caller dispatch latency.
    void expire() { deadline = period.is_never() ? Z180Time::never : deadline + period; }
};
