#pragma once

#include <functional>
#include <string>
#include <vector>

// Application menu that shows a device menu.
enum device_menu_place {
    DEVICE_MENU_SETTINGS,
    DEVICE_MENU_DISPLAY,
    NUM_DEVICE_MENU_PLACES
};

// Entry in a device menu (computer_t::register_device_menu).
// - With entries: a submenu.
// - With select: a choice. select runs on the main thread. checked is optional
//   and returns whether to show a checkmark.
// - With neither: text that can't be selected.
struct device_menu_entry_t {
    std::string label;
    std::function<void()> select;
    std::function<bool()> checked;
    std::vector<device_menu_entry_t> entries;
};
