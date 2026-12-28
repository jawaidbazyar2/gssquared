/*
 *   Emulated time for the Z180 and its board: whole seconds plus a fraction in
 *   attoseconds (10^-18 s). Z180Time::never means no event.
 *
 *   Z180Rate truncates a clock period to whole attoseconds once, and every
 *   conversion uses that value, so a tick has the same time no matter how many
 *   steps the count took.
 */
#pragma once
#include <algorithm>
#include <cstring>
#include <cassert>
#include <cstdint>
#include <functional>

// Clock rate in Hz and its period in attoseconds.
struct Z180Rate {
    uint32_t hz = 0;
    uint64_t period = 0;
    Z180Rate(uint32_t hz = 0) : hz(hz), period(hz ? 1'000'000'000'000'000'000ULL / hz : 0) {}
};

class Z180Time {
public:
    static constexpr int64_t units_per_second = 1'000'000'000'000'000'000LL;
    static const Z180Time zero, never;
    // fraction is always 0 to 10^18 - 1, so comparing and adding need only
    // 64-bit integers. These run very often in the core.
    constexpr Z180Time(int64_t seconds = 0, int64_t units = 0)
        : whole(seconds + units / units_per_second), fraction(units % units_per_second) {
        if (fraction < 0) { --whole; fraction += units_per_second; }
    }
    // Whole seconds are exact; only ticks of the last second use the truncated
    // period. So the period error doesn't grow over a long run.
    static Z180Time from_ticks(uint64_t ticks, Z180Rate rate) {
        if (!rate.hz) return never;
        if (ticks < rate.hz) return normalized(0, ticks * rate.period);
        return normalized(ticks / rate.hz, (ticks % rate.hz) * rate.period);
    }
    // Exact but slow conversion, meant for deadline changes, not for every bus
    // cycle.
    static Z180Time from_seconds(double seconds) {
        assert(seconds >= 0);
        if (seconds >= 1'000'000'000.0) return never;
        uint64_t bits;
        std::memcpy(&bits, &seconds, sizeof(bits));
        // Split the double into mantissa and exponent. Rounds up, so that a
        // deadline is never early.
        unsigned const exponent = (bits >> 52) & 0x7ff;
        uint64_t const mantissa = (bits & ((uint64_t(1) << 52) - 1)) | (exponent ? uint64_t(1) << 52 : 0);
        unsigned const shift = exponent ? 1075 - exponent : 1074;
        unsigned __int128 const product = (unsigned __int128)mantissa * units_per_second;
        if (shift >= 128) return Z180Time(0, product != 0);
        unsigned __int128 const units = (product >> shift) + ((product & (((unsigned __int128)1 << shift) - 1)) != 0);
        return normalized(int64_t(units / units_per_second), int64_t(units % units_per_second));
    }
    // First clock edge at or after this time.
    uint64_t ceil_ticks(Z180Rate rate) const {
        return uint64_t(seconds()) * rate.hz + (uint64_t(attoseconds()) + rate.period - 1) / rate.period;
    }
    // Clock periods completed at this time.
    uint64_t floor_ticks(Z180Rate rate) const {
        return uint64_t(seconds()) * rate.hz + uint64_t(attoseconds()) / rate.period;
    }
    static Z180Time from_hz(uint32_t rate) { return from_ticks(1, rate); }
    // Whole seconds, rounded toward zero, and the remainder, with the same
    // sign.
    int64_t seconds() const { return whole + (whole < 0 && fraction != 0); }
    int64_t attoseconds() const { return whole < 0 && fraction ? fraction - units_per_second : fraction; }
    // For devices that calculate in seconds. A double has fewer digits, so this
    // can be slightly below the value given to from_seconds().
    double as_seconds() const { return double(whole) + double(fraction) / units_per_second; }
    bool is_never() const { return whole >= 1'000'000'000; }
    // never plus anything is never.
    friend Z180Time operator+(Z180Time a, Z180Time b) {
        if (a.is_never() || b.is_never()) return never;
        int64_t units = a.fraction + b.fraction;
        int64_t seconds = a.whole + b.whole;
        if (units >= units_per_second) { units -= units_per_second; ++seconds; }
        return normalized(seconds, units);
    }
    friend Z180Time operator-(Z180Time a, Z180Time b) {
        if (a.is_never()) return never;
        int64_t units = a.fraction - b.fraction;
        int64_t seconds = a.whole - b.whole;
        if (units < 0) { units += units_per_second; --seconds; }
        return normalized(seconds, units);
    }
    friend bool operator==(Z180Time a, Z180Time b) { return a.whole == b.whole && a.fraction == b.fraction; }
    friend bool operator!=(Z180Time a, Z180Time b) { return !(a == b); }
    friend bool operator<(Z180Time a, Z180Time b) {
        return a.whole < b.whole || (a.whole == b.whole && a.fraction < b.fraction);
    }
    friend bool operator>(Z180Time a, Z180Time b) { return b < a; }
    friend bool operator<=(Z180Time a, Z180Time b) { return !(b < a); }
    friend bool operator>=(Z180Time a, Z180Time b) { return !(a < b); }

private:
    int64_t whole, fraction;
    static Z180Time normalized(int64_t seconds, int64_t units) {
        Z180Time t;
        t.whole = seconds; t.fraction = units;
        return t;
    }
};
inline const Z180Time Z180Time::zero{};
inline const Z180Time Z180Time::never{1'000'000'000};

// Device deadline. A device compares deadline with the current time and runs
// its event itself. period is the time between events, never for a single one.
// Set now, which returns the current time, before calling adjust().
struct Z180Timer {
    Z180Time deadline = Z180Time::never, period = Z180Time::never;
    std::function<Z180Time()> now;
    // First event after delay, then every repeat.
    void adjust(Z180Time delay, Z180Time repeat = Z180Time::never) {
        deadline = now() + delay;
        period = repeat;
    }
    bool enabled() const { return !deadline.is_never(); }
    // Count the next event from the deadline, not from the call, so that a late
    // call doesn't shift later events.
    void expire() { deadline = period.is_never() ? Z180Time::never : deadline + period; }
};
