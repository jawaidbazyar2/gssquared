/*
 *   The Second Sight card's preferences. The application keeps them in its
 *   device settings (SystemSettings::device_setting) under the device name
 *   "second_sight". Firmware, Lattice chip and INT0 pull-up are choices of
 *   hardware: the card takes them at power-on or Restart. The monitor applies
 *   at once.
 */

#pragma once

#include "display/CardMonitor.hpp"

struct SSSettings {
    enum Firmware { FW_14, FW_15, FW_20, FW_COUNT };

    int firmware = FW_14;
    bool lattice_v2 = false;
    bool int0_pullup = false;
    // The monitor on the card's output. The firmware senses VGA or RGB.
    // AppleColor RGB is the IIgs's own monitor.
    CardMonitor::Type monitor = CardMonitor::APPLECOLOR_RGB;

    // Read the stored preferences. A missing or unknown value keeps its default.
    void load();
    void set_firmware(int value);
    void set_lattice_v2(bool value);
    void set_int0_pullup(bool value);
    void set_monitor(CardMonitor::Type value);
    // The EPROM image of the selected firmware.
    const char *rom_filename() const;
};
