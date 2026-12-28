/*
 *   Options for Second Sight card: properties of its [[cards]] entry in the
 *   system config (SecondSightProperties in device_info.cpp). A new firmware,
 *   Lattice chip or INT0 pull-up applies at power-on or Restart, a new monitor
 *   at the next frame.
 */

#pragma once

#include "SlotData.hpp"
#include "display/CardMonitor.hpp"

struct computer_t;

struct SSSettings {
    // Values in the order of the property's list. CardMonitor::Type does the
    // same for the property "monitor".
    enum Firmware { FW_14, FW_15, FW_20 };

    int firmware = FW_14;
    bool lattice_v2 = false;
    bool int0_pullup = false;
    // Monitor connected to the card. Second Sight only senses whether it is an
    // AppleColor RGB, the IIgs monitor, or a VGA monitor.
    CardMonitor::Type monitor = CardMonitor::APPLECOLOR_RGB;

    // Read the options for the card in slot from the system config. Setters
    // also save the option there.
    SSSettings(computer_t *computer, SlotType_t slot);
    void set_firmware(int value);
    void set_lattice_v2(bool value);
    void set_int0_pullup(bool value);
    void set_monitor(CardMonitor::Type value);
    // EPROM image for the selected firmware.
    const char *rom_filename() const;
    // True if the card senses an AppleColor RGB monitor.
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
