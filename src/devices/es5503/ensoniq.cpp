#include "ensoniq.hpp"
#include <algorithm>
#include <cmath>

// Useful constants from MAME implementation
static constexpr uint16_t wavesizes[8] = { 256, 512, 1024, 2048, 4096, 8192, 16384, 32768 };
static constexpr uint32_t wavemasks[8] = { 0x1ff00, 0x1fe00, 0x1fc00, 0x1f800, 0x1f000, 0x1e000, 0x1c000, 0x18000 };
static constexpr uint32_t accmasks[8]  = { 0xff, 0x1ff, 0x3ff, 0x7ff, 0xfff, 0x1fff, 0x3fff, 0x7fff };
static constexpr int      resshifts[8] = { 9, 10, 11, 12, 13, 14, 15, 16 };

// $C03C attenuator, Q8 divisors: steps measured at the headphone socket of a
// ROM 01 (SoundAccuracy.md, linked below). SpeakerFX::volume_table has the same
// steps, because one attenuator follows the DOC and the speaker. Both tables are
// scaled to step 6, the speaker level of machines without $C03C.
// Step 0 is very quiet, not silent.
static constexpr int32_t k_sys_atten_q8[16] = {
    171140, 67352, 27124, 12687, 6003, 3415, 2034, 1391,
    1008, 810, 666, 593, 535, 499, 477, 461
};

// Analog gain after the DOC attenuator. One averaged slot at system volume 6
// would otherwise sit at −18 dBFS; 64× (+36 dB) brings a $52 voice on the
// highest oscillator of a 4-oscillator frame to about 0 dBFS. Applied in the
// same int64 product as the slot divide so the remainder is not thrown away first.
static constexpr int32_t k_doc_makeup = 64;

// MC3340 control voltage does not follow sub-ms $C03C blips. One-pole, 20 ms.
static constexpr float k_vol_slew_ms = 20.0f;

// Voice levels recorded from two machines. On both, quiet voices are much quieter
// than (byte - 128) * volume from the data sheet.
// - Volumes: both machines.
// - Uneven wave steps: a ROM 01,
//   https://github.com/virtualwebber/Cortland-Emulator/blob/main/SoundAccuracy.md
// - Carry into the next slot: Geoff Pursell's machine, through a stereo card
//   (his page is linked in issue #276).
static constexpr int k_level_bits = 8;
struct VoiceLevels { // Q8
    int32_t gain[256];   // by volume: level of one wave step
    int32_t loss[256];   // by volume: level that each step in uneven[] costs
    int32_t uneven[256]; // by wave byte: steps lost between $80 and this byte
    int32_t carry[256];  // by volume: gain that this voice adds to the next slot
};

// Volts at the waveform DAC's reference. An op-amp gives 5 V * volume / 256 and
// drives that pin through a 1N914, with 1 kOhm to ground, so quiet voices lose
// most of their level in the diode. Diode values fit both machines within 0.4 dB
// RMS above volume 30.
static double dac_reference(int volume) {
    const double v = 5.0 * volume / 256;
    double low = 0, high = v;
    for (int i = 0; i < 50; ++i) {
        const double mid = (low + high) / 2; // also mA through 1 kOhm
        (mid + 0.0491 * std::log1p(mid / 5.2e-6) > v ? high : low) = mid;
    }
    return low;
}

template<int count>
static double interpolate(const double (&point)[count][2], double x) {
    int i = 1;
    while (i < count - 1 && x > point[i][0]) ++i;
    const double part = (x - point[i - 1][0]) / (point[i][0] - point[i - 1][0]);
    return point[i - 1][1] + std::clamp(part, 0.0, 1.0) * (point[i][1] - point[i - 1][1]);
}

