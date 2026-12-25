#pragma once

#include "VideoScannerII.hpp"

class VideoScannerIIe : public VideoScannerII
{
protected:
    static constexpr uint8_t delay_lut_iie[static_cast<uint8_t>(vs_mode_switch_t::COUNT)] = {
        // TEXT, MIXED, PAGE2, HIRES, STORE80, COL80, ALTCHAR, DBLRES, SHR
        // TEXT and MIXED clock through the graphics latch below.
        0, 0, 0, 0, 0, 0, 0, 1, 1
    };

    inline virtual bool supports_dblres() const override { return true; }
    inline uint8_t mode_change_delay(vs_mode_switch_t sw) const override {
        return delay_lut_iie[static_cast<uint8_t>(sw)];
    }

    static constexpr uint8_t graphics_mask = F_GRAF | F_MIXED;
    uint8_t gr1 = 0;
    Scan_t pending{};
    bool pending_visible = false;

public:
    VideoScannerIIe(MMU_II *mmu);

    void reset() override {
        VideoScannerII::reset();
        gr1 = vmode & graphics_mask;
        pending_visible = false;
    }

    bool vbl_at_cpu_access() const override {
        // Model NTSC IIe RDVBL with the counters advanced by the CPU phase.
        // The floating bus and reported H/V still describe the previous fetch.
        const uint32_t next = scan_index + 1;
        return next >= 192 * 65 && next < cycles_per_frame;
    }

    virtual void video_cycle() override;
    virtual void init_video_addresses() override;
};

void init_mb_video_scanner_iie(computer_t *computer, SlotType_t slot);

