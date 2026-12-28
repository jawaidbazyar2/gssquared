// SPDX-License-Identifier: GPL-3.0-or-later
#include "mb2.hpp"
#include "Phasor.hpp"
#include "util/DebugHandlerIDs.hpp"

namespace {

struct PhasorSlot {
    computer_t* computer;
    const device_irq_id irq_id;
    Phasor card;
    SDL_AudioStream* stream;
    std::vector<float> frame;
    std::array<float, 256> right_delay{};
    size_t delay_pos = 0;

    PhasorSlot(computer_t* host, SlotType_t slot, PhasorConfig config)
        : computer(host), irq_id(static_cast<device_irq_id>(slot)),
          card(*host->clock, host->audio_system, slot, config),
          stream(host->audio_system->create_stream(OUTPUT_SAMPLE_RATE_INT, 2, SDL_AUDIO_F32, false)) {
        frame.reserve(2 * (OUTPUT_SAMPLE_RATE_INT / 49 + 1));
    }

    void syncIrq() {
        computer->irq_control->set_irq(irq_id, card.irq());
    }

    void clock() {
        std::array<float, 2> output;
        const bool sampled = card.tick(output);
        syncIrq();
        if (!sampled || !stream || computer->execution_mode != EXEC_NORMAL) return;
        // Apply the existing host mono helper after the physical stereo mix.
        if (computer->audio_system->get_decorrelation()) {
            std::swap(output[1], right_delay[delay_pos]);
            delay_pos = (delay_pos + 1) % right_delay.size();
        }
        frame.push_back(output[0]);
        frame.push_back(output[1]);
    }

    void flush() {
        // Match Mockingboard's 100 ms host queue limit. Chip clocks keep
        // running during stalls even when we have to discard host audio.
        auto* audio = computer->audio_system;
        constexpr int max_bytes = OUTPUT_SAMPLE_RATE_INT / 10 * 2 * sizeof(float);
        if (stream && !frame.empty() && audio->get_stream_queued(stream) < max_bytes) {
            audio->put_stream_data(stream, frame.data(), frame.size() * sizeof(float));
        }
        frame.clear();
    }
};

void write_card(void* ctx, uint32_t addr, uint8_t data) {
    auto* slot = static_cast<PhasorSlot*>(ctx);
    slot->card.write(addr & 0xff, data);
    slot->syncIrq();
}

uint8_t read_card(void* ctx, uint32_t addr) {
    auto* slot = static_cast<PhasorSlot*>(ctx);
    const uint8_t value = slot->card.read(addr & 0xff, slot->computer->mmu->floating_bus_read());
    slot->syncIrq();
    return value;
}

void write_mode(void* ctx, uint32_t addr, uint8_t) {
    auto* slot = static_cast<PhasorSlot*>(ctx);
    slot->card.select(addr);
    slot->syncIrq();
}

uint8_t read_mode(void* ctx, uint32_t addr) {
    write_mode(ctx, addr, 0);
    return static_cast<PhasorSlot*>(ctx)->computer->mmu->floating_bus_read();
}

} // namespace

void init_slot_phasor(computer_t* computer, SlotType_t slot) {
    const auto* system = computer->get_system();
    auto* state = new PhasorSlot(computer, slot, system ? system->phasor[slot] : PhasorConfig{});
    auto* mmu = computer->mmu;
    mmu->map_c1cf_page_write_h(0xC0 + slot, {write_card, state}, "PHASOR_IO");
    mmu->map_c1cf_page_read_h(0xC0 + slot, {read_card, state}, "PHASOR_IO");
    const uint16_t base = PhasorLogic::modeSwitchBase(slot);
    for (uint16_t i = 0; i < 16; ++i) {
        mmu->set_C0XX_read_handler(base + i, {read_mode, state});
        mmu->set_C0XX_write_handler(base + i, {write_mode, state});
    }
    computer->clock->set_cycle_handler([state]() { state->clock(); });
    computer->register_reset_handler([state](bool) {
        state->card.reset();
        state->syncIrq();
        state->right_delay.fill(0);
        state->delay_pos = 0;
        state->frame.clear();
        if (state->stream) SDL_ClearAudioStream(state->stream);
        return true;
    });
    computer->device_frame_dispatcher->registerHandler([state]() {
        state->flush();
        return true;
    });
    computer->register_shutdown_handler([state]() {
        state->computer->irq_control->deassert_irq(state->irq_id);
        if (state->stream) state->computer->audio_system->destroy_stream(state->stream);
        delete state;
        return true;
    });
    computer->register_debug_display_handler("phasor", DH_PHASOR, [state]() {
        auto* info = new DebugFormatter();
        state->card.debug(info);
        return info;
    });
}
