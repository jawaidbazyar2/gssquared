#pragma once

#include <cstdint>
#include <cstdio>
#include <deque>
#include <vector>
#include "AYEnvelope.hpp"
#include "AYToneNoise.hpp"
#include "debug.hpp"
#include "PhasorAudio.hpp"
#include "util/EventTimer.hpp"
#include "util/InterruptController.hpp"
#include "util/AudioSystem.hpp"
#include "NClock.hpp"
#include <cmath>

enum AY_Registers {
    A_Tone_Low = 0,
    A_Tone_High = 1,
    B_Tone_Low = 2,
    B_Tone_High = 3,
    C_Tone_Low = 4,
    C_Tone_High = 5,
    Noise_Period = 6,
    Mixer_Control = 7,
    Ampl_A = 8, // 10,
    Ampl_B = 9, // 11,
    Ampl_C = 10, // 12,
    Envelope_Period_Low = 11, // 13,
    Envelope_Period_High = 12, // 14,
    Envelope_Shape = 13, // 15,
    Unknown_14 = 14,
    Unknown_15 = 15,
};


struct filter_state {
    float last_sample;
    float alpha;
};

#define AY_8913_REGISTER_COUNT 16

// Result of a Mockingboard bus-cycle as seen by the AY chip.
// drove_data is true when the AY drove the data bus (read command),
// in which case `data` holds the byte to be latched into the VIA IRA.
struct AyBusResult {
    bool    drove_data;
    uint8_t data;
};

// Phasor audio shares one stream. Use the 48 kHz timebase of the verified
// Appletini SSI-263 backend; AY event timing is resampled onto this rate.
constexpr uint32_t OUTPUT_SAMPLE_RATE_INT = PhasorAudio::kSampleRate;

// Event to represent register changes with timestamps
struct RegisterEvent {
    double timestamp;      // Time in seconds when this event occurs
    uint8_t chip_index;    // Which AY chip (0 or 1)
    uint8_t register_num;  // Which register (0-15), or AY_RESET_EVENT
    uint8_t value;         // New register value, or RESET level (1 asserted)
    
    // For sorting events by timestamp
    bool operator<(const RegisterEvent& other) const {
        return timestamp < other.timestamp;
    }
};

inline constexpr uint8_t AY_RESET_EVENT = 0xff;

