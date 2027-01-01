#pragma once

#include <cstdint>
#include <vector>
#include <functional>

// Oscillator structure
struct Oscillator {
    uint16_t freq;
    uint16_t wtsize;
    uint8_t  control;
    uint8_t  vol;
    uint8_t  data;
    uint32_t wavetblpointer;
    uint8_t  wavetblsize;
    uint8_t  resolution;
    uint32_t accumulator;
    uint8_t  irqpend;
    bool sync_pending;
    bool start_pending;
    uint64_t last_refresh;
};

// ES5503 Ensoniq "DOC" sound chip emulator
// Based on MAME implementation by R. Belmont
class ES5503 {
public:
    explicit ES5503(uint8_t cold_irq_source = 26);

    void init(uint32_t clock_rate, int output_channels = 2);

    void reset();

    // Advance one 7M/8 slot. Only the second refresh slot produces a frame.
    bool clock_slot(int16_t *frame, uint8_t sys_volume);
    bool can_defer() const;
    // At a scan boundary, render complete silent frames or leave state untouched.
    bool advance_halted_frames(int16_t *buffer, uint32_t frames, uint8_t sys_volume);
    // Check once before a run of whole scans with no intervening bus accesses.
    bool can_batch_scans() const;
    void clock_scan(int16_t *frame, uint8_t sys_volume);
    uint8_t bus_fetch() const { return m_bus_fetch; }

    // Register read/write
    uint8_t read(uint8_t offset);
    void write(uint8_t offset, uint8_t data);

    // Generate audio samples. The oscillator sum is averaged over N+2 DAC slots,
    // sys_volume ($C03C, 0..15) only cuts that (20 ms glide), then a fixed
    // +36 dB makeup is applied. Default 6 is a cold AudioSystem.
    void generate_samples(int16_t *buffer, int num_samples, uint8_t sys_volume = 6);

    // Set callbacks
    void set_irq_callback(std::function<void(bool)> callback) { m_irq_callback = callback; }
    void set_adc_callback(std::function<uint8_t()> callback) { m_adc_callback = callback; }

    // Stereo cards get nothing during refresh, so their last voice is as loud as
    // any other. Mono output from the board holds that voice and is louder.
    void set_stereo_card(bool stereo) { m_stereo_card = stereo; }

    // Set wave memory pointer
    void set_wave_memory(uint8_t *memory) { m_wave_memory = memory; }

    // Get current channel strobe (for banking)
    uint8_t get_channel_strobe() const { return m_channel_strobe; }

    // Calculate output sample rate based on clock and oscillators
    uint32_t calculate_output_rate() const {
        return (m_clock_rate / 8) / (m_oscsenabled + 2);
    }

    // Oscillator modes
    enum {
        MODE_FREE = 0,
        MODE_ONESHOT = 1,
        MODE_SYNCAM = 2,
        MODE_SWAP = 3
    };

    Oscillator *get_oscillator(int index) { return &m_oscillators[index]; }
    uint8_t get_rege0() const { return m_rege0; }
    uint8_t get_rege1() const { return m_rege1; }
    uint8_t get_oscsenabled() const { return m_oscsenabled; }

private:
    int m_oscsenabled;          // Number of oscillators enabled
    uint8_t m_channel_strobe;   // Current channel strobe
    int m_output_channels;      // Number of output channels (1=mono, 2=stereo)
    uint32_t m_clock_rate;      // Input clock rate
    const uint8_t m_cold_irq_source;

    uint8_t m_rege0; // bit 7 high when idle, bits 1..5 retain the last source
    int m_ack_source;
    uint64_t m_presented_at;
    uint64_t m_ticks;
    uint8_t m_slot;
    uint8_t m_refresh;
    uint8_t m_bus_fetch;
    int m_modulation;
    int32_t m_previous_output;
    int32_t m_carry; // gain added by the previous slot's volume
    bool m_stereo_card;
    int m_scan_count;
    int m_count_delay;
    int m_frame_slots;
    float m_slew;
    uint8_t m_rege1;                // Contents of register 0xe1

    uint8_t *m_wave_memory;     // Pointer to wave memory (64KB DOC RAM)

    std::vector<int32_t> m_mix_buffer;

    std::function<void(bool)> m_irq_callback;
    std::function<uint8_t()> m_adc_callback;

    // Helper methods
    template<bool batched>
    void visit(unsigned index, bool last);
    void age_row(unsigned index, bool refresh);
    void advance_volume(uint8_t sys_volume);
    void finish_frame(int16_t *frame, uint8_t sys_volume);
    uint8_t read_wave_byte(uint32_t address) const;
    void update_slew();

    Oscillator m_oscillators[32];
    float m_vol_gain = -1.0f;   // current linear gain 0..1; <0 = snap on first use
};
