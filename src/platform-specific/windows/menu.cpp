#ifdef _WIN32

// Suppress min/max macros and pull in only what we need from windows.h
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include "platform-specific/menu.h"
#include "util/CheckForUpdates.hpp"
#include "util/MenuInterface.h"

// ── Local command IDs (items not in MenuEventCode) ────────────────────────────
// Ranges already occupied: 1-4, 100-103, 200-204, 300-304, 400-401, 501, 600-6xx, 700-706
#define IDM_FILE_CLOSE       800
#define IDM_APP_QUIT         801
#define IDM_SETTINGS_SLEEP        802
#define IDM_SETTINGS_AUDIO_DECORR 803
#define IDM_SETTINGS_RMB_ACCEL    804
#define IDM_FILE_OPEN_CONFIG      805
#define IDM_SETTINGS_PAUSE_MINIMIZED 806
#define IDM_SETTINGS_CPU_TRACE       807
#define IDM_SETTINGS_SAVE_TRACE_EXIT 808
#define IDM_HELP_OPEN_DOCS        900
#define IDM_HELP_DONATE           901
#define IDM_HELP_CHECK_UPDATES    902
#define IDM_HELP_FIND_SOFTWARE    903
// ID of g_deviceChoices[0]; other device menu choices follow.
#define IDM_DEVICE_MENU_FIRST     1000

// DEPRECATED: see commented-out WM_ENTERMENULOOP/WM_EXITMENULOOP/WM_TIMER block below.
// #define MENU_TIMER_ID   1

// ── Module state ─────────────────────────────────────────────────────────────
static HWND  g_hwnd           = NULL;
static HMENU g_menuBar        = NULL;
static HMENU g_filePopup      = NULL;
static HMENU g_drivesMenu     = NULL;
static HMENU g_settingsPopup  = NULL;
static HMENU g_speedMenu      = NULL;
static HMENU g_controllerMenu = NULL;
static HMENU g_joyportSelectMenu = NULL;
static HMENU g_keyboardMenu = NULL;
static HMENU g_debugMenu     = NULL;
static HMENU g_mockingboardMenu = NULL;
static HMENU g_ayWaveformMenu = NULL;
static HMENU g_monitorMenu    = NULL;
static HMENU g_hudMenu        = NULL;
static HMENU g_scalingMenu    = NULL;
static HMENU g_cardMonitorMenu = NULL;
static HMENU g_displayPopup   = NULL;
static HMENU g_helpPopup      = NULL;
static std::vector<storage_key_t> g_driveKeys;
// Item counts of the Settings and Display popups without device menus.
static int g_settingsOwnItems = 0;
static int g_displayOwnItems  = 0;
static std::vector<const device_menu_entry_t *> g_deviceChoices;
// Submenus in device menus. appendDeviceMenuEntries() sets the state of their
// items, so updatePopupState() must not change it.
static std::vector<HMENU> g_deviceSubmenus;

// DEPRECATED: only consumed by the commented-out timer block below.
static MenuIterateCallback g_iterateCallback = nullptr;
static void               *g_iterateAppState = nullptr;
// static UINT_PTR         g_menuTimerId     = 0;

// ── Helpers ───────────────────────────────────────────────────────────────────

static std::wstring toWide(const std::string &utf8)
{
    if (utf8.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring out(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &out[0], n);
    return out;
}

// ── Drive submenu (rebuilt dynamically on each open) ──────────────────────────

static void rebuildDrivesMenu()
{
    while (GetMenuItemCount(g_drivesMenu) > 0)
        DeleteMenu(g_drivesMenu, 0, MF_BYPOSITION);
    g_driveKeys.clear();

    auto drives = getMenuInterface()->getDriveList();
    if (drives.empty()) {
        AppendMenuW(g_drivesMenu, MF_STRING | MF_GRAYED, 0, L"(no drives)");
        return;
    }

    for (size_t i = 0; i < drives.size(); ++i) {
        const MenuDriveInfo &info = drives[i];
        g_driveKeys.push_back(info.key);

        std::string label = "S" + std::to_string(info.key.slot)
                          + "D" + std::to_string(info.key.drive + 1);
        if (info.is_mounted && !info.filename.empty()) {
            std::string fname = info.filename;
            size_t pos = fname.find_last_of("/\\");
            if (pos != std::string::npos) fname = fname.substr(pos + 1);
            label += ": " + fname;
            if (info.is_modified)        label += " *";
            if (info.is_write_protected) label += " [WP]";
        } else {
            label += ": (empty)";
        }

        UINT cmdId = static_cast<UINT>(MENU_DISK_TOGGLE) + static_cast<UINT>(i);
        AppendMenuW(g_drivesMenu, MF_STRING, cmdId, toWide(label).c_str());
    }
}

// ── Device menus (rebuilt dynamically on each open) ───────────────────────────
// Menus added by devices with computer_t::register_device_menu(). They come
// after the popup's own items.

static void appendDeviceMenuEntries(HMENU menu, const std::vector<device_menu_entry_t> &entries)
{
    for (const device_menu_entry_t &entry : entries) {
        std::wstring label = toWide(entry.label);
        if (!entry.entries.empty()) {
            HMENU submenu = CreatePopupMenu();
            g_deviceSubmenus.push_back(submenu);
            appendDeviceMenuEntries(submenu, entry.entries);
            AppendMenuW(menu, MF_STRING | MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), label.c_str());
        } else if (entry.select) {
            UINT cmdId = IDM_DEVICE_MENU_FIRST + static_cast<UINT>(g_deviceChoices.size());
            g_deviceChoices.push_back(&entry);
            bool checked = entry.checked && entry.checked();
            AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : MF_UNCHECKED), cmdId, label.c_str());
        } else {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, label.c_str());
        }
    }
}

