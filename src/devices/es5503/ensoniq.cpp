#include "ensoniq.hpp"
#include <algorithm>
#include <cmath>

// Useful constants from MAME implementation
static constexpr uint16_t wavesizes[8] = { 256, 512, 1024, 2048, 4096, 8192, 16384, 32768 };
static constexpr uint32_t wavemasks[8] = { 0x1ff00, 0x1fe00, 0x1fc00, 0x1f800, 0x1f000, 0x1e000, 0x1c000, 0x18000 };
static constexpr uint32_t accmasks[8]  = { 0xff, 0x1ff, 0x3ff, 0x7ff, 0xfff, 0x1fff, 0x3fff, 0x7fff };
static constexpr int      resshifts[8] = { 9, 10, 11, 12, 13, 14, 15, 16 };

// $C03C attenuator, Q8 divisors. Same ~2 dB steps as SpeakerFX::volume_table.
// The mix is divided by (entry/256). Step 15 is 256, so the mix is unchanged.
// Step 0 is mute. Every other step is a cut. There is no /8 and no boost.
static constexpr int32_t k_sys_atten_q8[16] = {
    0,
    6434, 5108, 4058, 3222, 2560, 2034, 1615,
    1283, 1019, 809, 643, 511, 406, 322, 256
};

// Analog gain after the DOC attenuator. One averaged slot at system volume 6
// would otherwise sit at −18 dBFS; 64× (+36 dB) brings a $3C voice on the
// highest oscillator of a 4-oscillator frame to about 0 dBFS. Applied in the
// same int64 product as the slot divide so the remainder is not thrown away first.
static constexpr int32_t k_doc_makeup = 64;

// MC3340 control voltage does not follow sub-ms $C03C blips. One-pole, 20 ms.
static constexpr float k_vol_slew_ms = 20.0f;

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
    m_previous_output = 0;
    m_modulation = -1;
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
    if (!halted) {
        m_channel_strobe = o.control >> 4;
        if (!modulator) {
            const int volume = m_modulation < 0 ? o.vol : m_modulation;
            m_previous_output = (int(previous) - 128) * volume;
        }
        int channel = m_channel_strobe & (m_output_channels - 1);
        if (m_output_channels == 2) channel ^= 1; // TN #19: odd left, even right
        m_mix_buffer[channel] += m_previous_output * (last ? 3 : 1);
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
    const int32_t atten = k_sys_atten_q8[sys_volume & 15];
    const float target = atten ? 256.0f / atten : 0.0f;
    if (m_vol_gain < 0.0f) m_vol_gain = target;
    m_vol_gain += m_slew * (target - m_vol_gain);
}

void ES5503::finish_frame(int16_t *frame, uint8_t sys_volume) {
    advance_volume(sys_volume);
    const int32_t gain = int32_t(m_vol_gain * 65536.0f);
    const int64_t denom = int64_t(m_frame_slots) << 16;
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