static VoiceLevels measured_levels() {
    // Each step between two wave bytes loses a part that depends on the highest bit
    // that changes, most at $7F to $80. That part grows as the volume falls, so a
    // small wave in a quiet voice almost disappears.
    static constexpr double bit_loss[8] = {0.03, 0.045, 0.13, 0.254, 0.507, 0.611, 0.8, 1.0};
    static constexpr double volume_loss[8][2] = { // against 1 / volume
        {1.0 / 255, 0.8}, {1.0 / 192, 0.9}, {1.0 / 128, 1.2}, {1.0 / 96, 1.5},
        {1.0 / 64, 2.2}, {1.0 / 48, 3.2}, {1.0 / 32, 5.65}, {1.0 / 24, 6.85}};
    // Share of full scale that a voice adds to the gain of the next slot. A quiet
    // note is up to 13 dB louder after a loud one.
    static constexpr double next_slot[4][2] = {{0, 0}, {63, 0.0085}, {127, 0.0195}, {255, 0.0202}};
    // Volumes were measured with full-size sines, which already include the loss
    // from uneven steps: this part of the level for a volume_loss of 1.
    constexpr double sine_loss = 0.0965;
    constexpr double unit = 1 << k_level_bits;

    double lost[256] = {};
    for (int data = 1; data < 256; ++data) {
        int bit = 0;
        while (!(data >> bit & 1)) ++bit;
        lost[data] = lost[data - 1] + bit_loss[bit];
    }
    VoiceLevels levels;
    for (int i = 0; i < 256; ++i) {
        const double loss = interpolate(volume_loss, 1.0 / std::max(i, 1));
        const double gain = 255 * unit * dac_reference(i) / dac_reference(255) / (1 - sine_loss * loss);
        levels.gain[i] = int32_t(std::lround(gain));
        levels.loss[i] = int32_t(std::lround(gain * loss));
        levels.uneven[i] = int32_t(std::lround((lost[i] - lost[128]) * unit));
        levels.carry[i] = int32_t(std::lround(255 * unit * interpolate(next_slot, i)));
    }
    return levels;
}
static const VoiceLevels k_levels = measured_levels();

//==============================================================================
// ES5503 Implementation
//==============================================================================

ES5503::ES5503(uint8_t cold_irq_source)
    : m_output_channels(1), m_clock_rate(7159090), m_cold_irq_source(cold_irq_source & 31),
      m_wave_memory(nullptr) {
    reset();
}

void ES5503::init(uint32_t clock_rate, int output_channels) {
    m_clock_rate = clock_rate;
    m_output_channels = std::max(1, output_channels);
    reset();
}

void ES5503::reset() {
    m_rege0 = 0xc1 | (m_cold_irq_source << 1);
    m_rege1 = 0xc1;
    m_oscsenabled = 1;
    m_vol_gain = -1.0f;
    for (auto &o : m_oscillators) {
        o = {};
        o.wtsize = wavesizes[0];
        o.data = 0x80;
        o.control = 1;
    }
    m_ack_source = -1;
    m_presented_at = m_ticks = 0;
    m_slot = m_refresh = m_bus_fetch = 0;
    m_previous_output = m_carry = 0;
    m_modulation = -1;
    m_stereo_card = false;
    m_scan_count = m_oscsenabled;
    m_frame_slots = m_count_delay = m_channel_strobe = 0;
    m_mix_buffer.assign(m_output_channels, 0);
    update_slew();
    if (m_irq_callback) m_irq_callback(false);
}

void ES5503::update_slew() {
    m_slew = 1.0f - std::exp(-1.0f / (calculate_output_rate() * k_vol_slew_ms * 0.001f));
}

uint8_t ES5503::read_wave_byte(uint32_t address) const {
    return m_wave_memory ? m_wave_memory[address & 0xffff] : 0;
}

void ES5503::age_row(unsigned index, bool refresh) {
    // The oscillator register file is dynamic. Approximate leakage with a
    // deterministic retention time for rows left outside the scan.
    auto &o = m_oscillators[index];
    const uint64_t age = m_ticks - o.last_refresh;
    if (refresh) o.last_refresh = m_ticks;
    const uint64_t second = m_clock_rate / 8;
    if (age < second) return;
    if (o.control & 8) o.irqpend = 1;
    if (age >= second * 3 / 2) {
        // Control cells need not decay together. The first change in
        // the S7 captures is $F1 -> $F3. Pulling every bit high here
        // would start swap pairs and request IRQs as soon as scanning
        // resumes, even for a bank of halted, interrupt-disabled voices.
        o.control |= 0x03;
        o.freq = 0xffff;
        o.vol = o.data = 0xff;
        o.wavetblpointer = 0x1ff00;
        o.wavetblsize = o.resolution = 7;
        o.wtsize = wavesizes[7];
    }
    if (age >= second * 5 / 2) o.control = 0xff;
}