// own_items is the popup's item count without device menus. Only one popup is
// open at a time, so Settings and Display can share choice IDs.
static void rebuildDeviceMenus(HMENU popup, int own_items, device_menu_place place)
{
    while (GetMenuItemCount(popup) > own_items)
        DeleteMenu(popup, static_cast<UINT>(own_items), MF_BYPOSITION);
    g_deviceChoices.clear();
    g_deviceSubmenus.clear();

    const std::vector<device_menu_entry_t> &menus = getMenuInterface()->getDeviceMenus(place);
    if (menus.empty()) return;
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    appendDeviceMenuEntries(popup, menus);
}

// ── Checkmark / enable helpers ────────────────────────────────────────────────

static void setItemCheck(HMENU menu, int pos, bool checked)
{
    CheckMenuItem(menu, static_cast<UINT>(pos),
                  MF_BYPOSITION | (checked ? MF_CHECKED : MF_UNCHECKED));
}

static void setItemEnable(HMENU menu, int pos, bool enabled)
{
    EnableMenuItem(menu, static_cast<UINT>(pos),
                   MF_BYPOSITION | (enabled ? MF_ENABLED : MF_GRAYED));
}

static UINT getItemId(HMENU menu, int pos)
{
    MENUITEMINFOW mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask  = MIIM_ID;
    GetMenuItemInfoW(menu, static_cast<UINT>(pos), TRUE, &mii);
    return mii.wID;
}

// ── Dynamic state updates (called from WM_INITMENUPOPUP) ─────────────────────

