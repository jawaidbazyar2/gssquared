#pragma once

#include <string>
#include <vector>
#include "util/StorageDevice.hpp"
#include "util/MonitorControls.hpp"
#include "util/DeviceMenu.hpp"

struct MenuDriveInfo {
    storage_key_t key;
    bool          is_mounted;
    bool          is_modified;
    bool          is_write_protected;
    std::string   filename;
};

enum MenuSpeedID {
	SPEED_FREE_RUN = 0,
	SPEED_1_0  = 1,
	SPEED_2_8  = 2,
	SPEED_7_1  = 3,
	SPEED_14_3 = 4,
};

enum MenuMonitorID {
	MONITOR_COMPOSITE  = 200,
	MONITOR_GS_RGB     = 201,
	MONITOR_MONO_GREEN = 202,
	MONITOR_MONO_AMBER = 203,
	MONITOR_MONO_WHITE = 204,
	MONITOR_GS_COMPOSITE = 205,
};

struct computer_t;

class MenuInterface {
	computer_t *computer_ = nullptr;
public:
	void setComputer(computer_t *computer) { computer_ = computer; }

	void machineReset();
	void machineRestart();
	void machinePauseResume();
	void machineControlPanel();
	bool canOpenControlPanel() const;
	void machineCaptureMouse();
	void setSpeed(int speed_id);
	void setMonitor(int monitor_id);
	void toggleSleepMode();
	void togglePauseWhenMinimized();
	void toggleCpuTrace();
	void toggleSaveTraceOnExit();
	void toggleAudioDecorrelation();
	void setAyWaveform(int waveform);
	void toggleRightMouseAccel();
	void toggleCrtShader();
	void toggleMonoPersistence();
	void setScaling(bool sharp);
	void setMonitorControls(const MonitorControls &c);
	MonitorControls getMonitorControls() const;
	void persistMonitorControls();
	void toggleAdjustPicture();
	void toggleHudStats();
	void toggleHudDrives();
	void toggleDisconnectedWhenNoGamepad();
	void toggleSsTextMode();
	void setCardMonitorView(int view);
	void displayFullScreen();
	void editCopyScreen();
	void editCopyTextScreen();
	void editPasteText();
	void fileSaveScreenshot();
	void fileSaveCollection();
	bool canSaveCollection() const;
	void toggleMountDrivers();
	void newDiskImage(int menu_code);
	void openDebugWindow();
	void diskToggle(storage_key_t key);
	void openSystemConfig();

	void setControllerMode(int mode);
	void setJoyportSelect(int select);
	void setAppleKeyLayout(int layout);
	void toggleDeleteAsBackspace();
	void toggleKeyboardWindow();
	bool canShowKeyboardWindow() const;
	bool keyboardWindowOpen() const;

	int  getCurrentSpeed();
	int  getCurrentMonitor();
	bool getSleepMode();
	bool getPauseWhenMinimized();
	bool getCpuTrace();
	bool getSaveTraceOnExit();
	bool getAudioDecorrelation();
	int  getAyWaveform();
	bool getRightMouseAccel();
	bool getCrtShader();
	bool getCrtShaderAvailable();
	bool getMonoPersistence();
	bool getMonoPersistenceAvailable();
	bool getScalingSharp();
	bool getHudStats();
	bool getHudDrives();
	bool getDisconnectedWhenNoGamepad();
	bool getSsTextMode();
	std::vector<std::string> getCardMonitorViews();
	int  getCardMonitorView();
	bool isEmulationRunning();
	bool isPaused();
	bool isMouseCaptured();
	bool hasBazFast();
	bool hasSecondSight();
	bool hasCardOutput();
	bool getMountDrivers();
	int  getCurrentControllerMode();
	int  getJoyportSelect();
	int  getAppleKeyLayout();
	bool canToggleDeleteAsBackspace() const;
	bool getDeleteAsBackspace();
	std::vector<MenuDriveInfo> getDriveList();
	// Menus that devices added to this application menu. Empty if no machine is
	// running.
	const std::vector<device_menu_entry_t> &getDeviceMenus(device_menu_place place);
};

MenuInterface *getMenuInterface();
