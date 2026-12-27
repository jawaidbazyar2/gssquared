/*
 *   Connect the Second Sight card model to a GSSquared machine: an Apple
 *   IIgs or IIe. The card's Z8S180 runs its firmware in SSCard; this adapter
 *   supplies the ROM, observes Apple bus accesses, saves configuration memory
 *   and attaches the monitor.
 *
 *   The machine's MMU reports each slot bus access to the card: on a IIgs the
 *   accesses of the Mega II, the chip supplying the slow Apple II memory and
 *   slot bus; on a IIe each CPU access.
 *   An IRQ is an interrupt request to the Apple CPU. EEPROM is electrically
 *   erasable memory that keeps the card's settings after power-off.
 *   Sources: Second Sight manual (installation and monitor choice), Apple
 *   IIgs Technical Note 68 (Mega II bank signal), and ROM_BEEF.asm Reset at
 *   https://github.com/jawaidbazyar2/secondsight . Resource loading, file
 *   persistence and callback lifetime are application policy.
 */

#include "ss_z180.hpp"
#include "ss_card.hpp"
#include "ss_display.hpp"
#include "ss_settings.hpp"
#include "ss_lcd_gpu.hpp"
#include "computer.hpp"
#include "cpu.hpp"
#include "mmus/mmu.hpp"
#include "videosystem.hpp"
#include "util/DebugHandlerIDs.hpp"
#include "util/ResourceFile.hpp"
#include <memory>
#include <stdexcept>
#include <filesystem>
#include <fstream>
#include "paths.hpp"

// Lifetime bundle owned by the machine's shutdown hook. It owns SSCard and
// its display; the saved EEPROM snapshot detects changes on exit.
struct secondsight_z180_state_t {
    std::unique_ptr<SSCard> card;
    std::unique_ptr<SecondSightDisplay> display;
    // The user's choices, and what the running card has of them: the cable
    // it senses, and the hardware it took at its last power-on.
    SSSettings settings;
    bool rgb_monitor = false;
    int firmware = SSSettings::FW_14;
    bool lattice_v2 = false;
    bool int0_pullup = false;
    std::string eeprom_path;
    std::array<uint16_t, 64> eeprom_initial;
    // Card for the clock's cycle hook; cleared before the card goes.
    std::shared_ptr<SSCard *> time_target;
};

// Restore the serial EEPROM words without clocking its serial interface.
static void secondsight_load_eeprom(secondsight_z180_state_t *st) {
    std::ifstream file(st->eeprom_path, std::ios::binary);
    std::array<uint8_t, 128> data;
    // Accept exactly 128 bytes. A missing, short or oversized file leaves the
    // erased chip defaults intact. Disk words are low byte first.
    if (file.read((char *)data.data(), data.size()) && file.peek() == std::ifstream::traits_type::eof()) {
        std::array<uint16_t, 64> words;
        for (size_t i = 0; i < words.size(); ++i)
            words[i] = data[i * 2] | (uint16_t(data[i * 2 + 1]) << 8);
        st->card->video().serial_eeprom().set_contents(words);
    }
    st->eeprom_initial = st->card->video().serial_eeprom().contents();
}

// Persist changed EEPROM contents; ordinary card reset retains these words.
static void secondsight_save_eeprom(secondsight_z180_state_t *st) {
    const auto &words = st->card->video().serial_eeprom().contents();
    if (words == st->eeprom_initial)
        return;
    std::array<uint8_t, 128> data;
    for (size_t i = 0; i < words.size(); ++i) {
        data[i * 2] = words[i];
        data[i * 2 + 1] = words[i] >> 8;
    }
    // Write a complete replacement before renaming it over the saved file.
    // A write failure must not truncate the last usable EEPROM image.
    const std::string temporary = st->eeprom_path + ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file.write((const char *)data.data(), data.size());
    file.close();
    std::error_code error;
    if (file)
        std::filesystem::rename(temporary, st->eeprom_path, error);
    if (!file || error)
        fprintf(stderr, "Second Sight: failed to save EEPROM %s\n", st->eeprom_path.c_str());
}