static void updatePopupState(HMENU popup)
{
    MenuInterface *mi = getMenuInterface();
    bool running = mi->isEmulationRunning();

    // ── Drives ──────────────────────────────────────────────────────────────
    if (popup == g_drivesMenu) {
        rebuildDrivesMenu();
        if (!running) {
            int n = GetMenuItemCount(g_drivesMenu);
            for (int i = 0; i < n; ++i)
                setItemEnable(g_drivesMenu, i, false);
        }
        return;
    }

    // ── File ────────────────────────────────────────────────────────────────
    if (popup == g_filePopup) {
        // pos 0 = Launch Config, pos 1 = New Disk Image, pos 2 = sep, pos 3 = Drives,
        // pos 4 = Mount Drivers, pos 5 = sep, pos 6 = Save to Collection,
        // pos 7 = Save Screenshot, pos 8 = sep, pos 9 = Close Emulation, pos 10 = sep, pos 11 = Quit
        bool has_bazfast = mi->hasBazFast();
        bool drivers_on  = mi->getMountDrivers();
        setItemEnable(g_filePopup, 0, !running);                    // Launch Config
        setItemEnable(g_filePopup, 1, true);                        // New Disk Image
        setItemEnable(g_filePopup, 3, running);                     // Drives
        setItemEnable(g_filePopup, 4, running && has_bazfast);      // Mount Drivers
        setItemCheck(g_filePopup,  4, drivers_on);
        setItemEnable(g_filePopup, 6, running && mi->canSaveCollection()); // Save to Collection
        setItemEnable(g_filePopup, 7, running);                     // Save Screenshot
        setItemEnable(g_filePopup, 9, running);                     // Close Emulation
        setItemEnable(g_filePopup, 11, !running);                   // Quit (only when not running)
        return;
    }

    // ── Speed ────────────────────────────────────────────────────────────────
    if (popup == g_speedMenu) {
        int current = mi->getCurrentSpeed(); // 1..4 matching SPEED_1_0..SPEED_14_3
        // Items are in order: 1.0(id=100), 2.8(101), 7.1(102), 14.3(103)
        // tag = id - MENU_SPEED_1_0 + 1  →  1..4
        int n = GetMenuItemCount(g_speedMenu);
        for (int i = 0; i < n; ++i) {
            int tag = static_cast<int>(getItemId(g_speedMenu, i))
                    - static_cast<int>(MENU_SPEED_1_0) + 1;
            setItemCheck(g_speedMenu,  i, tag == current);
            setItemEnable(g_speedMenu, i, running);
        }
        return;
    }

    // ── Monitor ──────────────────────────────────────────────────────────────
    if (popup == g_monitorMenu) {
        int current = mi->getCurrentMonitor(); // MONITOR_COMPOSITE(200)..
        int n = GetMenuItemCount(g_monitorMenu);
        for (int i = 0; i < n; ++i) {
            int id = static_cast<int>(getItemId(g_monitorMenu, i));
            setItemCheck(g_monitorMenu,  i, id == current);
            setItemEnable(g_monitorMenu, i, running);
        }
        return;
    }

    // ── Game Controller ──────────────────────────────────────────────────────
    if (popup == g_controllerMenu) {
        int current = mi->getCurrentControllerMode(); // 0..2
        bool absentDisconnected = mi->getDisconnectedWhenNoGamepad();
        bool joyport_on = (current == 2);
        int n = GetMenuItemCount(g_controllerMenu);
        for (int i = 0; i < n; ++i) {
            MENUITEMINFOW mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU;
            GetMenuItemInfoW(g_controllerMenu, static_cast<UINT>(i), TRUE, &mii);
            if (mii.fType & MFT_SEPARATOR) {
                continue;
            }
            UINT id = mii.wID;
            if (mii.hSubMenu) {
                setItemEnable(g_controllerMenu, i, running && joyport_on);
            } else if (id == static_cast<UINT>(MENU_CONTROLLER_ABSENT_DISCONNECTED)) {
                setItemCheck(g_controllerMenu,  i, absentDisconnected);
                setItemEnable(g_controllerMenu, i, running);
            } else if (id == static_cast<UINT>(MENU_CONTROLLER_GAMEPAD)
                    || id == static_cast<UINT>(MENU_CONTROLLER_MOUSE)
                    || id == static_cast<UINT>(MENU_CONTROLLER_JOYPORT)) {
                int mode = static_cast<int>(id) - static_cast<int>(MENU_CONTROLLER_GAMEPAD);
                setItemCheck(g_controllerMenu,  i, mode == current);
                setItemEnable(g_controllerMenu, i, running);
            }
        }
        return;
    }

    if (popup == g_keyboardMenu) {
        int current = mi->getAppleKeyLayout();
        int n = GetMenuItemCount(g_keyboardMenu);
        for (int i = 0; i < n; ++i) {
            int id = static_cast<int>(getItemId(g_keyboardMenu, i));
            if (id == MENU_TOGGLE_OSK) {
                setItemCheck(g_keyboardMenu, i, mi->keyboardWindowOpen());
                setItemEnable(g_keyboardMenu, i, mi->canShowKeyboardWindow());
                continue;
            }
            if (id == MENU_DELETE_AS_BACKSPACE) {
                setItemCheck(g_keyboardMenu, i, mi->getDeleteAsBackspace());
                setItemEnable(g_keyboardMenu, i, mi->canToggleDeleteAsBackspace());
                continue;
            }
            if (id < MENU_APPLE_KEYS_COMMAND || id > MENU_APPLE_KEYS_LEFT_OPTION) continue;
            int layout = id - static_cast<int>(MENU_APPLE_KEYS_COMMAND);
            setItemCheck(g_keyboardMenu, i, layout == current);
            setItemEnable(g_keyboardMenu, i, true);
        }
        return;
    }

    if (popup == g_debugMenu) {
        int n = GetMenuItemCount(g_debugMenu);
        for (int i = 0; i < n; ++i) {
            UINT id = getItemId(g_debugMenu, i);
            if (id == IDM_SETTINGS_CPU_TRACE) {
                setItemCheck(g_debugMenu, i, mi->getCpuTrace());
                setItemEnable(g_debugMenu, i, true);
            } else if (id == IDM_SETTINGS_SAVE_TRACE_EXIT) {
                setItemCheck(g_debugMenu, i, mi->getSaveTraceOnExit());
                setItemEnable(g_debugMenu, i, true);
            }
        }
        return;
    }

    if (popup == g_mockingboardMenu) {
        bool decorr_on = mi->getAudioDecorrelation();
        int n = GetMenuItemCount(g_mockingboardMenu);
        for (int i = 0; i < n; ++i) {
            MENUITEMINFOW mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_ID | MIIM_SUBMENU;
            GetMenuItemInfoW(g_mockingboardMenu, static_cast<UINT>(i), TRUE, &mii);
            if (mii.hSubMenu) {
                setItemEnable(g_mockingboardMenu, i, running);
            } else if (mii.wID == IDM_SETTINGS_AUDIO_DECORR) {
                setItemCheck(g_mockingboardMenu,  i, decorr_on);
                setItemEnable(g_mockingboardMenu, i, running);
            }
        }
        return;
    }

    if (popup == g_ayWaveformMenu) {
        int current = mi->getAyWaveform();
        int n = GetMenuItemCount(g_ayWaveformMenu);
        for (int i = 0; i < n; ++i) {
            int id = static_cast<int>(getItemId(g_ayWaveformMenu, i));
            int wf = id - static_cast<int>(MENU_AY_WAVEFORM_SQUARE);
            setItemCheck(g_ayWaveformMenu, i, wf == current);
            setItemEnable(g_ayWaveformMenu, i, running);
        }
        return;
    }

    if (popup == g_joyportSelectMenu) {
        int current = mi->getJoyportSelect(); // 0=left, 1=center, 2=right
        bool joyport_on = (mi->getCurrentControllerMode() == 2);
        int n = GetMenuItemCount(g_joyportSelectMenu);
        for (int i = 0; i < n; ++i) {
            int id = static_cast<int>(getItemId(g_joyportSelectMenu, i));
            int select = id - static_cast<int>(MENU_CONTROLLER_JOYPORT_LEFT);
            setItemCheck(g_joyportSelectMenu,  i, select == current);
            setItemEnable(g_joyportSelectMenu, i, running && joyport_on);
        }
        return;
    }

    // ── Card Monitor ────────────────────────────────────────────────────────
    if (popup == g_cardMonitorMenu) {
        bool separate = mi->getCardMonitorSeparate();
        bool has_card = mi->hasCardOutput();
        int n = GetMenuItemCount(g_cardMonitorMenu);
        for (int i = 0; i < n; ++i) {
            UINT id = getItemId(g_cardMonitorMenu, i);
            setItemCheck(g_cardMonitorMenu, i,
                         (id == static_cast<UINT>(MENU_DISPLAY_CARD_MONITOR_SEPARATE)) == separate);
            setItemEnable(g_cardMonitorMenu, i, running && has_card);
        }
        return;
    }

    // ── Scaling ──────────────────────────────────────────────────────────────
    if (popup == g_scalingMenu) {
        bool sharp = mi->getScalingSharp();
        int n = GetMenuItemCount(g_scalingMenu);
        for (int i = 0; i < n; ++i) {
            UINT id = getItemId(g_scalingMenu, i);
            setItemCheck(g_scalingMenu, i,
                         (id == static_cast<UINT>(MENU_DISPLAY_SCALE_SHARP)) == sharp);
            setItemEnable(g_scalingMenu, i, running);
        }
        return;
    }

    // ── HUD ──────────────────────────────────────────────────────────────────
    if (popup == g_hudMenu) {
        bool stats_on  = mi->getHudStats();
        bool drives_on = mi->getHudDrives();
        int n = GetMenuItemCount(g_hudMenu);
        for (int i = 0; i < n; ++i) {
            UINT id = getItemId(g_hudMenu, i);
            if (id == static_cast<UINT>(MENU_HUD_STATS)) {
                setItemCheck(g_hudMenu,  i, stats_on);
                setItemEnable(g_hudMenu, i, running);
            } else if (id == static_cast<UINT>(MENU_HUD_DRIVES)) {
                setItemCheck(g_hudMenu,  i, drives_on);
                setItemEnable(g_hudMenu, i, running);
            }
        }
        return;
    }

    // ── Settings (top-level popup; contains Speed+Controller submenus + Sleep) ─
    if (popup == g_settingsPopup) {
        rebuildDeviceMenus(g_settingsPopup, g_settingsOwnItems, DEVICE_MENU_SETTINGS);
        bool sleeping   = mi->getSleepMode();
        bool rmb_accel  = mi->getRightMouseAccel();
        // Device menus follow; their state is already set.
        int n = g_settingsOwnItems;
        for (int i = 0; i < n; ++i) {
            UINT id = getItemId(g_settingsPopup, i);
            if (id == IDM_SETTINGS_SLEEP) {
                setItemCheck(g_settingsPopup,  i, sleeping);
                setItemEnable(g_settingsPopup, i, running);
            } else if (id == IDM_SETTINGS_PAUSE_MINIMIZED) {
                setItemCheck(g_settingsPopup, i, mi->getPauseWhenMinimized());
                setItemEnable(g_settingsPopup, i, true);
            } else if (id == IDM_SETTINGS_RMB_ACCEL) {
                setItemCheck(g_settingsPopup,  i, rmb_accel);
                setItemEnable(g_settingsPopup, i, running);
            } else {
                MENUITEMINFOW mii = {};
                mii.cbSize = sizeof(mii);
                mii.fMask  = MIIM_SUBMENU;
                GetMenuItemInfoW(g_settingsPopup, static_cast<UINT>(i), TRUE, &mii);
                // Keyboard and Debug are host preferences; Speed, Game Controller, and Mockingboard need a machine.
                bool enable = running || (mii.hSubMenu == g_keyboardMenu) || (mii.hSubMenu == g_debugMenu);
                setItemEnable(g_settingsPopup, i, enable);
            }
        }
        return;
    }

    // ── Display (top-level popup) ────────────────────────────────────────────
    if (popup == g_displayPopup) {
        rebuildDeviceMenus(g_displayPopup, g_displayOwnItems, DEVICE_MENU_DISPLAY);
        bool has_ss = mi->hasSecondSight();
        bool ss_text_on = mi->getSsTextMode();
        // Device menus follow; their state is already set.
        int n = g_displayOwnItems;
        for (int i = 0; i < n; ++i) {
            MENUITEMINFOW mii = {};
            mii.cbSize = sizeof(mii);
            mii.fMask  = MIIM_ID | MIIM_SUBMENU;
            GetMenuItemInfoW(g_displayPopup, static_cast<UINT>(i), TRUE, &mii);
            UINT id = mii.wID;
            if (mii.hSubMenu == g_cardMonitorMenu) {
                setItemEnable(g_displayPopup, i, running && mi->hasCardOutput());
            } else if (id == static_cast<UINT>(MENU_DISPLAY_SS_TEXT)) {
                setItemCheck(g_displayPopup, i, ss_text_on);
                setItemEnable(g_displayPopup, i, running && has_ss);
            } else if (id == static_cast<UINT>(MENU_DISPLAY_CRT_SHADER)) {
                setItemCheck(g_displayPopup, i, mi->getCrtShader());
                setItemEnable(g_displayPopup, i, running && mi->getCrtShaderAvailable());
            } else if (id == static_cast<UINT>(MENU_DISPLAY_PERSISTENCE)) {
                setItemCheck(g_displayPopup, i, mi->getMonoPersistence());
                setItemEnable(g_displayPopup, i, running && mi->getMonoPersistenceAvailable());
            } else if (id == static_cast<UINT>(MENU_DISPLAY_FULLSCREEN)
                       || id == static_cast<UINT>(MENU_DISPLAY_ADJUST_PICTURE)) {
                setItemEnable(g_displayPopup, i, running);
            } else {
                // Monitor / Scaling / HUD submenu parents
                setItemEnable(g_displayPopup, i, running);
            }
        }
        return;
    }

    // ── Help (always enabled regardless of emulation state) ──────────────────
    if (popup == g_helpPopup) {
        int n = GetMenuItemCount(g_helpPopup);
        for (int i = 0; i < n; ++i)
            setItemEnable(g_helpPopup, i, true);
        return;
    }

    // Device submenus already have their state. Code below would enable every
    // item, including plain text.
    if (std::find(g_deviceSubmenus.begin(), g_deviceSubmenus.end(), popup) != g_deviceSubmenus.end())
        return;

    // ── Generic fallback (Edit, Machine popups) ──────────────────────────────
    // Enable/disable every non-separator item based on running state.
    int n = GetMenuItemCount(popup);
    for (int i = 0; i < n; ++i) {
        MENUITEMINFOW mii = {};
        mii.cbSize = sizeof(mii);
        mii.fMask  = MIIM_FTYPE | MIIM_ID;
        GetMenuItemInfoW(popup, static_cast<UINT>(i), TRUE, &mii);
        if (mii.fType & MFT_SEPARATOR) continue;
        setItemEnable(popup, i, mii.wID == MENU_MACHINE_CONTROL_PANEL ? mi->canOpenControlPanel() : running);
    }
}

