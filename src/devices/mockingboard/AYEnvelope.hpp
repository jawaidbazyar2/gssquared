#pragma once

#include <array>
#include <cstdint>

namespace Ay8910Envelope {

// Appletini's YM2149 core is clocked from the 1.020484 MHz Apple II bus
// clock. Phasor native mode supplies two chip clock enables per bus cycle.
inline constexpr double kMasterClockHz = 1020484.0;

// AY8910 half of Appletini hdl/apple/YM2149.sv's 64-entry DAC table.
inline constexpr std::array<uint8_t, 32> kDacLevels = {
    0x00, 0x00, 0x03, 0x03, 0x04, 0x04, 0x06, 0x06,
    0x0a, 0x0a, 0x0f, 0x0f, 0x15, 0x15, 0x22, 0x22,
    0x28, 0x28, 0x41, 0x41, 0x5b, 0x5b, 0x72, 0x72,
    0x90, 0x90, 0xb5, 0xb5, 0xd7, 0xd7, 0xff, 0xff,
};

// Appletini mix2_to_pcm/mix4_to_pcm converts each eight-bit DAC contribution
// to signed card PCM with a four-bit left shift.  Express that exact scale in
// the host's normalized float domain: one full-scale AY voice is therefore
// 255 * 16 / 32768, not 0.25. Two three-voice AYs can then fill one Phasor
// channel without being clipped before speech is added.
inline constexpr float kDacCodeToFloat = 16.0f / 32768.0f;

inline constexpr float envelopeVolume(uint8_t level) noexcept {
    return static_cast<float>(kDacLevels[level & 0x1f]) *
           kDacCodeToFloat;
}

inline constexpr float fixedVolume(uint8_t setting) noexcept {
    const uint8_t level = setting & 0x0f;
    // The RTL expands a four-bit fixed volume as {level, level[3]} before
    // indexing the 32-entry AY DAC table.
    const uint8_t dac_index = static_cast<uint8_t>((level << 1) | (level >> 3));
    return envelopeVolume(dac_index);
}

// Cycle-exact port of the envelope divider and state machine in Appletini's
// hdl/apple/YM2149.sv (SEL=0). One call to clock() represents one asserted
// master-clock enable. Keeping ena_div and env_ena as registered state
// preserves the RTL's nonblocking-assignment ordering and one-clock pipeline.
struct State {
    uint16_t envelope_period = 0;
    uint8_t envelope_shape = 0;
    uint16_t envelope_counter = 0;
    uint8_t envelope_output = 31;
    bool envelope_hold = false;
    bool envelope_increment = false;

    void reset() noexcept {
        divider_counter = 0;
        divider_enable = false;
        envelope_period = 0;
        writeShape(0);
    }

    void writeShape(uint8_t shape) noexcept {
        envelope_shape = shape & 0x0f;
        envelope_counter = 0;
        envelope_enable = false;
        envelope_hold = false;
        envelope_increment = (envelope_shape & 0x04) != 0;
        envelope_output = envelope_increment ? 0 : 31;
    }

    // Returns true when the envelope state machine consumed env_ena during
    // this master clock. The output can remain unchanged for held endpoints.
    bool clock(bool reset_pulse = false) noexcept {
        const bool old_divider_enable = divider_enable;
        const bool old_envelope_enable = envelope_enable;

        if (divider_counter == 0) {
            divider_counter = 7;
            divider_enable = true;
        } else {
            --divider_counter;
            divider_enable = false;
        }

        envelope_enable = false;
        if (reset_pulse) {
            envelope_counter = 0;
        } else if (old_divider_enable) {
            const uint16_t compare = envelope_period == 0
                ? 0
                : static_cast<uint16_t>(envelope_period - 1);
            if (envelope_counter >= compare) {
                envelope_counter = 0;
                envelope_enable = true;
            } else {
                ++envelope_counter;
            }
        }

        if (!reset_pulse && old_envelope_enable) {
            advanceEnvelope();
        }
        return !reset_pulse && old_envelope_enable;
    }

private:
    uint8_t divider_counter = 0;
    bool divider_enable = false;
    bool envelope_enable = false;

    void advanceEnvelope() noexcept {
        const uint8_t old_output = envelope_output;
        const bool old_hold = envelope_hold;
        const bool old_increment = envelope_increment;

        if (!old_hold) {
            envelope_output = static_cast<uint8_t>(
                (old_output + (old_increment ? 1 : 31)) & 0x1f);
        }

        const bool is_bottom = old_output == 0;
        const bool is_bottom_plus_one = old_output == 1;
        const bool is_top_minus_one = old_output == 30;
        const bool is_top = old_output == 31;

        if ((envelope_shape & 0x08) == 0) {
            if (!old_increment) {
                if (is_bottom_plus_one) {
                    envelope_hold = true;
                }
            } else if (is_top) {
                envelope_hold = true;
            }
        } else if ((envelope_shape & 0x01) != 0) {
            if (!old_increment) {
                if ((envelope_shape & 0x02) != 0) {
                    if (is_bottom) {
                        envelope_hold = true;
                    }
                } else if (is_bottom_plus_one) {
                    envelope_hold = true;
                }
            } else if ((envelope_shape & 0x02) != 0) {
                if (is_top) {
                    envelope_hold = true;
                }
            } else if (is_top_minus_one) {
                envelope_hold = true;
            }
        } else if ((envelope_shape & 0x02) != 0) {
            if (!old_increment) {
                if (is_bottom_plus_one) {
                    envelope_hold = true;
                }
                if (is_bottom) {
                    envelope_hold = false;
                    envelope_increment = true;
                }
            } else {
                if (is_top_minus_one) {
                    envelope_hold = true;
                }
                if (is_top) {
                    envelope_hold = false;
                    envelope_increment = false;
                }
            }
        }
    }
};

} // namespace Ay8910Envelope