namespace Ay8910Audio {

// Appletini hdl/apple/YM2149.sv gates each channel with
//   (tone disabled OR tone output) AND (noise disabled OR noise output).
// A disabled generator is therefore forced open; tone and noise are never
// additive audio sources and can never double the selected channel volume.
inline constexpr float gatedChannelOutput(bool tone_disabled,
                                          bool tone_output,
                                          bool noise_disabled,
                                          bool noise_output,
                                          float volume) noexcept {
    const bool gate = (tone_disabled || tone_output) &&
                      (noise_disabled || noise_output);
    return gate ? volume : 0.0f;
}

} // namespace Ay8910Audio

 class AY8910s {
    private:
        using ToneChannel = Ay8910ToneNoise::ToneChannel;

        // Constants
        static constexpr double MASTER_CLOCK = Ay8910Envelope::kMasterClockHz;
        static constexpr float FILTER_CUTOFF = 0.3f; // Filter coefficient (0-1) (lower is more aggressive)
        
        static constexpr float get_volume(uint8_t volsetting) {
            return Ay8910Envelope::fixedVolume(volsetting);
        }

    public:
        AY8910s(std::vector<float>* buffer, EventTimer *event_timer,  NClock *clock, AudioSystem *audio_system /* , InterruptController *irq_control, uint8_t slot */) 
            : current_time(0.0), master_time_accumulator(0.0),
              audio_buffer(buffer), audio_system(audio_system) {
            // Initialize per-chip bus address latch to "invalid / no register
            // selected" so writes without a preceding LATCH are ignored
            // (matches AY8913 power-on/reset behavior; audited by mb-audit
            // TestAYLatchAddress / TestAYReadHiZ).
            reg_num[0] = 0xFF;
            reg_num[1] = 0xFF;
            // Initialize chips
            for (int c = 0; c < 2; c++) {
                resetChipPlaybackState(chips[c]);
                live_reset_asserted[c] = false;
                playback_reset_asserted[c] = false;
                for (int r = 0; r < AY_8913_REGISTER_COUNT; ++r) {
                    chips[c].live_registers[r] = 0;
                }
            }
            for (int i = 0; i < 7; i++) {
                filters[i].last_sample = 0.0f;
            }
            for (int i = 0; i < 3; i++) {
                setChannelAlpha(0, i);
                setChannelAlpha(1, i);
            }
        }
        
        // Set the audio buffer
        void setAudioBuffer(std::vector<float>* buffer) {
            audio_buffer = buffer;
        }

        // A Phasor clocks all four AYs at twice the Mockingboard rate while
        // its native mode is selected. Keep the multiplier in the synth so
        // queued register events and oscillator/envelope state remain
        // continuous when software changes card modes.
        void setClockMultiplier(uint8_t multiplier) {
            clock_multiplier = multiplier == 2 ? 2 : 1;
        }
        
        void reset() {
            pending_events.clear();
            master_time_accumulator = 0.0;
            for (int c = 0; c < 2; c++) {
                resetChipPlaybackState(chips[c]);
                live_reset_asserted[c] = false;
                playback_reset_asserted[c] = false;
                for (int r = 0; r < AY_8913_REGISTER_COUNT; ++r) {
                    chips[c].live_registers[r] = 0;
                }
                // Invalidate the AY register-address latch on reset (see
                // constructor comment). Any value >= AY_8913_REGISTER_COUNT
                // serves as the sentinel for "no register selected".
                reg_num[c] = 0xFF;
            }
            for (filter_state& filter : filters) {
                filter.last_sample = 0.0f;
            }
            // Zero the R-channel decorrelation delay line so reset produces
            // a clean output with no residual samples from the previous run.
            for (size_t i = 0; i < MONO_DECORR_DELAY; i++) r_delay_buf[i] = 0.0f;
            r_delay_idx = 0;
        }

        // Handle one Mockingboard bus cycle as driven by the paired 6522's
        // Port B (control) and Port A (data) lines. This owns the AY bus
        // protocol (BDIR/BC1/~RESET) so the VIA stays a generic MOS 6522.
        //
        // pb bit layout as wired on a Mockingboard:
        //   bit 0 = BC1
        //   bit 1 = BDIR
        //   bit 2 = ~RESET (active low)
        // (BDIR, BC1): 00 inactive, 01 read, 10 write, 11 latch address.
        //
        // Returns { drove_data=true, data } on read cycles so the board
        // can latch the byte into the matching VIA IRA.
        AyBusResult busCycle(uint8_t chip_index, uint8_t pa, uint8_t pb, double time_seconds) {
            if (chip_index > 1) return { false, 0 };

            const bool reset_asserted = (pb & 0b100) == 0;
            setResetLine(chip_index, reset_asserted, time_seconds);

            // ~RESET asserted: zero all 16 registers at this timestamp and
            // invalidate the address latch. A subsequent WRITE (without a new
            // LATCH) must be ignored, and a subsequent READ must produce HiZ
            // (no data driven onto Port A).
            if (reset_asserted) {
                return { false, 0 };
            }

            switch (pb & 0b011) {
                case 0b11: // latch address
                    // Real AY8913 decodes the full 8-bit address on Port A.
                    // Any value with the high nibble non-zero (or any value
                    // >= AY_8913_REGISTER_COUNT) is "unmatched" and leaves
                    // the chip with no register selected. Store the raw byte
                    // and let the WRITE/READ cases validate it.
                    reg_num[chip_index] = pa;
                    if (DEBUG(DEBUG_MOCKINGBOARD)) printf("AY busCycle: latch chip %u reg %02x\n", chip_index, reg_num[chip_index]);
                    return { false, 0 };
                case 0b10: // write
                    if (reg_num[chip_index] < AY_8913_REGISTER_COUNT) {
                        queueRegisterChange(time_seconds, chip_index, reg_num[chip_index], pa);
                        if (DEBUG(DEBUG_MOCKINGBOARD)) printf("AY busCycle: write [%lf] chip %u reg %02x val %02x\n", time_seconds, chip_index, reg_num[chip_index], pa);
                    } else {
                        if (DEBUG(DEBUG_MOCKINGBOARD)) printf("AY busCycle: write ignored (unlatched) chip %u latch=%02x val %02x\n", chip_index, reg_num[chip_index], pa);
                    }
                    return { false, 0 };
                case 0b01: { // read
                    if (reg_num[chip_index] < AY_8913_REGISTER_COUNT) {
                        uint8_t v = read_register(chip_index, reg_num[chip_index]);
                        if (DEBUG(DEBUG_MOCKINGBOARD)) printf("AY busCycle: read chip %u reg %02x -> %02x\n", chip_index, reg_num[chip_index], v);
                        return { true, v };
                    }
                    // No register selected: AY data bus is HiZ, so the 6522
                    // Port A reads whatever is on the bus (typically $FF via
                    // pull-ups on the Mockingboard). Returning drove=false
                    // lets the board preserve the existing IRA / DDR state.
                    if (DEBUG(DEBUG_MOCKINGBOARD)) printf("AY busCycle: read HiZ (unlatched) chip %u latch=%02x\n", chip_index, reg_num[chip_index]);
                    return { false, 0 };
                }
                default: // 0b00 inactive
                    return { false, 0 };
            }
        }
    
        // Add a register change event
        void queueRegisterChange(double timestamp, uint8_t chip_index, uint8_t reg, uint8_t value) {
            RegisterEvent event;
            event.timestamp = timestamp;
            event.chip_index = chip_index;
            event.register_num = reg;
            event.value = value;

            pending_events.push_back(event);
            // Keep events sorted by timestamp
            //std::sort(pending_events.begin(), pending_events.end()); // TODO: say what now?
    
            AY3_8910& chip = chips[event.chip_index];
            chip.live_registers[event.register_num] = event.value;
    
            // for debugging, store the timestamp of event and current emulated time.
            dbg_last_event = event.timestamp;
            dbg_last_time = current_time;
    
            if (dbg_last_event < current_time) {
                printf("[Current Time: %12.6f] Event timestamp is in the past: %12.6f\n", current_time, dbg_last_event);
            }
        }

        // Timestamp both edges of the physical active-low RESET pin. Appletini
        // holds every YM2149 state machine in reset for the entire low level;
        // treating assertion as a one-shot pulse lets its divider, envelope,
        // and LFSR advance with the wrong phase before release.
        //
        // CPU-visible registers and the address latch are cleared immediately
        // on assertion. Playback sees the level at its timestamp so queued
        // writes preceding the edge retain their original ordering.
        void setResetLine(uint8_t chip_index, bool asserted,
                          double timestamp) {
            if (chip_index > 1) {
                return;
            }
            if (live_reset_asserted[chip_index] == asserted) {
                return;
            }

            live_reset_asserted[chip_index] = asserted;
            pending_events.push_back({
                timestamp, chip_index, AY_RESET_EVENT,
                static_cast<uint8_t>(asserted ? 1 : 0)});
            if (asserted) {
                for (int r = 0; r < AY_8913_REGISTER_COUNT; ++r) {
                    chips[chip_index].live_registers[r] = 0;
                }
                reg_num[chip_index] = 0xFF;
            }

            dbg_last_event = timestamp;
            dbg_last_time = current_time;
        }
        
        // Process a register change
        void processRegisterChange(const RegisterEvent& event) {
            if (event.chip_index > 1) {
                return; // Invalid event
            }

            if (event.register_num == AY_RESET_EVENT) {
                const bool asserted = event.value != 0;
                playback_reset_asserted[event.chip_index] = asserted;
                if (asserted) {
                    resetChipPlaybackState(chips[event.chip_index]);
                }
                return;
            }
            if (event.register_num > 15) {
                return;
            }
            
            AY3_8910& chip = chips[event.chip_index];
            chip.registers[event.register_num] = event.value;
            
            //debug_register_change(current_time, event.chip_index, event.register_num, event.value);
            if (DEBUG(DEBUG_MOCKINGBOARD)) display_registers();
            
            // Update internal state based on register change
            switch (event.register_num) {
                case A_Tone_Low:
                case A_Tone_High:
                    chip.tone_channels[0].period = ((chip.registers[A_Tone_High] & 0x0F) << 8) | chip.registers[A_Tone_Low];
                    setChannelAlpha(event.chip_index, 0);
                    break;
                case B_Tone_Low:
                case B_Tone_High:
                    chip.tone_channels[1].period = ((chip.registers[B_Tone_High] & 0x0F) << 8) | chip.registers[B_Tone_Low];
                    setChannelAlpha(event.chip_index, 1);
                    break;
                case C_Tone_Low:
                case C_Tone_High:
                    chip.tone_channels[2].period = ((chip.registers[C_Tone_High] & 0x0F) << 8) | chip.registers[C_Tone_Low];
                    setChannelAlpha(event.chip_index, 2);
                    break;

                case Noise_Period: // Noise period
                    chip.setNoisePeriod(event.value);
                    chip.resetNoiseCounter();
                    break;
                    
                case Mixer_Control: // Mixer control
                    chip.mixer_control = event.value;
                    break;
                    
                case Envelope_Period_Low: // Envelope period low bits
                    chip.envelope_period = (chip.envelope_period & 0xFF00) | event.value;
                    break;
                    
                case Envelope_Period_High: // Envelope period high bits
                    chip.envelope_period = (chip.envelope_period & 0x00FF) | (event.value << 8);
                    break;
                    
                case Envelope_Shape: // Envelope shape
                    chip.writeShape(event.value);
                    break;
                    
                case Ampl_A: // Channel A volume
                case Ampl_B: // Channel B volume
                case Ampl_C: // Channel C volume
                    {
                        int channel = event.register_num - Ampl_A;
                        uint16_t volsetting = event.value & 0x0F;
                        // Check if envelope is enabled (bit 4)
                        if (event.value & 0x10) {
                            chip.tone_channels[channel].use_envelope = true;
                            chip.tone_channels[channel].volume =
                                Ay8910Envelope::envelopeVolume(chip.envelope_output);
                        } else {
                            chip.tone_channels[channel].use_envelope = false;
                            chip.tone_channels[channel].volume = get_volume(volsetting);
                        }
                    }
                    break;
            }
        }
        
        // Process one asserted AY master-clock enable. Register events are
        // applied at the first CE on or after their emulated bus timestamp,
        // then all tone, noise, and envelope state advances on the same clock.
        void processMasterClock(double cycle_time) {
            struct ClockSuppressions {
                bool all = false;
                bool noise = false;
                bool envelope = false;
            } suppress[2];

            // Process any pending register changes that should happen by this time
            while (!pending_events.empty() && pending_events.front().timestamp <= cycle_time) {
                const RegisterEvent event = pending_events.front();
                if (event.chip_index < 2) {
                    if (event.register_num == AY_RESET_EVENT &&
                        event.value != 0) {
                        suppress[event.chip_index].all = true;
                    } else if (event.register_num == Noise_Period) {
                        suppress[event.chip_index].noise = true;
                    } else if (event.register_num == Envelope_Shape) {
                        suppress[event.chip_index].envelope = true;
                    }
                }
                processRegisterChange(event);
                pending_events.pop_front();
            }

            for (int c = 0; c < 2; c++) {
                if (suppress[c].all || playback_reset_asserted[c]) {
                    continue;
                }
                chips[c].Ay8910ToneNoise::State::clock(
                    suppress[c].noise);
                chips[c].Ay8910Envelope::State::clock(
                    suppress[c].envelope);
            }
        }
        
        // Generate audio samples on the shared 48 kHz Phasor stream.
        void generateSamples(int num_samples, uint8_t audible_chip_mask = 0x03) {
            if (!audio_buffer) {
                return;  // No buffer to write to
            }
            
            // Debug output for envelope level at start of each call
            if (0 && DEBUG(DEBUG_MOCKINGBOARD)) std::cout << "[" << current_time << "] Envelope status - Level: " << static_cast<int>(chips[0].envelope_output) 
                      << " (counter: " << static_cast<int>(chips[0].envelope_counter) 
                      << "/" << static_cast<int>(chips[0].envelope_period) 
                      << ", shape: " << static_cast<int>(chips[0].envelope_shape)
                      << ", increment: " << (chips[0].envelope_increment ? "true" : "false")
                      << ", hold: " << (chips[0].envelope_hold ? "true" : "false")
                      << ")" << std::endl;
            
            const double output_time_step = 1.0f / OUTPUT_SAMPLE_RATE_INT;
            const double master_clock_frequency = MASTER_CLOCK * clock_multiplier;
            const double master_clock_time_step = 1.0 / master_clock_frequency;
            
            for (int i = 0; i < num_samples; i++) {
                // The accumulator retains the fractional master-clock phase.
                // Subtract before deriving cycle_time so the first edge is
                // positive and events are not spuriously delayed by a frame.
                const double sample_end =
                    current_time + ((i + 1) * output_time_step);
                master_time_accumulator += output_time_step;
                while (master_time_accumulator >= master_clock_time_step) {
                    master_time_accumulator -= master_clock_time_step;
                    const double cycle_time =
                        sample_end - master_time_accumulator;
                    processMasterClock(cycle_time);
                }
                
                // Mix output from 3 channels of each chip separately.
                float mixed_output[2] = {0.0f, 0.0f};
    
                for (int c = 0; c < 2; c++) {
                    if ((audible_chip_mask & (1u << c)) == 0) {
                        continue;
                    }

                    const AY3_8910& chip = chips[c];
#if 0
                    for (int channel = 0; channel < 3; channel++) {
                        const ToneChannel& tone = chip.tone_channels[channel];
                        bool tone_dis  = (chip.mixer_control >> channel) & 1;       // 1 = disabled
                        bool noise_dis = (chip.mixer_control >> (channel + 3)) & 1; // 1 = disabled
                    
                        bool tone_gate  = tone.output  || tone_dis;   // disabled = forced open
                        bool noise_gate = chip.noise_output || noise_dis;
                    
                        bool gate = tone_gate && noise_gate;           // AND logic
                    
                        float channel_output = gate ? tone.volume : 0.0f;
                        mixed_output[c] += channel_output;
                    }
#endif
#if 1
                    for (int channel = 0; channel < 3; channel++) {
                        const ToneChannel& tone = chip.tone_channels[channel];
                        const bool tone_disabled =
                            (chip.mixer_control & (1 << channel)) != 0;
                        const bool noise_disabled =
                            (chip.mixer_control & (1 << (channel + 3))) != 0;
                        const float channel_volume = tone.use_envelope
                            ? Ay8910Envelope::envelopeVolume(
                                  chip.envelope_output)
                            : tone.volume;
                        const float channel_output =
                            Ay8910Audio::gatedChannelOutput(
                                tone_disabled, tone.output,
                                noise_disabled, chip.noise_output,
                                channel_volume);
                        //channel_output = applyLowPassFilter(channel_output, c, channel);
                        mixed_output[c] += channel_output;
                    }
#endif
                    
                }
                // TODO: add checks here to detect overdriving/exceeding -1.0/1.0.
                // Append the mixed samples to the buffer.
                //
                // R-channel decorrelation delay (gated by AudioSystem): breaks
                // the L+R phase cancellation that occurs when a mono speaker
                // acoustically sums our stereo output. The two AY chips run
                // with independent tone-counter phases (as real hardware
                // does), so identical content on both chips can become 180
                // degrees out of phase per channel; a straight L+R sum would
                // then cancel to silence on a single-speaker device. A short
                // delay on R (well below the Haas echo threshold) makes the
                // summed amplitude 2|sin(pi*f*d)| > 0 at every audio
                // frequency while remaining imperceptible on true stereo
                // speakers.
                if (audio_system && audio_system->get_decorrelation()) {
                    float r_out = r_delay_buf[r_delay_idx];
                    r_delay_buf[r_delay_idx] = mixed_output[1];
                    r_delay_idx = (r_delay_idx + 1) % MONO_DECORR_DELAY;

                    audio_buffer->push_back(mixed_output[0]);
                    audio_buffer->push_back(r_out);
                } else {
                    audio_buffer->push_back(mixed_output[0]);
                    audio_buffer->push_back(mixed_output[1]);
                }
            }
            
            // Update current_time for the next call
            current_time += num_samples * output_time_step;
        }
        
        // Write audio samples to a WAV file
        bool writeToWav(const std::string& filename) {
            if (!audio_buffer) {
                return false;
            }
            
            std::ofstream file(filename, std::ios::binary);
            if (!file) {
                return false;
            }
            
            // WAV header
            file.write("RIFF", 4);                    // Chunk ID
            write32(file, 36 + audio_buffer->size() * 2);   // Chunk size (header + data)
            file.write("WAVE", 4);                    // Format
            
            // Format subchunk
            file.write("fmt ", 4);                    // Subchunk ID
            write32(file, 16);                        // Subchunk size
            write16(file, 1);                         // Audio format (1 = PCM)
            write16(file, 1);                         // Number of channels
            write32(file, static_cast<uint32_t>(OUTPUT_SAMPLE_RATE_INT));  // Sample rate
            write32(file, static_cast<uint32_t>(OUTPUT_SAMPLE_RATE_INT * 2));  // Byte rate
            write16(file, 2);                         // Block align
            write16(file, 16);                        // Bits per sample
            
            // Data subchunk
            file.write("data", 4);                    // Subchunk ID
            write32(file, audio_buffer->size() * 2);        // Subchunk size
            
            // Write audio data (convert float to 16-bit PCM)
            for (float sample : *audio_buffer) {
                // Clamp sample to [-1.0, 1.0] and convert to 16-bit PCM
                int16_t pcm_sample = static_cast<int16_t>(
                    std::max(-1.0f, std::min(1.0f, sample)) * 32767.0f
                );
                file.write(reinterpret_cast<const char*>(&pcm_sample), sizeof(pcm_sample));
            }
            
            return true;
        }
    
        // Display register values for both chips in a compact side-by-side format
        void display_registers() {
            printf("                Chip 0                |                Chip 1\n");
            printf("------------------------------------- | --------------------------------------\n");
            
            // Line 1: Tone registers
            printf("Tone A: %03X  Tone B: %03X  Tone C: %03X | Tone A: %03X  Tone B: %03X  Tone C: %03X\n",
                (chips[0].registers[A_Tone_High] << 8) | chips[0].registers[A_Tone_Low],
                (chips[0].registers[B_Tone_High] << 8) | chips[0].registers[B_Tone_Low],
                (chips[0].registers[C_Tone_High] << 8) | chips[0].registers[C_Tone_Low],
                (chips[1].registers[A_Tone_High] << 8) | chips[1].registers[A_Tone_Low],
                (chips[1].registers[B_Tone_High] << 8) | chips[1].registers[B_Tone_Low],
                (chips[1].registers[C_Tone_High] << 8) | chips[1].registers[C_Tone_Low]);
            
            // Line 3: Amplitude registers
            printf("Ampl A: %02X   Ampl B: %02X   Ampl C: %02X  | Ampl A: %02X   Ampl B: %02X    Ampl C: %02X\n",
                chips[0].registers[Ampl_A],
                chips[0].registers[Ampl_B],
                chips[0].registers[Ampl_C],
                chips[1].registers[Ampl_A],
                chips[1].registers[Ampl_B],
                chips[1].registers[Ampl_C]);
            
            // Line 2: Noise and Mixer
            printf("Noise: %02X  Mixer: %02X                  | Noise: %02X  Mixer: %02X\n",
                chips[0].registers[Noise_Period],
                chips[0].registers[Mixer_Control],
                chips[1].registers[Noise_Period],
                chips[1].registers[Mixer_Control]);
            
            // Line 4: Envelope registers
            printf("Env Period: %04X  Env Shape: %02X       | Env Period: %04X  Env Shape: %02X\n",
                (chips[0].registers[Envelope_Period_High] << 8) | chips[0].registers[Envelope_Period_Low],
                chips[0].registers[Envelope_Shape],
                (chips[1].registers[Envelope_Period_High] << 8) | chips[1].registers[Envelope_Period_Low],
                chips[1].registers[Envelope_Shape]);
            
            // Line 5: Unknown registers
            /* printf("Unknown: %02X %02X                        | Unknown: %02X %02X\n",
                chips[0].registers[Unknown_14],
                chips[0].registers[Unknown_15],
                chips[1].registers[Unknown_14],
                chips[1].registers[Unknown_15]); */
        }
    
        uint8_t read_register(int chip_index, uint8_t register_num) {
            return chips[chip_index].live_registers[register_num];
        }
    
    
    private:
        // Filter state
        filter_state filters[7] = {0.0f}; // One state per channel, and one for the mixed output
        
        // State for each chip
        struct AY3_8910 : Ay8910Envelope::State,
                          Ay8910ToneNoise::State {
            uint8_t registers[AY_8913_REGISTER_COUNT];  // register states during playback
            uint8_t live_registers[AY_8913_REGISTER_COUNT];  // Live register values as the 6502 sees them
        };

        static void resetChipPlaybackState(AY3_8910& chip) {
            for (int r = 0; r < AY_8913_REGISTER_COUNT; ++r) {
                chip.registers[r] = 0;
            }

            chip.Ay8910ToneNoise::State::reset();
            chip.Ay8910Envelope::State::reset();
        }
        
        // Emulator state
    public:
        AY3_8910 chips[2];
    
        double dbg_last_event =0.0f;
        double dbg_last_time =0.0f;

    private:
        double current_time;
        double master_time_accumulator;
        uint8_t clock_multiplier = 1;
        std::deque<RegisterEvent> pending_events;
        bool live_reset_asserted[2] = {false, false};
        bool playback_reset_asserted[2] = {false, false};
        std::vector<float>* audio_buffer;  // Pointer to external audio buffer
        AudioSystem *audio_system = nullptr;  // Shared audio settings (decorrelation, etc.)
        float alpha;

        // Mono-compatibility decorrelation delay on the R output channel.
        //
        // The two AY chips run with independent tone-counter phases (as real
        // Mockingboard hardware does). When chiptune software drives both
        // chips with identical content, the two chip outputs can be close to
        // 180° out of phase on any given channel. On a single-speaker device
        // that acoustically sums L+R (e.g. Mac mini built-in speaker), the
        // two signals then cancel to silence, producing the "muted channel"
        // defect. True stereo speakers and mono-from-one-chip both avoid it.
        //
        // A 256-sample delay on R (about 5.33 ms at 48 kHz) is below the Haas
        // echo threshold, so stereo listeners perceive no discrete echo, but
        // it prevents persistent structural cancellation in an acoustic mono
        // sum.
        static constexpr size_t MONO_DECORR_DELAY = 256;
        float    r_delay_buf[MONO_DECORR_DELAY] = {0.0f};
        uint32_t r_delay_idx                    = 0;

        // Per-chip AY bus address latch (selected via "latch address" command).
        uint8_t reg_num[2];
    
    
        // Helper function to write a 16-bit value to a file
        void write16(std::ofstream& file, uint16_t value) {
            file.write(reinterpret_cast<const char*>(&value), sizeof(value));
        }
        
        // Helper function to write a 32-bit value to a file
        void write32(std::ofstream& file, uint32_t value) {
            file.write(reinterpret_cast<const char*>(&value), sizeof(value));
        }
        
    #if 0
        // Apply simple one-pole low-pass filter
        float applyLowPassFilter(float input, int filter_index) {
            filter_state& filter = filters[filter_index];
            float filtered_sample = filter.last_sample + FILTER_CUTOFF * (input - filter.last_sample);
            filter.last_sample = filtered_sample;
            return filtered_sample;
        }
    #endif
        float computeAlpha(float cutoffHz, float sampleRate) {
            float rc = 1.0f / (2.0f * M_PI * cutoffHz);
            float dt = 1.0f / sampleRate;
            float alpha = dt / (rc + dt);
            return alpha;
        }
    
        void setChannelAlpha(int chip_index, int channel) {
            int tone_period = chips[chip_index].tone_channels[channel].period;
            int tp = tone_period > 0 ? tone_period : 1;
    
            /* float cutofffreq = (63781.0f / tp) * 3;
            cutofffreq = cutofffreq < 19500.0f ? cutofffreq : 19500.0f; */
            float cutofffreq = 14000.0f;
    
            int filter_index = 1 + channel + chip_index * 3;  
            filter_state& filter = filters[filter_index];
      
            filter.alpha = computeAlpha(cutofffreq, OUTPUT_SAMPLE_RATE_INT);
            if (DEBUG(DEBUG_MOCKINGBOARD)) printf("setChannelAlpha(%d:%d): tonePeriod: %d (%d), cutoffHz: %f, sampleRate: %d, alpha: %f\n", 
                chip_index, channel, tone_period, tp, cutofffreq, OUTPUT_SAMPLE_RATE_INT, filter.alpha);
        }
    
        float applyLowPassFilter(float input, int chip_index, int channel /* , float alpha */) {
            int filter_index = 1 + channel + chip_index * 3;    
            filter_state& filter = filters[filter_index];
            filter.last_sample += filter.alpha * (input - filter.last_sample);
            return filter.last_sample;
        }
    };
