/*
 *   Connect the Second Sight card model to a GSSquared machine: an Apple
 *   IIgs or IIe. The card's Z8S180 runs its firmware in SSCard; this adapter
 *   supplies the ROM, observes Apple bus accesses, saves configuration memory
 *   in the system config and attaches the monitor.
 *
 *   The machine's MMU reports each slot bus access to the card: on a IIgs the
 *   accesses of the Mega II, the chip supplying the slow Apple II memory and
 *   slot bus; on a IIe each CPU access.
 *   An IRQ is an interrupt request to the Apple CPU. EEPROM is electrically
 *   erasable memory that keeps the card's settings after power-off.
 *   Sources: Second Sight manual (installation and monitor choice), Apple
 *   IIgs Technical Note 68 (Mega II bank signal), and ROM_BEEF.asm Reset at
 *   https://github.com/jawaidbazyar2/secondsight . Resource loading, the
 *   system config and callback lifetime are application policy.
 */

#include "ss_z180.hpp"
#include "ss_card.hpp"
#include "ss_debug.hpp"
#include "ss_display.hpp"
#include "ss_settings.hpp"
#include "computer.hpp"
#include "cpu.hpp"
#include "mmus/mmu.hpp"
#include "videosystem.hpp"
#include "util/DebugHandlerIDs.hpp"
#include "util/HexDecode.hpp"
#include "util/ResourceFile.hpp"
#include <memory>
#include <stdexcept>
#include <string>

// Lifetime bundle owned by the machine's shutdown hook. It owns SSCard and
// its display.
struct secondsight_z180_state_t {
    computer_t *computer;
    SlotType_t slot;
    std::unique_ptr<SSCard> card;
    std::unique_ptr<SecondSightDisplay> display;
    // The user's choices, and what the running card has of them: the cable
    // it senses, and the hardware it took at its last power-on.
    SSSettings settings;
    bool rgb_monitor = false;
    int firmware = SSSettings::FW_14;
    bool lattice_v2 = false;
    bool int0_pullup = false;
    // The EEPROM words that the system config has.
    std::array<uint16_t, 64> eeprom_saved;
    // Card for the clock's cycle hook; cleared before the card goes.
    std::shared_ptr<SSCard *> time_target;

    secondsight_z180_state_t(computer_t *computer, SlotType_t slot)
        : computer(computer), slot(slot), settings(computer, slot) {}
};

// The eeprom property holds the chip's 64 words, four hexadecimal digits each.
static constexpr size_t EEPROM_DIGITS = 64 * 4;

// Restore the serial EEPROM words without clocking its serial interface.
// Missing or invalid words leave the chip erased.
static void secondsight_load_eeprom(secondsight_z180_state_t *st) {
    const auto &properties = st->computer->get_system()->card_properties[st->slot];
    const auto found = properties.find("eeprom");
    if (found != properties.end()) {
        const std::string &text = found->second;
        if (text.size() == EEPROM_DIGITS && text.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) {
            std::array<uint16_t, 64> words;
            for (size_t i = 0; i < words.size(); ++i)
                words[i] = uint16_t(std::stoul(text.substr(i * 4, 4), nullptr, 16));
            st->card->video().serial_eeprom().set_contents(words);
        } else {
            fprintf(stderr, "Second Sight: invalid eeprom (expected %zu hexadecimal digits)\n", EEPROM_DIGITS);
        }
    }
    st->eeprom_saved = st->card->video().serial_eeprom().contents();
}

// Save the EEPROM words when the card has changed them.
static void secondsight_save_eeprom(secondsight_z180_state_t *st) {
    const auto &words = st->card->video().serial_eeprom().contents();
    if (words == st->eeprom_saved)
        return;
    st->eeprom_saved = words;
    std::string text(EEPROM_DIGITS, '0');
    for (size_t i = 0; i < words.size(); ++i)
        decode_hex_word(&text[i * 4], words[i]);
    st->computer->persist_card_property(st->slot, "eeprom", text);
}

// The card at the present host time, for the debugger.
static SSCard &secondsight_card_now(secondsight_z180_state_t *st) {
    st->card->catch_up(st->computer->clock->get_c14m());
    return *st->card;
}

// Load the selected 128 KiB EPROM through the normal resource path; reject
// a truncated image before connecting it to the processor bus.
static std::unique_ptr<uint8_t[]> secondsight_load_rom(const char *filename) {
    const std::string path = std::string("roms/cards/secondsight/") + filename;
    ResourceFile rom(path.c_str(), READ_ONLY);
    std::unique_ptr<uint8_t[]> image(rom.load());
    if (rom.size() != SSCard::ROM_SIZE)
        throw std::runtime_error("Second Sight: " + path + " must be 131072 bytes");
    return image;
}