template<bool batched>
void ES5503::visit(unsigned index, bool last) {
    if constexpr (batched) {
        m_oscillators[index].last_refresh = m_ticks + index + 1;
    } else {
        age_row(index, true);
    }
    auto &o = m_oscillators[index];
    auto &partner = m_oscillators[index ^ 1];
    const int mode = (o.control >> 1) & 3;
    const bool halted = o.control & 1;
    const bool odd = index & 1;
    const int shift = resshifts[o.resolution] - o.wavetblsize;
    const uint32_t base = o.wavetblpointer & wavemasks[o.wavetblsize];
    const uint32_t offset = (o.accumulator >> shift) & accmasks[o.wavetblsize];

    // Fetch even while halted. A zero terminates the wave without entering
    // DATA. The DAC is one visit behind this fetch.
    const uint8_t previous = o.data;
    m_bus_fetch = read_wave_byte(base | offset);
    if (m_bus_fetch) o.data = m_bus_fetch;
    // AM drives the next slot's gain without changing the carrier's
    // programmed volume. The active modulator holds the preceding sample.
    const bool modulator = odd && mode == MODE_SYNCAM;
    const int32_t carry = m_carry;
    m_carry = 0;
    if (!halted) {
        m_channel_strobe = o.control >> 4;
        if (!modulator) {
            const int volume = m_modulation < 0 ? o.vol : m_modulation;
            m_previous_output = (int(previous) - 128) * (k_levels.gain[volume] + carry)
                              - ((k_levels.loss[volume] * k_levels.uneven[previous]) >> k_level_bits);
            m_carry = k_levels.carry[volume];
        }
        int channel = m_channel_strobe & (m_output_channels - 1);
        if (m_output_channels == 2) channel ^= 1; // TN #19: odd left, even right
        // Mono output from the board holds the last voice through both refresh
        // slots, 10.1 dB (3.2 slots) above other voices. Stereo cards do not.
        m_mix_buffer[channel] += last && !m_stereo_card ? m_previous_output * 16 / 5 : m_previous_output;
    } else {
        m_previous_output = 0;
    }
    m_modulation = modulator && !last ? previous : -1;

    // The phase counter wraps on the carry out of bit 16+resolution.
    // Wavetable size selects which bits feed RAM, not the wrap period.
    const uint32_t period = uint32_t(1) << (17 + o.resolution);
    const uint32_t next = (o.accumulator & (period - 1)) + o.freq;
    const bool wrap = !halted && next >= period;
    const bool stop_mode = mode == MODE_ONESHOT || mode == MODE_SWAP;
    if (!halted) o.accumulator = next & (period - 1);
    if (o.sync_pending || (stop_mode && (halted || wrap))) o.accumulator = 0;
    o.sync_pending = false;
    if (!odd && mode == MODE_SYNCAM && wrap) partner.sync_pending = true;

    // A swap start is consumed on the partner's visit. A running partner
    // continues uninterrupted. A zero under a halted voice inhibits the start.
    if (halted && o.start_pending && m_bus_fetch) o.control &= ~1;
    o.start_pending = false;
    if (!m_bus_fetch || (wrap && stop_mode)) o.control |= 1;
    // A halted odd swap voice keeps starting its even partner, but stops
    // doing so at the visit that accepts a start of its own.
    if (mode == MODE_SWAP && (wrap || !m_bus_fetch || (odd && (o.control & 1)))
            && (index ^ 1) < unsigned(m_scan_count)) {
        partner.start_pending = true;
    }

    if constexpr (batched) return; // can_batch_scans excludes IRQ sources.

    // An answered source must pass the scanner before the next request
    // can be presented. The answering visit itself cannot request again.
    if (m_ack_source == int(index)) {
        m_ack_source = -1;
        o.irqpend = 0;
        return;
    }
    if ((o.control & 8) && (wrap || !m_bus_fetch)) o.irqpend = 1;
    if (o.irqpend && m_ack_source < 0 && (m_rege0 & 0x80)) {
        o.irqpend = 0;
        m_rege0 = 0x41 | (index << 1);
        m_presented_at = m_ticks;
        if (m_irq_callback) m_irq_callback(true);
    }
}

