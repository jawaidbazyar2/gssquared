/*
 *   Connects the Second Sight card (ss_card.hpp) to a GSSquared machine: EPROM
 *   image, slot bus, clock, Apple IRQ, options and EEPROM in the system config,
 *   menus, monitor and debugger.
 *
 *   Every access on the slot bus goes from the MMU to the card: Mega II
 *   accesses on a IIgs, all CPU accesses on a IIe.
 *
 *   Sources: Second Sight manual (installation and monitor choice); Apple IIgs
 *   Technical Note 68 (Mega II bank signal); ROM_BEEF.asm Reset at
 *   https://github.com/jawaidbazyar2/secondsight .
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

// State of the card in its slot. Deleted by the shutdown handler in
// init_secondsight_z180().
struct secondsight_z180_state_t {
    computer_t *computer;
    SlotType_t slot;
    std::unique_ptr<SSCard> card;
    std::unique_ptr<SecondSightDisplay> display;
    // settings: the user's choices. installed: what the card has now, which is
    // the monitor it senses and the hardware from its last power-on.
    SSSettings settings, installed;
    // EEPROM words that the system config has.
    std::array<uint16_t, 64> eeprom_saved;

    secondsight_z180_state_t(computer_t *computer, SlotType_t slot)
        : computer(computer), slot(slot), settings(computer, slot), installed(settings) {}
};

// eeprom property: the chip's 64 words, four hexadecimal digits each.
static constexpr size_t EEPROM_DIGITS = 64 * 4;

// If the property is missing or not valid, the chip stays erased.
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

// Save the EEPROM words if the card has changed them.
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

// Run the card up to the current host time and return it, for the debugger.
static SSCard &secondsight_card_now(secondsight_z180_state_t *st) {
    st->card->catch_up(st->computer->clock->get_c14m());
    return *st->card;
}

static std::unique_ptr<uint8_t[]> secondsight_load_rom(const char *filename) {
    const std::string path = std::string("roms/cards/secondsight/") + filename;
    ResourceFile rom(path.c_str(), READ_ONLY);
    std::unique_ptr<uint8_t[]> image(rom.load());
    if (rom.size() != SSCard::ROM_SIZE)
        throw std::runtime_error("Second Sight: " + path + " must be 131072 bytes");
    return image;
}

static SSCapture::LatticeMap secondsight_lattice_map(const SSSettings &settings) {
    return settings.lattice_v2 ? SSCapture::LatticeMap::V2 : SSCapture::LatticeMap::BE8C;
}

// Second Sight menus. New hardware applies at power-on or Restart, a new
// monitor at the next frame.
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

    // Some builds don't have the VGA LCD (CardMonitor::offered). If the
    // settings select it in such a build, the VGA CRT is drawn, so the menu
    // marks the VGA CRT.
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

void init_secondsight_z180(computer_t *computer, SlotType_t slot) {
    // A IIgs CPU has its own MMU, and only that one knows which accesses go to
    // the slot bus.
    MMU *mmu = computer->cpu->mmu;
    auto *st = new secondsight_z180_state_t(computer, slot);
    const SSSettings &settings = st->settings;
    auto image = secondsight_load_rom(settings.rom_filename());
    st->card = std::make_unique<SSCard>(image.get(), computer->clock->get_c14m_per_second(),
                                      secondsight_lattice_map(settings), settings.int0_pullup);
    st->card->video().monitor_type_w(settings.rgb_monitor());
    secondsight_load_eeprom(st);
    st->card->irq_handler = [computer, slot](bool asserted) {
        computer->irq_control->set_irq((device_irq_id)slot, asserted);
    };
    // Run the card in a cycle handler, not from a C14M timer: timer events cut
    // the CPU's batches short, which costs at least four times as much with a
    // 14 MHz CPU in the web build. When the handler runs, the card has observed
    // every access before the current cycle, as advance() needs.
    computer->clock->set_cycle_handler(
        [card = st->card.get(), clock = computer->clock] { card->advance(clock->get_c14m()); });

    // transfer.m2b0 is the IIgs bank bit on slot pin 35. On a ROM 01 IIgs only
    // slot 3 has it (Second Sight manual p. 30). In other slots the card reads
    // it as low and copies the Super Hi-Res screen wrong.
    mmu->add_bus_observer(slot, [st, clock = computer->clock](slot_bus_transfer_t &transfer) {
        // A debugger read is not a bus cycle, so the card must not see an
        // access.
        if (transfer.inspect) {
            st->card->inspect(transfer, clock->get_c14m());
            return false;
        }
        return st->card->observe(transfer);
    });

    // After the user selects a new monitor, the card senses its cable type at
    // once, but the firmware only reads that when it sets a mode (ROM_BEEF.asm
    // monitor and mode initialization). Until then the current mode stays as it
    // is.
    computer->device_frame_dispatcher->registerHandler([st, computer]() {
        if (st->installed.rgb_monitor() != st->settings.rgb_monitor()) {
            // Until now the card had the old monitor's cable.
            st->card->catch_up(computer->clock->get_c14m());
            st->installed.monitor = st->settings.monitor;
            st->card->video().monitor_type_w(st->settings.rgb_monitor());
            if (st->display)
                st->display->show_notice("Second Sight monitor changed; if blank, change mode or Restart");
        }
        secondsight_save_eeprom(st);
        return true;
    });
    st->display = std::make_unique<SecondSightDisplay>(computer, *st->card, st->settings);
    secondsight_z180_menus(st);
    // A cold start applies the user's new firmware, Lattice chip or INT0
    // pull-up: switch the card off and on. Any other reset is only the slot's
    // reset line, which leaves the card's SRAM and its U7 Lattice chip as they
    // are.
    computer->register_reset_handler([st, computer](bool cold_start) {
        const SSSettings &settings = st->settings;
        if (cold_start && !st->installed.same_hardware(settings)) {
            auto image = secondsight_load_rom(settings.rom_filename());
            st->card->change_hardware(computer->clock->get_c14m(), image.get(), secondsight_lattice_map(settings),
                                     settings.int0_pullup);
            st->installed = settings;
        } else {
            st->card->reset(computer->clock->get_c14m());
        }
        st->installed.monitor = settings.monitor;
        st->card->video().monitor_type_w(settings.rgb_monitor());
        return true;
    });
    // Stop the bus accesses and remove the display first. Then save the EEPROM,
    // while the card still exists.
    computer->register_shutdown_handler([st, computer, mmu, slot]() {
        mmu->remove_bus_observer(slot);
        st->card->catch_up(computer->clock->get_c14m());
        st->display.reset();
        secondsight_save_eeprom(st);
        delete st;
        return true;
    });
    computer->register_debug_display_handler("ss-z180", DH_SECOND_SIGHT_Z180, [st]() {
        // Same order as SSSettings::Firmware.
        static const char *const firmware[] = {"1.4-BEEF", "1.5-CBFC", "2.0-3277"};
        return secondsight_debug_board(secondsight_card_now(st), firmware[st->installed.firmware], st->installed.int0_pullup);
    });
    computer->register_debug_display_handler("z180", DH_SECOND_SIGHT_CPU,
                                             [st]() { return secondsight_debug_z180(secondsight_card_now(st)); });
    computer->register_debug_display_handler("oti087", DH_SECOND_SIGHT_OTI087,
                                             [st]() { return secondsight_debug_oti087(secondsight_card_now(st)); });
    computer->register_debug_display_handler("bt481", DH_SECOND_SIGHT_BT481,
                                             [st]() { return secondsight_debug_bt481(secondsight_card_now(st)); });
    secondsight_debug_memory([st]() -> SSCard & { return secondsight_card_now(st); }, computer->debug_memory);
}