// SDL3's callback loop does not treat WM_QUIT as SDL_EVENT_QUIT, so File>Quit
// must request exit the same way Close Emulation / WM_CLOSE already do.
static void requestAppQuit()
{
    if (SDL_EventEnabled(SDL_EVENT_QUIT)) {
        SDL_Event ev = {};
        ev.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&ev);
    }
}

// ── WM_COMMAND dispatcher ─────────────────────────────────────────────────────

static void dispatchCommand(UINT id)
{
    MenuInterface *mi = getMenuInterface();

    if (id >= IDM_DEVICE_MENU_FIRST && id - IDM_DEVICE_MENU_FIRST < g_deviceChoices.size()) {
        g_deviceChoices[id - IDM_DEVICE_MENU_FIRST]->select();
        return;
    }

    switch (id) {
    // File
    case IDM_FILE_OPEN_CONFIG:
        mi->openSystemConfig();
        return;
    case IDM_FILE_CLOSE:
    case IDM_APP_QUIT:
        requestAppQuit();
        return;

    // Machine
    case MENU_MACHINE_RESET:         mi->machineReset();        return;
    case MENU_MACHINE_CONTROL_PANEL: mi->machineControlPanel(); return;
    case MENU_MACHINE_RESTART:       mi->machineRestart();      return;
    case MENU_MACHINE_PAUSE_RESUME:  mi->machinePauseResume();  return;
    case MENU_MACHINE_CAPTURE_MOUSE: mi->machineCaptureMouse(); return;

    // Speed
    case MENU_SPEED_1_0:  mi->setSpeed(SPEED_1_0);  return;
    case MENU_SPEED_2_8:  mi->setSpeed(SPEED_2_8);  return;
    case MENU_SPEED_7_1:  mi->setSpeed(SPEED_7_1);  return;
    case MENU_SPEED_14_3: mi->setSpeed(SPEED_14_3); return;

    // Monitor
    case MENU_MONITOR_COMPOSITE:  mi->setMonitor(MONITOR_COMPOSITE);  return;
    case MENU_MONITOR_GS_RGB:     mi->setMonitor(MONITOR_GS_RGB);     return;
    case MENU_MONITOR_GS_COMPOSITE: mi->setMonitor(MONITOR_GS_COMPOSITE); return;
    case MENU_MONITOR_MONO_GREEN: mi->setMonitor(MONITOR_MONO_GREEN); return;
    case MENU_MONITOR_MONO_AMBER: mi->setMonitor(MONITOR_MONO_AMBER); return;
    case MENU_MONITOR_MONO_WHITE: mi->setMonitor(MONITOR_MONO_WHITE); return;

    // Display
    case MENU_DISPLAY_FULLSCREEN: mi->displayFullScreen(); return;
    case MENU_DISPLAY_ADJUST_PICTURE: mi->toggleAdjustPicture(); return;
    case MENU_HUD_STATS:          mi->toggleHudStats();    return;
    case MENU_HUD_DRIVES:         mi->toggleHudDrives();   return;
    case MENU_DISPLAY_CARD_MONITOR_PRIMARY:  mi->setCardMonitorSeparate(false); return;
    case MENU_DISPLAY_CARD_MONITOR_SEPARATE: mi->setCardMonitorSeparate(true);  return;
    case MENU_DISPLAY_SS_TEXT:    mi->toggleSsTextMode();  return;
    case MENU_DISPLAY_CRT_SHADER: mi->toggleCrtShader();   return;
    case MENU_DISPLAY_PERSISTENCE:  mi->toggleMonoPersistence(); return;
    case MENU_DISPLAY_SCALE_SMOOTH: mi->setScaling(false);       return;
    case MENU_DISPLAY_SCALE_SHARP:  mi->setScaling(true);        return;

    // Edit / File
    case MENU_EDIT_COPY_SCREEN:      mi->editCopyScreen();      return;
    case MENU_EDIT_COPY_TEXT_SCREEN:      mi->editCopyTextScreen();      return;
    case MENU_EDIT_PASTE_TEXT:       mi->editPasteText();       return;
    case MENU_FILE_SAVE_SCREENSHOT:  mi->fileSaveScreenshot();  return;
    case MENU_FILE_SAVE_COLLECTION:  mi->fileSaveCollection();  return;
    case MENU_FILE_MOUNT_DRIVERS:    mi->toggleMountDrivers();  return;
    case MENU_FILE_NEW_DISK_525_UNFMT:
    case MENU_FILE_NEW_DISK_525_DOS33:
    case MENU_FILE_NEW_DISK_525_PRODOS:
    case MENU_FILE_NEW_DISK_35_PRODOS:
    case MENU_FILE_NEW_DISK_32M_HD:
    case MENU_FILE_NEW_DISK_32M_PRODOS:
        mi->newDiskImage(static_cast<int>(id));
        return;

    // Settings
    case IDM_SETTINGS_SLEEP:        mi->toggleSleepMode();         return;
    case IDM_SETTINGS_PAUSE_MINIMIZED: mi->togglePauseWhenMinimized(); return;
    case IDM_SETTINGS_CPU_TRACE:    mi->toggleCpuTrace();          return;
    case IDM_SETTINGS_SAVE_TRACE_EXIT: mi->toggleSaveTraceOnExit(); return;
    case IDM_SETTINGS_AUDIO_DECORR: mi->toggleAudioDecorrelation(); return;
    case IDM_SETTINGS_RMB_ACCEL:    mi->toggleRightMouseAccel();    return;

    // Help
    case IDM_HELP_CHECK_UPDATES:
        openCheckForUpdates();
        return;
    case IDM_HELP_OPEN_DOCS:
        SDL_OpenURL("https://jawaidbazyar2.github.io/gssquared/");
        return;
    case IDM_HELP_FIND_SOFTWARE:
        SDL_OpenURL("https://arqyv.net");
        return;
    case IDM_HELP_DONATE:
        SDL_OpenURL("https://gssquared.net/support");
        return;

    // Game Controller
    case MENU_CONTROLLER_GAMEPAD: mi->setControllerMode(0); return;
    case MENU_CONTROLLER_MOUSE:   mi->setControllerMode(1); return;
    case MENU_CONTROLLER_JOYPORT: mi->setControllerMode(2); return;
    case MENU_CONTROLLER_ABSENT_DISCONNECTED: mi->toggleDisconnectedWhenNoGamepad(); return;
    case MENU_CONTROLLER_JOYPORT_LEFT:   mi->setJoyportSelect(0); return;
    case MENU_CONTROLLER_JOYPORT_CENTER: mi->setJoyportSelect(1); return;
    case MENU_CONTROLLER_JOYPORT_RIGHT:  mi->setJoyportSelect(2); return;

    case MENU_TOGGLE_OSK:             mi->toggleKeyboardWindow(); return;
    case MENU_DELETE_AS_BACKSPACE:    mi->toggleDeleteAsBackspace(); return;
    case MENU_APPLE_KEYS_COMMAND:     mi->setAppleKeyLayout(0); return;
    case MENU_APPLE_KEYS_ALT:         mi->setAppleKeyLayout(1); return;
    case MENU_APPLE_KEYS_LEFT_OPTION: mi->setAppleKeyLayout(2); return;

    case MENU_AY_WAVEFORM_SQUARE:      mi->setAyWaveform(0); return;
    case MENU_AY_WAVEFORM_SOFT_SQUARE: mi->setAyWaveform(1); return;
    case MENU_AY_WAVEFORM_WARM_SINE:   mi->setAyWaveform(2); return;
    case MENU_AY_WAVEFORM_ORGAN:       mi->setAyWaveform(3); return;
    case MENU_AY_WAVEFORM_SAWTOOTH:    mi->setAyWaveform(4); return;

    default:
        // Drive toggle: IDs [MENU_DISK_TOGGLE, MENU_DISK_TOGGLE + N)
        if (id >= static_cast<UINT>(MENU_DISK_TOGGLE)) {
            size_t idx = static_cast<size_t>(id - MENU_DISK_TOGGLE);
            if (idx < g_driveKeys.size())
                mi->diskToggle(g_driveKeys[idx]);
        }
        return;
    }
}