// Add the card's choices to the application menus (computer_t::
// register_device_menu). A hardware choice waits for power-on or Restart; the
// frame hook and the display take a monitor choice at once.
static void secondsight_z180_menus(secondsight_z180_state_t *st) {
    computer_t *computer = st->computer;
    SSSettings *settings = &st->settings;
    auto choice = [](const char *label, std::function<bool()> checked, std::function<void()> select) {
        return device_menu_entry_t{label, std::move(select), std::move(checked), {}};
    };
    auto submenu = [](const char *label, std::vector<device_menu_entry_t> entries) {
        return device_menu_entry_t{label, {}, {}, std::move(entries)};
    };
    auto firmware = [&](const char *label, int value) {
        return choice(label, [=] { return settings->firmware == value; }, [=] { settings->set_firmware(value); });
    };
    auto lattice = [&](const char *label, bool v2) {
        return choice(label, [=] { return settings->lattice_v2 == v2; }, [=] { settings->set_lattice_v2(v2); });
    };
    auto int0 = [&](const char *label, bool fitted) {
        return choice(label, [=] { return settings->int0_pullup == fitted; }, [=] { settings->set_int0_pullup(fitted); });
    };
    computer->register_device_menu(DEVICE_MENU_SETTINGS, submenu("Second Sight", {
        device_menu_entry_t{"Applies at power-on or Restart", {}, {}, {}},
        submenu("Firmware", {
            firmware("1.4-BEEF (original)", SSSettings::FW_14),
            firmware("1.5-CBFC", SSSettings::FW_15),
            firmware("2.0-3277", SSSettings::FW_20),
        }),
        submenu("Lattice chip", {
            lattice("Original (BE8C)", false),
            lattice("v2.0 (BBB1)", true),
        }),
        submenu("INT0 pull-up", {
            int0("None (stock card)", false),
            int0("Added (card modification)", true),
        }),
    }));

    // A stored VGA LCD shows as the VGA CRT where the LCD is not offered.
    const bool lcd = CardMonitor::offered(CardMonitor::VGA_LCD);
    auto monitor = [&](const char *label, CardMonitor::Type value) {
        return choice(label, [=] {
            const bool lcd_as_crt = settings->monitor == CardMonitor::VGA_LCD && !lcd;
            return (lcd_as_crt ? CardMonitor::VGA_CRT : settings->monitor) == value;
        }, [=] { settings->set_monitor(value); });
    };
    std::vector<device_menu_entry_t> monitors = {monitor("VGA CRT", CardMonitor::VGA_CRT)};
    if (lcd) monitors.push_back(monitor("VGA LCD", CardMonitor::VGA_LCD));
    monitors.push_back(monitor("AppleColor RGB", CardMonitor::APPLECOLOR_RGB));
    computer->register_device_menu(DEVICE_MENU_DISPLAY, submenu("Second Sight", {
        submenu("Monitor", std::move(monitors)),
    }));
}

