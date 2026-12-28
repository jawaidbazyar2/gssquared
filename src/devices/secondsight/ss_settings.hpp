/*
 *   The Second Sight card's options: properties of its [[cards]] entry in the
 *   system config (SecondSightProperties in device_info.cpp). Firmware, Lattice
 *   chip and INT0 pull-up are choices of hardware: the card takes them at
 *   power-on or Restart. The monitor applies at once.
 */

#pragma once

#include "SlotData.hpp"
#include "display/CardMonitor.hpp"

struct computer_t;

struct SSSettings {
    // In the order of the property's values, as CardMonitor::Type is for the monitor.
    enum Firmware { FW_14, FW_15, FW_20 };

    int firmware = FW_14;
    bool lattice_v2 = false;
    bool int0_pullup = false;
    // The monitor on the card's output. The firmware senses VGA or RGB.
    // AppleColor RGB is the IIgs's own monitor.
    CardMonitor::Type monitor = CardMonitor::APPLECOLOR_RGB;

    // Read the options of the card in slot. The setters save them there.
    SSSettings(computer_t *computer, SlotType_t slot);
    void set_firmware(int value);
    void set_lattice_v2(bool value);
    void set_int0_pullup(bool value);
    void set_monitor(CardMonitor::Type value);
    // The EPROM image of the selected firmware.
    const char *rom_filename() const;
    // What the card senses of the monitor's cable.
    bool rgb_monitor() const { return monitor == CardMonitor::APPLECOLOR_RGB; }
    bool same_hardware(const SSSettings &other) const {
        return firmware == other.firmware && lattice_v2 == other.lattice_v2 && int0_pullup == other.int0_pullup;
    }

private:
    computer_t *computer;
    SlotType_t slot;

    int choice(const char *key) const;
    void store(const char *key, int value);
};