// ── SDL Windows message hook ──────────────────────────────────────────────────

static bool SDLCALL windowsMessageHook(void * /*userdata*/, MSG *msg)
{
    if (!g_hwnd || msg->hwnd != g_hwnd)
        return true;

    switch (msg->message) {
    case WM_COMMAND:
        // HIWORD == 0: menu command; HIWORD == 1: accelerator
        if (HIWORD(msg->wParam) == 0 || HIWORD(msg->wParam) == 1)
            dispatchCommand(LOWORD(msg->wParam));
        break;

    case WM_INITMENUPOPUP:
        updatePopupState(reinterpret_cast<HMENU>(msg->wParam));
        break;

    // DEPRECATED: SDL3 already handles modal-loop keep-alive on Windows.
    // WIN_WindowProc intercepts WM_ENTERMENULOOP itself, installs a timer keyed
    // to SDL_IterateMainCallbacks, and calls SDL_OnWindowLiveResizeUpdate on
    // every tick — exactly what this code was trying to do.  Left here for
    // reference until confirmed safe to delete.
    //
    // case WM_ENTERMENULOOP:
    //     if (g_iterateCallback && g_menuTimerId == 0)
    //         g_menuTimerId = SetTimer(g_hwnd, MENU_TIMER_ID, 16, NULL);
    //     break;
    //
    // case WM_EXITMENULOOP:
    //     if (g_menuTimerId != 0) {
    //         KillTimer(g_hwnd, MENU_TIMER_ID);
    //         g_menuTimerId = 0;
    //     }
    //     break;
    //
    // case WM_TIMER:
    //     if (msg->wParam == MENU_TIMER_ID && g_iterateCallback)
    //         g_iterateCallback(g_iterateAppState);
    //     break;

    default:
        break;
    }

    return true; // always let SDL continue processing
}