// Install the card in computer at slot, which identifies its Apple IRQ source.
// The shutdown callback owns the state allocated here. Firmware selection is
// independent of the U7 Lattice chip capture equations.
void init_secondsight_z180(computer_t *computer, SlotType_t slot) {
    // The MMU that the CPU uses reports the slot bus accesses.
    MMU *mmu = computer->cpu->mmu;
    auto *st = new secondsight_z180_state_t(computer, slot);
    const SSSettings &settings = st->settings;
    auto image = secondsight_load_rom(settings.rom_filename());
    st->firmware = settings.firmware;
    st->lattice_v2 = settings.lattice_v2;
    st->int0_pullup = settings.int0_pullup;
    st->card = std::make_unique<SSCard>(image.get(), computer->clock->get_c14m_per_second(),
                                      st->lattice_v2 ? SSCapture::LatticeMap::V2 : SSCapture::LatticeMap::BE8C,
                                      st->int0_pullup);
    st->rgb_monitor = settings.monitor == CardMonitor::APPLECOLOR_RGB;
    st->card->video().monitor_type_w(st->rgb_monitor);
    secondsight_load_eeprom(st);
    st->card->irq_handler = [computer, slot](bool asserted) {
        computer->irq_control->set_irq((device_irq_id)slot, asserted);
    };
    st->card->held_progress = [mmu](uint64_t ticks) { mmu->advance_bus_hold(ticks); };
    // Every slot bus access before the current cycle has been observed.
    // This is not a C14M timer, because timer events cut the CPU's batches
    // short. With a 14 MHz CPU in the web build, that costs at least four
    // times as much as this handler.
    st->time_target = std::make_shared<SSCard *>(st->card.get());
    computer->clock->set_cycle_handler([target = st->time_target, clock = computer->clock] {
        if (SSCard *card = *target) card->advance(clock->get_c14m());
    });

    // The MMU gives M2B0, the original Apple bank bit, as this slot gets it
    // (the slots: Second Sight manual p. 30). A slot without it leaves pin 35
    // undriven: the card sees it low and cannot copy the Super Hi-Res screen.
    mmu->add_bus_observer(slot, [st, clock = computer->clock](slot_bus_transfer_t &transfer) -> uint64_t {
        // A debugger access is not a bus cycle; it may only read the port.
        if (transfer.inspect) {
            st->card->inspect(transfer, clock->get_c14m());
            return 0;
        }
        return st->card->observe(transfer);
    });

    // This is where a monitor choice becomes a cable-sense input. The firmware
    // samples it when setting a mode, so it cannot rescale an active mode
    // immediately (ROM_BEEF.asm monitor/mode initialization).
    computer->device_frame_dispatcher->registerHandler([st, computer]() {
        const bool rgb = st->settings.monitor == CardMonitor::APPLECOLOR_RGB;
        if (st->rgb_monitor != rgb) {
            // A changed cable sense is an input at this host time.
            st->card->catch_up(computer->clock->get_c14m());
            st->rgb_monitor = rgb;
            st->card->video().monitor_type_w(rgb);
            if (st->display)
                st->display->show_notice("Second Sight monitor changed; if blank, change mode or Restart");
        }
        secondsight_save_eeprom(st);
        return true;
    });
    st->display = std::make_unique<SecondSightDisplay>(computer, *st->card, st->settings);
    secondsight_z180_menus(st);
    // Replacing ROM or capture equations, or fitting the INT0 pull-up, requires
    // a card power cycle. An ordinary Apple reset preserves the U7 Lattice chip
    // and captured RAM.
    computer->register_reset_handler([st, computer](bool cold_start) {
        const SSSettings &settings = st->settings;
        if (cold_start && (st->firmware != settings.firmware || st->lattice_v2 != settings.lattice_v2 ||
                           st->int0_pullup != settings.int0_pullup)) {
            auto image = secondsight_load_rom(settings.rom_filename());
            st->card->change_hardware(computer->clock->get_c14m(), image.get(),
                                     settings.lattice_v2 ? SSCapture::LatticeMap::V2 : SSCapture::LatticeMap::BE8C,
                                     settings.int0_pullup);
            st->firmware = settings.firmware;
            st->lattice_v2 = settings.lattice_v2;
            st->int0_pullup = settings.int0_pullup;
        } else {
            // With unchanged hardware, Apple restart does not power off U7 Lattice chip.
            st->card->reset(computer->clock->get_c14m());
        }
        st->rgb_monitor = settings.monitor == CardMonitor::APPLECOLOR_RGB;
        st->card->video().monitor_type_w(st->rgb_monitor);
        return true;
    });
    // Stop new bus accesses first, detach the display, then save EEPROM while
    // the chip still exists.
    computer->register_shutdown_handler([st, computer, mmu, slot]() {
        // Detach both host inputs before destroying the card. The clock
        // retains its callback, so its shared target must become null.
        mmu->remove_bus_observer(slot);
        *st->time_target = nullptr;
        st->card->catch_up(computer->clock->get_c14m());
        st->display.reset();
        secondsight_save_eeprom(st);
        delete st;
        return true;
    });
    computer->register_debug_display_handler("ss-z180", DH_SECOND_SIGHT_Z180, [st]() {
        // In the order of SSSettings::Firmware.
        static const char *const firmware[] = {"1.4-BEEF", "1.5-CBFC", "2.0-3277"};
        return secondsight_debug_board(secondsight_card_now(st), firmware[st->firmware], st->int0_pullup);
    });
    computer->register_debug_display_handler("z180", DH_SECOND_SIGHT_CPU,
                                             [st]() { return secondsight_debug_z180(secondsight_card_now(st)); });
    computer->register_debug_display_handler("oti087", DH_SECOND_SIGHT_OTI087,
                                             [st]() { return secondsight_debug_oti087(secondsight_card_now(st)); });
    computer->register_debug_display_handler("bt481", DH_SECOND_SIGHT_BT481,
                                             [st]() { return secondsight_debug_bt481(secondsight_card_now(st)); });
    secondsight_debug_memory([st]() -> SSCard & { return secondsight_card_now(st); }, computer->debug_memory);
}