// With a stable scan, only these rows can present an IRQ before the next
// register write. Even a halted oscillator can request one on a zero fetch.
bool ES5503::can_defer() const {
    if (!(m_rege0 & 0x80) || m_ack_source >= 0 || m_count_delay || m_slot >= m_scan_count)
        return false;
    for (int i = 0; i < m_scan_count; ++i) {
        const auto &o = m_oscillators[i];
        // Newly included rows may have decayed (including the IRQ enable bit).
        // Wait for their first refresh before trusting the stored control.
        if ((o.control & 8) || o.irqpend || m_ticks - o.last_refresh > 34) return false;
    }
    return true;
}

bool ES5503::clock_slot(int16_t *frame, uint8_t sys_volume) {
    ++m_ticks;
    ++m_frame_slots;
    if (m_count_delay && !--m_count_delay) m_scan_count = m_oscsenabled;
    if (m_refresh) {
        if (--m_refresh) return false;
        finish_frame(frame, sys_volume);
        m_frame_slots = 0;
        return true;
    }
    // The end comparator is equality based. A count cut that misses
    // its new terminal oscillator runs to the physical end of the scan.
    const bool last = m_slot + 1 == m_scan_count || m_slot == 31;
    visit<false>(m_slot, last);
    if (last) {
        m_slot = 0;
        m_refresh = 2;
    } else {
        ++m_slot;
    }
    return false;
}

bool ES5503::can_batch_scans() const {
    // can_defer bounds the age of each selected row to one maximum scan.
    // Even the last row must survive until its first refresh in this batch.
    return !m_frame_slots && m_clock_rate / 8 > 2 * 34 && can_defer();
}

void ES5503::clock_scan(int16_t *frame, uint8_t sys_volume) {
    // No count changes or IRQ edges until the next bus access. Visit rows
    // in hardware order so sync, swap and AM still see their partner's state.
    const unsigned count = m_scan_count;
    for (unsigned i = 0; i < count; ++i) {
        visit<true>(i, i + 1 == count);
    }
    m_frame_slots = count + 2;
    m_ticks += m_frame_slots;
    finish_frame(frame, sys_volume);
    m_frame_slots = 0;
}

bool ES5503::advance_halted_frames(int16_t *buffer, uint32_t frames, uint8_t sys_volume) {
    if (frames <= 2 || !can_batch_scans()) return false;
    for (int i = 0; i < m_scan_count; ++i) {
        const auto &o = m_oscillators[i];
        // A halted swap oscillator can start its partner on every visit.
        if (!(o.control & 1) || o.start_pending || ((o.control >> 1) & 3) == MODE_SWAP)
            return false;
    }

    // Run two scans normally. The first can reset a one-shot or synced phase
    // after fetching DATA. The second fetches at that final phase. With no
    // bus traffic, further scans repeat the same DATA and last bus fetch.
    generate_samples(buffer, 2, sys_volume);
    const uint64_t slots = uint64_t(frames - 2) * (m_scan_count + 2);
    m_ticks += slots;
    for (int i = 0; i < m_scan_count; ++i) m_oscillators[i].last_refresh += slots;

    // Keep the exact per-sample rounding of the attenuator for the next note.
    for (uint32_t i = 2; i < frames; ++i) {
        const float previous = m_vol_gain;
        advance_volume(sys_volume);
        if (m_vol_gain == previous) break;
    }
    std::fill(buffer + 2 * m_output_channels, buffer + frames * m_output_channels, 0);
    return true;
}

void ES5503::advance_volume(uint8_t sys_volume) {
    const float target = 256.0f / k_sys_atten_q8[sys_volume & 15];
    if (m_vol_gain < 0.0f) m_vol_gain = target;
    m_vol_gain += m_slew * (target - m_vol_gain);
}

void ES5503::finish_frame(int16_t *frame, uint8_t sys_volume) {
    advance_volume(sys_volume);
    const int32_t gain = int32_t(m_vol_gain * 65536.0f);
    const int64_t denom = int64_t(m_frame_slots) << (16 + k_level_bits);
    for (int c = 0; c < m_output_channels; ++c) {
        const int64_t sample = int64_t(m_mix_buffer[c]) * gain * k_doc_makeup / denom;
        frame[c] = int16_t(std::clamp<int64_t>(sample, -32768, 32767));
        m_mix_buffer[c] = 0;
    }
}