// ── Menu bar construction ─────────────────────────────────────────────────────

static void setupMenus()
{
    g_menuBar = CreateMenu();

    // ── File ────────────────────────────────────────────────────────────────
    g_filePopup  = CreatePopupMenu();
    g_drivesMenu = CreatePopupMenu();
    HMENU newDiskMenu = CreatePopupMenu();
    AppendMenuW(newDiskMenu, MF_STRING, MENU_FILE_NEW_DISK_525_UNFMT, L"5.25 Unformatted");
    AppendMenuW(newDiskMenu, MF_STRING, MENU_FILE_NEW_DISK_525_DOS33, L"5.25 Formatted DOS 3.3");
    AppendMenuW(newDiskMenu, MF_STRING, MENU_FILE_NEW_DISK_525_PRODOS, L"5.25 Formatted ProDOS");
    AppendMenuW(newDiskMenu, MF_STRING, MENU_FILE_NEW_DISK_35_PRODOS, L"3.5 Formatted ProDOS");
    AppendMenuW(newDiskMenu, MF_STRING, MENU_FILE_NEW_DISK_32M_HD, L"32M HD Unformatted");
    AppendMenuW(newDiskMenu, MF_STRING, MENU_FILE_NEW_DISK_32M_PRODOS, L"32M HD Formatted ProDOS");
    // pos 0
    AppendMenuW(g_filePopup, MF_STRING, IDM_FILE_OPEN_CONFIG, L"Launch Config...");
    // pos 1
    AppendMenuW(g_filePopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(newDiskMenu), L"New Disk Image");
    // pos 2
    AppendMenuW(g_filePopup, MF_SEPARATOR, 0, nullptr);
    // pos 3
    AppendMenuW(g_filePopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_drivesMenu), L"Drives");
    // pos 4
    AppendMenuW(g_filePopup, MF_STRING, MENU_FILE_MOUNT_DRIVERS, L"Mount Drivers");
    // pos 5
    AppendMenuW(g_filePopup, MF_SEPARATOR, 0, nullptr);
    // pos 6
    AppendMenuW(g_filePopup, MF_STRING, MENU_FILE_SAVE_COLLECTION, L"Save to Collection");
    // pos 7
    AppendMenuW(g_filePopup, MF_STRING, MENU_FILE_SAVE_SCREENSHOT, L"Save Screenshot");
    // pos 8
    AppendMenuW(g_filePopup, MF_SEPARATOR, 0, nullptr);
    // pos 9
    AppendMenuW(g_filePopup, MF_STRING, IDM_FILE_CLOSE, L"Close Emulation");
    // pos 10
    AppendMenuW(g_filePopup, MF_SEPARATOR, 0, nullptr);
    // pos 11
    AppendMenuW(g_filePopup, MF_STRING, IDM_APP_QUIT, L"Quit");
    AppendMenuW(g_menuBar, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_filePopup), L"File");

    // ── Edit ────────────────────────────────────────────────────────────────
    HMENU editPopup = CreatePopupMenu();
    AppendMenuW(editPopup, MF_STRING, MENU_EDIT_COPY_SCREEN, L"Copy Screen");
    AppendMenuW(editPopup, MF_STRING, MENU_EDIT_COPY_TEXT_SCREEN, L"Copy Text Screen");
    AppendMenuW(editPopup, MF_STRING, MENU_EDIT_PASTE_TEXT,  L"Paste Text");
    AppendMenuW(g_menuBar, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(editPopup), L"Edit");

    // ── Machine ─────────────────────────────────────────────────────────────
    HMENU machinePopup = CreatePopupMenu();
    AppendMenuW(machinePopup, MF_STRING, MENU_MACHINE_RESET,         L"Reset");
    AppendMenuW(machinePopup, MF_STRING, MENU_MACHINE_RESTART,       L"Restart");
    AppendMenuW(machinePopup, MF_STRING, MENU_MACHINE_PAUSE_RESUME,  L"Pause / Resume");
    AppendMenuW(machinePopup, MF_STRING, MENU_MACHINE_CONTROL_PANEL, L"Control Panel (Ctrl-Open Apple-Esc)");
    AppendMenuW(machinePopup, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(machinePopup, MF_STRING, MENU_MACHINE_CAPTURE_MOUSE, L"Capture Mouse");
    AppendMenuW(g_menuBar, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(machinePopup), L"Machine");

    // ── Settings ────────────────────────────────────────────────────────────
    g_settingsPopup  = CreatePopupMenu();
    g_speedMenu      = CreatePopupMenu();
    g_controllerMenu = CreatePopupMenu();
    g_joyportSelectMenu = CreatePopupMenu();

    AppendMenuW(g_speedMenu, MF_STRING, MENU_SPEED_1_0,  L"1.0 MHz");
    AppendMenuW(g_speedMenu, MF_STRING, MENU_SPEED_2_8,  L"2.8 MHz");
    AppendMenuW(g_speedMenu, MF_STRING, MENU_SPEED_7_1,  L"7.1 MHz");
    AppendMenuW(g_speedMenu, MF_STRING, MENU_SPEED_14_3, L"14.3 MHz");
    AppendMenuW(g_settingsPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_speedMenu), L"Speed");

    AppendMenuW(g_controllerMenu, MF_STRING, MENU_CONTROLLER_GAMEPAD, L"Joystick - Gamepad");
    AppendMenuW(g_controllerMenu, MF_STRING, MENU_CONTROLLER_MOUSE,   L"Joystick - Mouse");
    AppendMenuW(g_controllerMenu, MF_STRING, MENU_CONTROLLER_JOYPORT, L"Sirius / Atari Joyport");
    AppendMenuW(g_controllerMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g_joyportSelectMenu, MF_STRING, MENU_CONTROLLER_JOYPORT_LEFT,   L"Left");
    AppendMenuW(g_joyportSelectMenu, MF_STRING, MENU_CONTROLLER_JOYPORT_CENTER, L"Center");
    AppendMenuW(g_joyportSelectMenu, MF_STRING, MENU_CONTROLLER_JOYPORT_RIGHT,  L"Right");
    AppendMenuW(g_controllerMenu, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_joyportSelectMenu), L"Joyport Controller Select");
    AppendMenuW(g_controllerMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g_controllerMenu, MF_STRING, MENU_CONTROLLER_ABSENT_DISCONNECTED,
                L"Disconnected When No Gamepad");
    AppendMenuW(g_settingsPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_controllerMenu), L"Game Controller");

    g_mockingboardMenu = CreatePopupMenu();
    AppendMenuW(g_mockingboardMenu, MF_STRING, IDM_SETTINGS_AUDIO_DECORR, L"Mono Helper");

    g_ayWaveformMenu = CreatePopupMenu();
    AppendMenuW(g_ayWaveformMenu, MF_STRING, MENU_AY_WAVEFORM_SQUARE,      L"Square");
    AppendMenuW(g_ayWaveformMenu, MF_STRING, MENU_AY_WAVEFORM_SOFT_SQUARE, L"Soft Square");
    AppendMenuW(g_ayWaveformMenu, MF_STRING, MENU_AY_WAVEFORM_WARM_SINE,   L"Warm Sine");
    AppendMenuW(g_ayWaveformMenu, MF_STRING, MENU_AY_WAVEFORM_ORGAN,       L"Organ");
    AppendMenuW(g_ayWaveformMenu, MF_STRING, MENU_AY_WAVEFORM_SAWTOOTH,    L"Sawtooth");
    AppendMenuW(g_mockingboardMenu, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_ayWaveformMenu), L"Timbre");

    AppendMenuW(g_settingsPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_mockingboardMenu), L"Mockingboard");

    g_keyboardMenu = CreatePopupMenu();
    AppendMenuW(g_keyboardMenu, MF_STRING, MENU_APPLE_KEYS_COMMAND,     L"Command = Open Apple");
    AppendMenuW(g_keyboardMenu, MF_STRING, MENU_APPLE_KEYS_ALT,         L"Alt = Open Apple");
    AppendMenuW(g_keyboardMenu, MF_STRING, MENU_APPLE_KEYS_LEFT_OPTION, L"Left Option = Open Apple");
    AppendMenuW(g_keyboardMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(g_keyboardMenu, MF_STRING, MENU_DELETE_AS_BACKSPACE, L"Delete as Backspace");
    AppendMenuW(g_keyboardMenu, MF_STRING, MENU_TOGGLE_OSK, L"Show IIgs Keyboard");
    AppendMenuW(g_settingsPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_keyboardMenu), L"Keyboard");

    g_debugMenu = CreatePopupMenu();
    AppendMenuW(g_debugMenu, MF_STRING, IDM_SETTINGS_CPU_TRACE,       L"CPU Trace");
    AppendMenuW(g_debugMenu, MF_STRING, IDM_SETTINGS_SAVE_TRACE_EXIT, L"Write Trace File on Exit");
    AppendMenuW(g_settingsPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_debugMenu), L"Debug");

    AppendMenuW(g_settingsPopup, MF_STRING, IDM_SETTINGS_SLEEP,        L"Sleep / Busy Wait");
    AppendMenuW(g_settingsPopup, MF_STRING, IDM_SETTINGS_PAUSE_MINIMIZED, L"Pause when Minimized");
    AppendMenuW(g_settingsPopup, MF_STRING, IDM_SETTINGS_RMB_ACCEL,    L"Right Mouse Button Accelerate");

    AppendMenuW(g_menuBar, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_settingsPopup), L"Settings");

    // ── Display ─────────────────────────────────────────────────────────────
    g_displayPopup = CreatePopupMenu();
    g_monitorMenu  = CreatePopupMenu();
    g_hudMenu      = CreatePopupMenu();
    g_scalingMenu  = CreatePopupMenu();

    AppendMenuW(g_monitorMenu, MF_STRING, MENU_MONITOR_COMPOSITE,  L"Composite");
    AppendMenuW(g_monitorMenu, MF_STRING, MENU_MONITOR_GS_RGB,     L"GS RGB");
    AppendMenuW(g_monitorMenu, MF_STRING, MENU_MONITOR_GS_COMPOSITE, L"GS Composite");
    AppendMenuW(g_monitorMenu, MF_STRING, MENU_MONITOR_MONO_GREEN, L"Monochrome - Green");
    AppendMenuW(g_monitorMenu, MF_STRING, MENU_MONITOR_MONO_AMBER, L"Monochrome - Amber");
    AppendMenuW(g_monitorMenu, MF_STRING, MENU_MONITOR_MONO_WHITE, L"Monochrome - White");
    AppendMenuW(g_displayPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_monitorMenu), L"Monitor");

    AppendMenuW(g_scalingMenu, MF_STRING, MENU_DISPLAY_SCALE_SMOOTH, L"Smooth\tF5");
    AppendMenuW(g_scalingMenu, MF_STRING, MENU_DISPLAY_SCALE_SHARP,  L"Sharp\tF5");
    AppendMenuW(g_displayPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_scalingMenu), L"Scaling");

    AppendMenuW(g_hudMenu, MF_STRING, MENU_HUD_STATS,  L"Stats");
    AppendMenuW(g_hudMenu, MF_STRING, MENU_HUD_DRIVES, L"Drives");
    AppendMenuW(g_displayPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_hudMenu), L"HUD");

    AppendMenuW(g_displayPopup, MF_STRING, MENU_DISPLAY_FULLSCREEN, L"Full Screen");
    AppendMenuW(g_displayPopup, MF_STRING, MENU_DISPLAY_ADJUST_PICTURE, L"Adjust Picture...");
    g_cardMonitorMenu = CreatePopupMenu();
    AppendMenuW(g_cardMonitorMenu, MF_STRING, MENU_DISPLAY_CARD_MONITOR_PRIMARY,  L"Primary");
    AppendMenuW(g_cardMonitorMenu, MF_STRING, MENU_DISPLAY_CARD_MONITOR_SEPARATE, L"Separate");
    AppendMenuW(g_displayPopup, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_cardMonitorMenu), L"Card Monitor");
    AppendMenuW(g_displayPopup, MF_STRING, MENU_DISPLAY_SS_TEXT, L"Second Sight Text");
    AppendMenuW(g_displayPopup, MF_STRING, MENU_DISPLAY_CRT_SHADER, L"Shadow Mask");
    AppendMenuW(g_displayPopup, MF_STRING, MENU_DISPLAY_PERSISTENCE, L"Phosphor Persistence");
    AppendMenuW(g_menuBar, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_displayPopup), L"Display");

    // ── Docs ─────────────────────────────────────────────────────────────────
    g_helpPopup = CreatePopupMenu();
    AppendMenuW(g_helpPopup, MF_STRING, IDM_HELP_CHECK_UPDATES, L"Check For Updates");
    AppendMenuW(g_helpPopup, MF_STRING, IDM_HELP_OPEN_DOCS, L"Online Documentation");
    AppendMenuW(g_helpPopup, MF_STRING, IDM_HELP_FIND_SOFTWARE, L"Find Apple II Software");
    AppendMenuW(g_helpPopup, MF_STRING, IDM_HELP_DONATE, L"Donate");
    AppendMenuW(g_menuBar, MF_STRING | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_helpPopup), L"Docs");

    g_settingsOwnItems = GetMenuItemCount(g_settingsPopup);
    g_displayOwnItems  = GetMenuItemCount(g_displayPopup);

    SetMenu(g_hwnd, g_menuBar);
}

