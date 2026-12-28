/*
 *   Connects the Z-80 SoftCard (softcard_z80.hpp) to the machine: its page
 *   $CN00-$CNFF, speed option and menu, reset, and debugger views.
 */

#include "softcard.hpp"

#include "cpu.hpp"
#include "device_info.hpp"
#include "softcard_z80.hpp"
#include "util/DebugHandlerIDs.hpp"

// SoftCard::Speed uses the same order as the values of the card's speed
// property (device_info.cpp).
static SoftCard::Speed softcard_speed(computer_t *computer, SlotType_t slot) {
    const auto &properties = computer->get_system()->card_properties[slot];
    const auto found = properties.find("speed");
    if (found == properties.end()) return SoftCard::Speed::MHZ_2;
    return SoftCard::Speed(get_card_property(DEVICE_ID_SOFTCARD, "speed")->index_of(found->second));
}

static void softcard_menu(computer_t *computer, SlotType_t slot, SoftCard *card) {
    auto speed = [=](const char *label, SoftCard::Speed value) {
        return device_menu_entry_t{label, [=] {
            card->set_speed(value);
            computer->persist_card_property(slot, "speed", get_card_property(DEVICE_ID_SOFTCARD, "speed")->values[int(value)]);
        }, [=] { return card->speed() == value; }, {}};
    };
    computer->register_device_menu(DEVICE_MENU_SETTINGS, device_menu_entry_t{"Z-80 SoftCard", {}, {}, {
        speed("2 MHz (original)", SoftCard::Speed::MHZ_2),
        speed("4 MHz", SoftCard::Speed::MHZ_4),
        speed("7 MHz", SoftCard::Speed::MHZ_7),
    }});
}

void init_slot_softcard(computer_t *computer, SlotType_t slot) {
    auto *card = new SoftCard(computer->cpu->mmu, computer->clock, slot, softcard_speed(computer, slot));
    computer->mmu->map_c1cf_page_write_h(0xC0 + slot,
        {[](void *context, uint32_t, uint8_t) { static_cast<SoftCard *>(context)->select(); }, card}, "SOFTCARD");
    computer->register_reset_handler([card](bool) {
        card->reset();
        return true;
    });
    computer->register_debug_display_handler("softcard", DH_SOFTCARD, [card] { return card->debug(); });
    // For the debugger: 64 KB of memory, at Z80 addresses.
    computer->debug_memory.add({"softcard", 0x10000, [card](uint32_t start, uint32_t count, uint8_t *out) {
        for (uint32_t i = 0; i < count; ++i) out[i] = card->peek(uint16_t(start + i));
    }, [card](uint16_t &address, unsigned count) { return card->list(address, count); }});
    softcard_menu(computer, slot, card);
    computer->register_shutdown_handler([card] {
        delete card;
        return true;
    });
}
