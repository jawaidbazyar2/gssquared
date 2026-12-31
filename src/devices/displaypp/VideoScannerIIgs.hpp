#pragma once

#include "VideoScannerII.hpp"

class VideoScannerIIgs : public VideoScannerII
{
    static constexpr uint32_t PRESET_CYCLE = 256 * 65;
    static constexpr uint32_t EXTRA_CYCLES = PAL_FRAME_CYCLES - SCANNER_LUT_SIZE;
    static constexpr uint16_t SA_TIMING_ONLY = 0x100;
    uint32_t requested_cycles = SCANNER_LUT_SIZE;
    uint32_t lut_offset = 0;

protected:
    static constexpr uint8_t delay_lut_iigs[static_cast<uint8_t>(vs_mode_switch_t::COUNT)] = {
        // TEXT, MIXED, PAGE2, HIRES, STORE80, COL80, ALTCHAR, DBLRES, SHR
        1, 1, 0, 0, 0, 0, 0, 1, 1
    };

    inline virtual bool supports_dblres() const override { return true; }
    // TODO(timing) Remove this override after validating IIgs without lookback.
    bool patch_last_sample_flags() const override { return true; }
    inline uint8_t mode_change_delay(vs_mode_switch_t sw) const override {
        return delay_lut_iigs[static_cast<uint8_t>(sw)];
    }
    uint8_t palette_index = 0;
public:
    VideoScannerIIgs(MMU_II *mmu);

    void set_pal(bool pal, bool next_slot = false);
    void set_video_mode() override;
    void reset() override;
    virtual void video_cycle() override;
    virtual void init_video_addresses() override;
    virtual void dump_cycles() ;
};

//void init_mb_video_scanner_iie(computer_t *computer, SlotType_t slot);

