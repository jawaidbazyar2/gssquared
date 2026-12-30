/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "mb2.hpp"
#include "Phasor.hpp"
#include "util/DebugHandlerIDs.hpp"

namespace {

struct PhasorSlot {
    computer_t *computer;
    ay::CardAudio audio;
    Phasor card;
    uint64_t lastCycle;

    PhasorSlot(computer_t *computer, SlotType_t slot, const PhasorConfig &config)
        : computer(computer), audio(*computer->audio_system),
          card(computer->clock, *computer->irq_control, slot, audio.rate(), config),
          lastCycle(computer->clock->get_vid_cycles()) {}

    void catchUp() {
        const auto now = computer->clock->get_vid_cycles();
        if (now <= lastCycle) return;
        const auto elapsed = now - lastCycle;
        lastCycle = now;
        card.advance(elapsed, audio.waveform(), [this](PhasorAudio::Stereo frame) {
            audio.push(frame.left, frame.right);
        });
    }
};

void write_card(void *context, uint32_t addr, uint8_t data) {
    auto *slot = static_cast<PhasorSlot *>(context);
    slot->catchUp();
    slot->card.write(addr, data);
}

uint8_t read_card(void *context, uint32_t addr) {
    auto *slot = static_cast<PhasorSlot *>(context);
    slot->catchUp();
    return slot->card.read(addr, slot->computer->mmu->floating_bus_read());
}

void write_mode(void *context, uint32_t addr, uint8_t) {
    auto *slot = static_cast<PhasorSlot *>(context);
    slot->catchUp();
    slot->card.accessModeSwitch(addr);
}

uint8_t read_mode(void *context, uint32_t addr) {
    auto *slot = static_cast<PhasorSlot *>(context);
    slot->catchUp();
    const uint8_t bus = slot->computer->mmu->floating_bus_read();
    slot->card.accessModeSwitch(addr);
    return bus;
}

} // namespace

void init_slot_phasor(computer_t *computer, SlotType_t slot) {
    const auto *system = computer->get_system();
    const auto config = system ? system->phasor[slot] : PhasorConfig{};
    auto *state = new PhasorSlot(computer, slot, config);
    computer->mmu->map_c1cf_page_write_h(0xC0 + slot, {write_card, state}, "PHASOR_IO");
    computer->mmu->map_c1cf_page_read_h(0xC0 + slot, {read_card, state}, "PHASOR_IO");

    const uint16_t mode_base = PhasorLogic::modeSwitchBase(slot);
    for (uint16_t offset = 0; offset < 0x10; ++offset) {
        computer->mmu->set_C0XX_read_handler(mode_base + offset, {read_mode, state});
        computer->mmu->set_C0XX_write_handler(mode_base + offset, {write_mode, state});
    }

    computer->clock->set_cycle_handler([state]() {
        if (state->card.tickTimers()) state->catchUp();
    });
    computer->audio_system->register_device_reset_callback([state]() {
        state->catchUp();
        state->audio.configure();
        state->card.setRate(state->audio.rate());
    });
    computer->register_reset_handler([state](bool cold_start) {
        if (!cold_start) state->catchUp();
        state->lastCycle = state->computer->clock->get_vid_cycles();
        state->card.reset(cold_start);
        state->audio.clear();
        return true;
    });
    computer->device_frame_dispatcher->registerHandler([state, computer]() {
        state->catchUp();
        if (computer->execution_mode == EXEC_NORMAL) state->audio.flush();
        return true;
    });
    computer->register_shutdown_handler([state]() {
        delete state;
        return true;
    });
    computer->register_debug_display_handler("phasor " + std::to_string(slot), DH_PHASOR, [state]() {
        state->catchUp();
        auto *info = state->card.debug();
        state->computer->audio_system->getCurrentAudioFormat(info);
        return info;
    });
}