void ES5503::generate_samples(int16_t *buffer, int num_samples, uint8_t sys_volume) {
    while (num_samples > 0) {
        if (clock_slot(buffer, sys_volume)) {
            buffer += m_output_channels;
            --num_samples;
        }
    }
}

uint8_t ES5503::read(uint8_t offset) {
    uint8_t retval;

    if (offset < 0xe0) {
        int osc = offset & 0x1f;
        age_row(osc, false);

        switch (offset & 0xe0) {
            case 0x00:  // Freq lo
                return (m_oscillators[osc].freq & 0xff);

            case 0x20:  // Freq hi
                return (m_oscillators[osc].freq >> 8);

            case 0x40:  // Volume
                return m_oscillators[osc].vol;

            case 0x60:  // Data
                return m_oscillators[osc].data;

            case 0x80:  // Wavetable pointer
                return (m_oscillators[osc].wavetblpointer >> 8) & 0xff;

            case 0xa0:  // Oscillator control
                return m_oscillators[osc].control;

            case 0xc0:  // Bank select / wavetable size / resolution
                retval = 0x80;
                if (m_oscillators[osc].wavetblpointer & 0x10000) {
                    retval |= 0x40;
                }
                retval |= (m_oscillators[osc].wavetblsize << 3);
                retval |= m_oscillators[osc].resolution;
                return retval;
        }
    } else {
        // Global registers
        switch (offset) {
            case 0xe0:
                retval = m_rege0;
                if (!(retval & 0x80) && m_presented_at != m_ticks) {
                    m_ack_source = (retval >> 1) & 31;
                    m_rege0 |= 0x80;
                    if (m_irq_callback) m_irq_callback(false);
                }
                return retval;
            case 0xe1:
                return m_rege1;
            case 0xe2:
                return m_adc_callback ? m_adc_callback() : 0;
        }
    }

    return 0;
}

void ES5503::write(uint8_t offset, uint8_t data) {
    if (offset < 0xe0) {
        int osc = offset & 0x1f;
        if ((offset & 0xe0) != 0x60) age_row(osc, true);

        switch (offset & 0xe0) {
            case 0x00:  // Freq lo
                m_oscillators[osc].freq &= 0xff00;
                m_oscillators[osc].freq |= data;
                break;

            case 0x20:  // Freq hi
                m_oscillators[osc].freq &= 0x00ff;
                m_oscillators[osc].freq |= (data << 8);
                break;

            case 0x40:  // Volume
                m_oscillators[osc].vol = data;
                break;

            case 0x60:  // Data - ignore writes
                break;

            case 0x80:  // Wavetable pointer
                // The bank bit belongs to the size/resolution register.
                m_oscillators[osc].wavetblpointer = (m_oscillators[osc].wavetblpointer & 0x10000) | (data << 8);
                break;

            case 0xa0:  // Oscillator control
                // CPU halt is not a wave end. Phase changes at a visit,
                // and a control write only cancels an unpresented request.
                m_oscillators[osc].irqpend = 0;
                m_oscillators[osc].control = data;
                break;

            case 0xc0:  // Bank select / wavetable size / resolution
                if (data & 0x40) {
                    m_oscillators[osc].wavetblpointer |= 0x10000;
                } else {
                    m_oscillators[osc].wavetblpointer &= 0xffff;
                }

                m_oscillators[osc].wavetblsize = ((data >> 3) & 7);
                m_oscillators[osc].wtsize = wavesizes[m_oscillators[osc].wavetblsize];
                m_oscillators[osc].resolution = (data & 7);
                break;
        }
    } else {
        // Global registers
        switch (offset) {
            case 0xe0:  // Interrupt status - read only
                break;

            case 0xe1:  // Oscillator enable
                m_rege1 = data | 0xc1;
                m_oscsenabled = ((data >> 1) & 0x1f) + 1;
                // A write just before the old terminal count collides with
                // the scan reset. The next row is (last | $15) + 1.
                if (m_scan_count != m_oscsenabled && m_slot != 0 && m_slot + 1 == m_scan_count) {
                    const int jump = (m_slot | 0x15) + 1;
                    if (jump < 32) m_slot = jump;
                }
                m_count_delay = m_oscsenabled > m_scan_count ? 2 : 1;
                update_slew();
                break;

            case 0xe2:  // A/D converter - read only
                break;
        }
    }
}