// ── Public API ────────────────────────────────────────────────────────────────

void initMenu(SDL_Window *window)
{
    HWND newHwnd = (HWND)SDL_GetPointerProperty(
        SDL_GetWindowProperties(window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER,
        NULL);

    if (!newHwnd)
        return;

    if (newHwnd == g_hwnd)
        return; // same window, menu already attached

    // New window (e.g. second VM after closing the first).
    // The old window's destruction already freed its attached menu via
    // DestroyWindow → DestroyMenu, so just null out the stale handles.
    g_hwnd           = newHwnd;
    g_menuBar        = NULL;
    g_filePopup      = NULL;
    g_drivesMenu     = NULL;
    g_settingsPopup  = NULL;
    g_speedMenu      = NULL;
    g_controllerMenu = NULL;
    g_keyboardMenu  = NULL;
    g_debugMenu      = NULL;
    g_monitorMenu    = NULL;
    g_helpPopup      = NULL;
    g_driveKeys.clear();

    setupMenus();

    // Register the hook once; subsequent calls are harmless — SDL keeps
    // only the most-recently-set hook, which stays the same function.
    SDL_SetWindowsMessageHook(windowsMessageHook, nullptr);
}

void setMenuTrackingCallback(MenuIterateCallback callback, void *appstate)
{
    g_iterateCallback = callback;
    g_iterateAppState = appstate;
}

#endif // _WIN32
