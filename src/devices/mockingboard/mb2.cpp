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
#include "MockingboardCard.hpp"
#include "util/DebugHandlerIDs.hpp"

void init_slot_mockingboard(computer_t *computer, SlotType_t slot) {
    using Mockingboard = MockingboardCard<ay::CardAudio>;
    auto *card = new Mockingboard(*computer->clock, *computer->irq_control, slot, *computer->audio_system);
    computer->mmu->map_c1cf_page_write_h(0xC0 + slot, {
        [](void *ctx, uint32_t addr, uint8_t value) { static_cast<Mockingboard *>(ctx)->write(addr, value); },
        card}, "MB_IO");
    computer->mmu->map_c1cf_page_read_h(0xC0 + slot, {
        [](void *ctx, uint32_t addr) { return static_cast<Mockingboard *>(ctx)->read(addr); },
        card}, "MB_IO");
    computer->audio_system->register_device_reset_callback([card]() { card->deviceChanged(); });
    computer->register_reset_handler([card](bool cold) { card->reset(cold); return true; });
    computer->device_frame_dispatcher->registerHandler([card, computer]() {
        card->frame(computer->execution_mode == EXEC_NORMAL);
        return true;
    });
    computer->register_shutdown_handler([card]() { delete card; return true; });
    computer->register_debug_display_handler("mockingboard", DH_MOCKINGBOARD, [card, computer]() {
        auto *df = card->debug();
        computer->audio_system->getCurrentAudioFormat(df);
        return df;
    });
}
