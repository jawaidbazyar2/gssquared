// Optional differential test. Build with scripts/compare_phasor_speech.sh.
#include "Vssi263_bus_wrapper.h"
#include "../../src/devices/mockingboard/PhasorSSI263.hpp"

#include <cstdint>
#include <cstdio>

namespace {
constexpr uint32_t kAppleHz = 1020484;
constexpr uint32_t kFabricClocksPerCycle = 130;
constexpr uint32_t kSamples = 5000;

void clockFabric(Vssi263_bus_wrapper &rtl) {
    rtl.clk = 0;
    rtl.eval();
    rtl.clk = 1;
    rtl.eval();
}

bool compareVoice(uint8_t phone, uint8_t filter) {
    Vssi263_bus_wrapper rtl;
    SSI263 host;
    rtl.rstn = 0;
    rtl.apple_res = rtl.card_enabled = 1;
    rtl.card_mode = 5;
    rtl.votrax_write_strobe = rtl.votrax_wdata = rtl.via_pcr = 0;
    rtl.ssi_write_strobe = rtl.ssi_reg = rtl.ssi_wdata = 0;
    rtl.xck_ce = rtl.audio_tick = 0;
    clockFabric(rtl);
    rtl.rstn = 1;
    const auto write = [&](uint8_t address, uint8_t data) {
        rtl.ssi_reg = address;
        rtl.ssi_wdata = data;
        rtl.ssi_write_strobe = 1;
        clockFabric(rtl);
        rtl.ssi_write_strobe = 0;
        clockFabric(rtl);
        host.write(address, data);
    };
    write(4, filter);
    write(2, 0xA8);
    write(1, 0x40);
    write(0, phone);
    write(3, 0x5A);

    uint32_t phase = kAppleHz - SSI263::kSampleRate;
    uint32_t samples = 0;
    uint32_t audible = 0;
    while (samples < kSamples) {
        phase += SSI263::kSampleRate;
        const bool due = phase >= kAppleHz;
        if (due) {
            phase -= kAppleHz;
        }
        for (uint32_t tick = 0; tick < kFabricClocksPerCycle; ++tick) {
            // Each socket divides the two Q3 rising edges by two.
            rtl.xck_ce = tick == 2 || tick == 67;
            rtl.audio_tick = due && tick == kFabricClocksPerCycle - 1;
            if (rtl.audio_tick) {
                const auto expected = static_cast<int16_t>(rtl.audio);
                const auto actual = static_cast<int16_t>(host.renderSample() * 32768);
                if (actual != expected) {
                    std::fprintf(stderr, "phone %02X filter %02X sample %u: FPGA %d, emulator %d\n",
                                 phone, filter, samples, expected, actual);
                    return false;
                }
                audible += expected != 0;
                ++samples;
            }
            clockFabric(rtl);
        }
        host.clockXck();
    }
    rtl.final();
    if (!audible) {
        std::fprintf(stderr, "phone %02X filter %02X produced only silence\n", phone, filter);
        return false;
    }
    return true;
}
} // namespace

int main() {
    for (uint8_t phone : {0x08, 0x30}) {
        for (uint8_t filter : {0x00, 0x7F, 0x80, 0x81, 0xE7, 0xFF}) {
            if (!compareVoice(phone, filter)) {
                return 1;
            }
        }
    }
    std::puts("SSI-263 RTL comparison passed (12 streams, 60000 PCM samples)");
    return 0;
}