// Catch st up to computer's host clock and allocate a debugger panel snapshot.
// The caller owns the returned formatter.
static DebugFormatter *secondsight_z180_debug(secondsight_z180_state_t *st, computer_t *computer) {
    st->card->catch_up(computer->clock->get_c14m());
    auto *df = new DebugFormatter;
    auto &card = *st->card;
    const auto state = card.processor().get_state();
    const auto &capture = card.capture_state();
    df->addLine("Second Sight (with Z180)");
    df->addLine("Z180 PC: %04X physical: %05X clock: %u T states: %llu", state.pc,
                card.processor().physical_address(state.pc), card.processor().clock_hz(), state.tstates);
    df->addLine("Apple data in: %02X out: %02X event: %02X pending: %d bands: %02X", capture.host_input, card.output_latch(),
                capture.event_address, capture.pending, capture.bands);
    df->addLine("D3: %d inhibit: %d B: %d HIRES: %d PAGE2: %d RAMWRT: %d 80STORE: %d", capture.mode_d3,
                capture.copy_inhibit, capture.bank_held, capture.hires, capture.page2, capture.ramwrt, capture.store80);
    df->addLine("Copies: %llu events: %llu stalls: %llu held 14M ticks: %llu", card.copies, card.events, card.stalls,
                card.stall_ticks);
    return df;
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
// frame hook and the display take a monitor or view choice at once.
static void secondsight_z180_menus(computer_t *computer, secondsight_z180_state_t *st) {
    SSSettings *settings = &st->settings;
    auto choice = [](const char *label, std::function<bool()> checked, std::function<void()> select) {
        return device_menu_entry_t{label, std::move(select), std::move(checked)};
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
        device_menu_entry_t{"Applies at power-on or Restart"},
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
    const bool lcd = ss_lcd_offered();
    auto monitor = [&](const char *label, int value) {
        return choice(label, [=] {
            const bool lcd_as_crt = settings->monitor == SSSettings::MONITOR_VGA_LCD && !lcd;
            return (lcd_as_crt ? int(SSSettings::MONITOR_VGA_CRT) : settings->monitor) == value;
        }, [=] { settings->set_monitor(value); });
    };
    auto view = [&](const char *label, int value) {
        return choice(label, [=] { return settings->view() == value; }, [=] { settings->set_view(value); });
    };
    std::vector<device_menu_entry_t> monitors = {monitor("VGA CRT", SSSettings::MONITOR_VGA_CRT)};
    if (lcd) monitors.push_back(monitor("VGA LCD", SSSettings::MONITOR_VGA_LCD));
    monitors.push_back(monitor("AppleColor RGB", SSSettings::MONITOR_RGB));
    computer->register_device_menu(DEVICE_MENU_DISPLAY, submenu("Second Sight", {
        submenu("Monitor", std::move(monitors)),
        submenu("View", {
            view(platform_is_iigs(computer->platform->id) ? "IIgs monitor" : "IIe monitor", SSSettings::VIEW_APPLE),
            view("Second Sight monitor", SSSettings::VIEW_CARD),
            view("Both", SSSettings::VIEW_BOTH),
        }),
    }));
}

// Install the card in computer at slot, which identifies its Apple IRQ source.
// The shutdown callback owns the state allocated here. Firmware selection is
// independent of the U7 Lattice chip capture equations.
void init_secondsight_z180(computer_t *computer, SlotType_t slot) {
    // The MMU that the CPU uses reports the slot bus accesses.
    MMU *mmu = computer->cpu->mmu;
    SSSettings settings;
    settings.load();
    auto image = secondsight_load_rom(settings.rom_filename());
    auto *st = new secondsight_z180_state_t;
    st->settings = settings;
    st->firmware = settings.firmware;
    st->lattice_v2 = settings.lattice_v2;
    st->int0_pullup = settings.int0_pullup;
    st->card = std::make_unique<SSCard>(image.get(), computer->clock->get_c14m_per_second(),
                                      st->lattice_v2 ? SSCapture::LatticeMap::V2 : SSCapture::LatticeMap::BE8C,
                                      st->int0_pullup);
    st->rgb_monitor = settings.monitor == SSSettings::MONITOR_RGB;
    st->card->video().monitor_type_w(st->rgb_monitor);
    if (computer->get_config_path().empty()) Paths::calc_pref(st->eeprom_path, "secondsight.eeprom");
    else st->eeprom_path = computer->get_config_path() + ".secondsight.eeprom";
    secondsight_load_eeprom(st);
    st->card->irq_handler = [computer, slot](bool asserted) {
        computer->irq_control->set_irq((device_irq_id)slot, asserted);
    };
    st->card->held_progress = [mmu](uint64_t ticks) { mmu->advance_bus_hold(ticks); };
    // Every slot bus access before the current cycle has been observed.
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
        const bool rgb = st->settings.monitor == SSSettings::MONITOR_RGB;
        if (st->rgb_monitor != rgb) {
            // A changed cable sense is an input at this host time.
            st->card->catch_up(computer->clock->get_c14m());
            st->rgb_monitor = rgb;
            st->card->video().monitor_type_w(rgb);
            if (st->display)
                st->display->show_notice("Second Sight monitor changed; if blank, change mode or Restart");
        }
        return true;
    });
    st->display = std::make_unique<SecondSightDisplay>(computer, *st->card, st->settings);
    secondsight_z180_menus(computer, st);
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
        st->rgb_monitor = settings.monitor == SSSettings::MONITOR_RGB;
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
    computer->register_debug_display_handler("ss-z180", DH_SECOND_SIGHT_Z180,
                                             [st, computer]() { return secondsight_z180_debug(st, computer); });
}
