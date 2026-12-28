#include "ss_settings.hpp"
#include "computer.hpp"
#include "device_info.hpp"

SSSettings::SSSettings(computer_t *computer, SlotType_t slot) : computer(computer), slot(slot) {
    firmware = choice("firmware");
    lattice_v2 = choice("lattice_chip");
    int0_pullup = choice("int0_pullup");
    monitor = CardMonitor::Type(choice("monitor"));
}

// The index of the property's value, or of its default when the entry does not
// have the property.
int SSSettings::choice(const char *key) const {
    const auto &properties = computer->get_system()->card_properties[slot];
    const auto found = properties.find(key);
    return found == properties.end() ? 0 : get_card_property(DEVICE_ID_SECOND_SIGHT_Z180, key)->index_of(found->second);
}

void SSSettings::store(const char *key, int value) {
    computer->persist_card_property(slot, key, get_card_property(DEVICE_ID_SECOND_SIGHT_Z180, key)->values[value]);
}

void SSSettings::set_firmware(int value) {
    firmware = value;
    store("firmware", value);
}

void SSSettings::set_lattice_v2(bool value) {
    lattice_v2 = value;
    store("lattice_chip", value);
}

void SSSettings::set_int0_pullup(bool value) {
    int0_pullup = value;
    store("int0_pullup", value);
}

void SSSettings::set_monitor(CardMonitor::Type value) {
    monitor = value;
    store("monitor", value);
}

const char *SSSettings::rom_filename() const {
    switch (firmware) {
    case FW_15: return "ROM_CBFC.bin";
    case FW_20: return "ROM_3277.bin";
    default: return "ROM_BEEF.bin";
    }
}
