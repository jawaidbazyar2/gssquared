// Compare the production SSI interface against the F1.3.11 bus wrapper.
// Build with scripts/compare_phasor_speech.sh.
#include "Vssi263_bus_wrapper.h"
#include "../../../src/devices/mockingboard/PhasorSSI263.hpp"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>

namespace {
class VoiceComparison {
public:
    VoiceComparison() {
        rtl_.card_enabled = rtl_.apple_res = 1;
        rtl_.card_mode = 5;
        rtl_.via_pcr = rtl_.votrax_write_strobe = rtl_.votrax_wdata = 0;
        rtl_.ssi_write_strobe = rtl_.ssi_reg = rtl_.ssi_wdata = 0;
        rtl_.xck_ce = rtl_.audio_tick = rtl_.rstn = 0;
        fabricClocks(3);
        rtl_.rstn = 1;
        fabricClocks(3);
    }

    void write(uint8_t reg, uint8_t data) {
        model_.write(reg, data);
        rtl_.ssi_reg = reg;
        rtl_.ssi_wdata = data;
        rtl_.ssi_write_strobe = 1;
        fabricClocks(1);
        rtl_.ssi_write_strobe = 0;
        fabricClocks(3); // Register the write through the Apple bus wrapper.
    }

    void run(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            // Q3 has two rising edges per effective XCK. The audio request
            // deliberately coincides with the second edge. The published
            // sample must include that tick's source and tract update.
            rtl_.xck_ce = 1;
            fabricClocks(1);
            rtl_.xck_ce = 0;
            fabricClocks(64);
            model_.clockXck();
            phase_ += SSI263::kSampleRate;
            if (phase_ >= kAppleHz) {
                if (expected_) throw std::runtime_error("missing native sample");
                phase_ -= kAppleHz;
                rtl_.audio_tick = 1;
                expected_ = static_cast<int16_t>(model_.renderSample() * 32768);
            }
            rtl_.xck_ce = 1;
            fabricClocks(1);
            rtl_.xck_ce = rtl_.audio_tick = 0;
            fabricClocks(64);
            ++ticks_;
        }
    }

    void warmReset() {
        fabricClocks(128);
        model_.reset(false);
        rtl_.apple_res = 0;
        fabricClocks(3);
        rtl_.audio_tick = 1;
        expected_ = static_cast<int16_t>(model_.renderSample() * 32768);
        fabricClocks(1);
        rtl_.audio_tick = 0;
        fabricClocks(3);
        rtl_.apple_res = 1;
        fabricClocks(3);
        compareStatus();
    }

    void compareStatus() const {
        if (model_.ready() != bool(rtl_.ssi_d7) ||
            (model_.ready() && model_.interruptsEnabled()) != bool(rtl_.direct_irq)) {
            std::fprintf(stderr, "XCK %u: D7 emulator %u FPGA %u; IRQ emulator %u FPGA %u\n",
                         ticks_, model_.ready(), rtl_.ssi_d7, model_.ready() && model_.interruptsEnabled(),
                         rtl_.direct_irq);
            throw std::runtime_error("SSI bus status mismatch");
        }
    }

    unsigned finish() {
        fabricClocks(128);
        if (expected_ || audible_ < 100) throw std::runtime_error("incomplete or silent trace");
        rtl_.final();
        return samples_;
    }

    uint32_t fingerprint() const { return fingerprint_; }

private:
    static constexpr uint32_t kAppleHz = 1020484;
    Vssi263_bus_wrapper rtl_;
    SSI263 model_;
    std::optional<int16_t> expected_;
    unsigned phase_ = 0, ticks_ = 0, samples_ = 0, audible_ = 0;
    uint32_t fingerprint_ = 2166136261u;

    void fabricClocks(unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            rtl_.clk = 0;
            rtl_.eval();
            rtl_.clk = 1;
            rtl_.eval();
            if (!rtl_.audio_valid) continue;
            const auto value = static_cast<int16_t>(rtl_.audio);
            if (!expected_ || value != *expected_) {
                std::fprintf(stderr, "sample %u XCK %u: emulator %d FPGA %d\n",
                             samples_, ticks_, expected_.value_or(0), value);
                throw std::runtime_error("SSI sample mismatch");
            }
            expected_.reset();
            ++samples_;
            audible_ += value != 0;
            const auto bits = static_cast<uint16_t>(value);
            fingerprint_ = (fingerprint_ ^ (bits & 0xFF)) * 16777619u;
            fingerprint_ = (fingerprint_ ^ (bits >> 8)) * 16777619u;
        }
    }
};

// Reproduce the short reference fingerprints used by the standalone CTest.
void referenceFingerprint(uint8_t phone) {
    VoiceComparison bench;
    bench.write(0, 0xC0 | phone);
    bench.write(1, 0x58);
    bench.write(2, 0xF0);
    bench.write(4, 231);
    bench.write(3, 0x0F);
    bench.run(32000);
    const unsigned samples = bench.finish();
    std::printf("phone %02X: %u samples, FNV-1a %08X\n", phone, samples, bench.fingerprint());
}

unsigned compareSequence(uint8_t seed) {
    VoiceComparison bench;
    bench.write(0, 0xF1);
    bench.write(1, 0x58);
    bench.write(2, 0xF0);
    bench.write(4, 231);
    bench.write(3, 0x0F);
    bench.run(8192);
    bench.compareStatus();
    bench.write(1, seed); // Acknowledge a pending request without restarting.
    bench.compareStatus();
    for (unsigned i = 0; i < 64; ++i) {
        const auto phone = static_cast<uint8_t>((i * 17 + seed) % 64);
        bench.write(0, 0xC0 | phone);
        bench.write(4 + (i % 4), static_cast<uint8_t>(i * 37)); // FILFREQ aliases.
        bench.run(1097);
        bench.write(1, static_cast<uint8_t>(i * 23));
        bench.write(2, static_cast<uint8_t>(0xC0 | (phone & 0x0F)));
        bench.run(3449);
        if (i % 16 == 15) {
            bench.write(3, 0x80);
            bench.run(1024);
            bench.write(3, 0x4F);
        }
        if (i == 31) {
            bench.warmReset();
            bench.write(3, 0x6F);
        }
        bench.compareStatus();
    }
    return bench.finish();
}
} // namespace

int main() {
    try {
        referenceFingerprint(0x31);
        referenceFingerprint(0x30);
        const unsigned first = compareSequence(8);
        const unsigned second = compareSequence(48);
        std::printf("F1.3.11 SSI voices: %u exact PCM comparisons across two 64-phone sequences\n",
                    first + second);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
