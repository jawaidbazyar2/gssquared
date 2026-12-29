#include "util/MenuInterface.h"
#include "util/KeyboardEvents.hpp"
#include "util/Gs2Pack.hpp"
#include "gs2.hpp"
#include "NClock.hpp"
#include "videosystem.hpp"
#include "platform-specific/menu.h"
#include "debugger/debugwindow.hpp"
#include "computer.hpp"
#include "util/AudioSystem.hpp"
#include "util/mount.hpp"
#include "util/SystemSettings.hpp"
#include "util/applekeys.hpp"
#include "devices/game/gamecontroller.hpp"
#include "Module_ID.hpp"
#include "PlatformIDs.hpp"
#include "display/display.hpp"

static void pushMenuEvent(Sint32 code) {
	SDL_Event event = {};
	event.type = gs2_app_values.menu_event_type;
	event.user.code = code;
	SDL_PushEvent(&event);
}

void MenuInterface::machineReset()       { pushMenuEvent(MENU_MACHINE_RESET); }
void MenuInterface::machineRestart()     { pushMenuEvent(MENU_MACHINE_RESTART); }
void MenuInterface::machinePauseResume() { pushMenuEvent(MENU_MACHINE_PAUSE_RESUME); }
void MenuInterface::machineCaptureMouse(){ pushMenuEvent(MENU_MACHINE_CAPTURE_MOUSE); }
void MenuInterface::machineControlPanel(){ pushMenuEvent(MENU_MACHINE_CONTROL_PANEL); }

bool MenuInterface::canOpenControlPanel() const {
	return computer_ && computer_->module_store[MODULE_KEYGLOO];
}

void MenuInterface::setSpeed(int speed_id) {
	switch (speed_id) {
		case SPEED_1_0:  pushMenuEvent(MENU_SPEED_1_0); break;
		case SPEED_2_8:  pushMenuEvent(MENU_SPEED_2_8); break;
		case SPEED_7_1:  pushMenuEvent(MENU_SPEED_7_1); break;
		case SPEED_14_3: pushMenuEvent(MENU_SPEED_14_3); break;
	}
}

void MenuInterface::setMonitor(int monitor_id) {
	pushMenuEvent(monitor_id);
}

void MenuInterface::openDebugWindow() { pushMenuEvent(MENU_OPEN_DEBUG_WINDOW); }

void MenuInterface::diskToggle(storage_key_t key) {
	SDL_Event event = {};
	event.type = gs2_app_values.menu_event_type;
	event.user.code = MENU_DISK_TOGGLE;
	event.user.data1 = new storage_key_t(key);
	if (!SDL_PushEvent(&event)) {
		delete static_cast<storage_key_t *>(event.user.data1);
	}
}

void MenuInterface::openSystemConfig() { pushMenuEvent(MENU_OPEN_CONFIG); }

void MenuInterface::displayFullScreen() { pushMenuEvent(MENU_DISPLAY_FULLSCREEN); }
void MenuInterface::editCopyScreen()   { pushMenuEvent(MENU_EDIT_COPY_SCREEN); }
void MenuInterface::editPasteText()    { pushMenuEvent(MENU_EDIT_PASTE_TEXT); }
void MenuInterface::fileSaveScreenshot() { pushMenuEvent(MENU_FILE_SAVE_SCREENSHOT); }
void MenuInterface::fileSaveCollection() { pushMenuEvent(MENU_FILE_SAVE_COLLECTION); }

bool MenuInterface::canSaveCollection() const {
	const gs2pack::Session *session = gs2pack::active();
	return session != nullptr && !session->save_token.empty() && !session->save_url.empty();
}
void MenuInterface::toggleMountDrivers() { pushMenuEvent(MENU_FILE_MOUNT_DRIVERS); }
void MenuInterface::newDiskImage(int menu_code) { pushMenuEvent(menu_code); }

void MenuInterface::toggleSleepMode() {
	gs2_app_values.sleep_mode = !gs2_app_values.sleep_mode;
}

void MenuInterface::togglePauseWhenMinimized() {
	SystemSettings::instance().toggle_pause_when_minimized();
}

void MenuInterface::toggleCpuTrace() {
	const bool next = !getCpuTrace();
	SystemSettings::instance().set_cpu_trace(next);
	if (computer_ && computer_->cpu) {
		computer_->cpu->trace = next;
	}
}

void MenuInterface::toggleSaveTraceOnExit() {
	SystemSettings::instance().toggle_save_trace_on_exit();
}

void MenuInterface::toggleAudioDecorrelation() {
	if (computer_ && computer_->audio_system) computer_->audio_system->toggle_decorrelation();
}

void MenuInterface::setAyWaveform(int waveform) {
	if (!computer_ || !computer_->audio_system) return;
	if (waveform < 0 || waveform >= static_cast<int>(ay::Waveform::Count)) {
		waveform = static_cast<int>(ay::Waveform::Square);
	}
	computer_->audio_system->set_ay_waveform(static_cast<ay::Waveform>(waveform));
}

void MenuInterface::toggleRightMouseAccel() {
	gs2_app_values.right_mouse_accelerate = !gs2_app_values.right_mouse_accelerate;
}

void MenuInterface::toggleCrtShader() {
	if (computer_ && computer_->video_system) computer_->video_system->toggle_crt_shader();
}

void MenuInterface::toggleMonoPersistence() {
	if (computer_ && computer_->video_system) {
		video_system_t *vs = computer_->video_system;
		vs->set_mono_persistence(!vs->mono_persistence_enabled);
	}
}

const std::vector<int>& MenuInterface::windowWidths() {
	static const std::vector<int> widths(std::begin(video_system_t::preset_widths),
	                                     std::end(video_system_t::preset_widths));
	return widths;
}

bool MenuInterface::canSetWindowWidth(int width) const {
	return computer_ && computer_->video_system && computer_->video_system->fits_window_width(width);
}

int MenuInterface::windowWidth() const {
	int width = 0;
	if (computer_ && computer_->video_system)
		SDL_GetWindowSize(computer_->video_system->window, &width, nullptr);
	return width;
}

void MenuInterface::setWindowWidth(int width) {
	if (computer_ && computer_->video_system) computer_->video_system->set_window_width(width);
}

void MenuInterface::setScaling(bool sharp) {
	if (computer_ && computer_->video_system)
		computer_->video_system->set_display_pixel_mode(sharp ? DM_PIXEL_SQUARE : DM_PIXEL_FUZZ);
}

void MenuInterface::setMonitorControls(const MonitorControls &c) {
	SystemSettings::instance().set_monitor_controls(c);
	if (computer_ && computer_->cached_display_state) {
		display_apply_monitor_controls(
			static_cast<display_state_t *>(computer_->cached_display_state), c);
	}
}

MonitorControls MenuInterface::getMonitorControls() const {
	return SystemSettings::instance().monitor_controls();
}

void MenuInterface::persistMonitorControls() {
	SystemSettings::instance().save();
}

void MenuInterface::toggleAdjustPicture() {
	pushMenuEvent(MENU_DISPLAY_ADJUST_PICTURE);
}

void MenuInterface::toggleHudStats() {
	SystemSettings::instance().toggle_hud_stats();
}

void MenuInterface::toggleHudDrives() {
	SystemSettings::instance().toggle_hud_drives();
}

void MenuInterface::toggleDisconnectedWhenNoGamepad() {
	SystemSettings::instance().toggle_disconnected_when_no_gamepad();
}

void MenuInterface::toggleSsTextMode() {
	SystemSettings::instance().toggle_ss_text_mode();
}

void MenuInterface::setCardMonitorSeparate(bool separate) {
	SystemSettings::instance().set_card_monitor_separate(separate);
}

int MenuInterface::getCurrentSpeed() {
	if (!computer_ || !computer_->clock) return -1;
	return (int)computer_->clock->get_clock_mode();
}

int MenuInterface::getCurrentMonitor() {
	if (!computer_) return -1;
	video_system_t *vs = computer_->video_system;
	if (!vs) return -1;

	if (vs->display_color_engine == DM_ENGINE_NTSC) return MONITOR_COMPOSITE;
	if (vs->display_color_engine == DM_ENGINE_RGB)  return MONITOR_GS_RGB;
	if (vs->display_color_engine == DM_ENGINE_GSCOMPOSITE) return MONITOR_GS_COMPOSITE;

	switch (vs->display_mono_color) {
		case DM_MONO_GREEN: return MONITOR_MONO_GREEN;
		case DM_MONO_AMBER: return MONITOR_MONO_AMBER;
		default:            return MONITOR_MONO_WHITE;
	}
}

bool MenuInterface::getSleepMode() {
	return gs2_app_values.sleep_mode;
}

bool MenuInterface::getPauseWhenMinimized() {
	return SystemSettings::instance().pause_when_minimized();
}

bool MenuInterface::getCpuTrace() {
	return (computer_ && computer_->cpu) ? computer_->cpu->trace
	                                     : SystemSettings::instance().cpu_trace();
}

bool MenuInterface::getSaveTraceOnExit() {
	return SystemSettings::instance().save_trace_on_exit();
}

bool MenuInterface::getAudioDecorrelation() {
	return computer_ && computer_->audio_system ? computer_->audio_system->get_decorrelation() : false;
}

int MenuInterface::getAyWaveform() {
	if (!computer_ || !computer_->audio_system) return static_cast<int>(ay::Waveform::Square);
	return static_cast<int>(computer_->audio_system->get_ay_waveform());
}

bool MenuInterface::getRightMouseAccel() {
	return gs2_app_values.right_mouse_accelerate;
}

bool MenuInterface::getCrtShader() {
	return computer_ && computer_->video_system ? computer_->video_system->get_crt_shader_enabled() : false;
}

bool MenuInterface::getCrtShaderAvailable() {
	return computer_ && computer_->video_system ? computer_->video_system->crt_shader_available() : false;
}

bool MenuInterface::getMonoPersistence() {
	return computer_ && computer_->video_system ? computer_->video_system->mono_persistence_enabled
	                                            : SystemSettings::instance().mono_persistence();
}

bool MenuInterface::getMonoPersistenceAvailable() {
	return computer_ && computer_->video_system ? computer_->video_system->mono_persistence_available() : false;
}

bool MenuInterface::getScalingSharp() {
	return computer_ && computer_->video_system ? computer_->video_system->display_pixel_mode == DM_PIXEL_SQUARE
	                                            : SystemSettings::instance().scaling_sharp();
}

bool MenuInterface::getHudStats() {
	return SystemSettings::instance().hud_stats();
}

bool MenuInterface::getHudDrives() {
	return SystemSettings::instance().hud_drives();
}

bool MenuInterface::getDisconnectedWhenNoGamepad() {
	return SystemSettings::instance().disconnected_when_no_gamepad();
}

bool MenuInterface::getSsTextMode() {
	return SystemSettings::instance().ss_text_mode();
}

bool MenuInterface::getCardMonitorSeparate() {
	return SystemSettings::instance().card_monitor_separate();
}

bool MenuInterface::isEmulationRunning() {
	return computer_ != nullptr;
}

bool MenuInterface::hasBazFast() {
	return computer_ && computer_->has_bazfast();
}

bool MenuInterface::hasSecondSight() {
	return computer_ && computer_->has_second_sight();
}

bool MenuInterface::hasCardOutput() {
	return computer_ && computer_->video_system
		&& computer_->video_system->has_card_output();
}

bool MenuInterface::getMountDrivers() {
	return computer_ && computer_->is_drivers_mounted();
}

bool MenuInterface::isPaused() {
	return computer_ && computer_->execution_mode == EXEC_PAUSED;
}

bool MenuInterface::isMouseCaptured() {
	return SDL_GetWindowRelativeMouseMode(computer_->video_system->window);
}

void MenuInterface::setControllerMode(int mode) {
	switch (mode) {
		case JOYSTICK_APPLE_GAMEPAD: pushMenuEvent(MENU_CONTROLLER_GAMEPAD); break;
		case JOYSTICK_APPLE_MOUSE:   pushMenuEvent(MENU_CONTROLLER_MOUSE);   break;
		case JOYSTICK_ATARI_DPAD:    pushMenuEvent(MENU_CONTROLLER_JOYPORT); break;
	}
}

int MenuInterface::getCurrentControllerMode() {
	if (!computer_) return JOYSTICK_APPLE_GAMEPAD;
	gamec_state_t *gc = (gamec_state_t *)computer_->get_module_state(MODULE_GAMECONTROLLER);
	if (!gc) return JOYSTICK_APPLE_GAMEPAD;
	return (int)get_joystick_mode(gc);
}

void MenuInterface::setJoyportSelect(int select) {
	switch (select) {
		case JOYPORT_SELECT_LEFT:   pushMenuEvent(MENU_CONTROLLER_JOYPORT_LEFT);   break;
		case JOYPORT_SELECT_CENTER: pushMenuEvent(MENU_CONTROLLER_JOYPORT_CENTER); break;
		case JOYPORT_SELECT_RIGHT:  pushMenuEvent(MENU_CONTROLLER_JOYPORT_RIGHT);  break;
	}
}

int MenuInterface::getJoyportSelect() {
	return (int)get_joyport_select();
}

bool MenuInterface::canShowKeyboardWindow() const {
	return keyboard_events::down && canOpenControlPanel();
}

bool MenuInterface::keyboardWindowOpen() const {
	return keyboard_events::source != 0;
}

void MenuInterface::toggleKeyboardWindow() {
	if (canShowKeyboardWindow()) pushMenuEvent(MENU_TOGGLE_OSK);
}

bool MenuInterface::canToggleDeleteAsBackspace() const {
	return computer_ && computer_->platform && platform_is_iie(computer_->platform->id);
}

void MenuInterface::toggleDeleteAsBackspace() {
	if (!canToggleDeleteAsBackspace()) return;
	SystemSettings::instance().toggle_delete_as_backspace();
}

bool MenuInterface::getDeleteAsBackspace() {
	return SystemSettings::instance().delete_as_backspace();
}

void MenuInterface::setAppleKeyLayout(int layout) {
	if (layout < 0 || layout > static_cast<int>(AppleKeyLayout::LeftOptionOpenApple)) {
		return;
	}
	SystemSettings::instance().set_apple_keys(
		apple_key_layout_id(static_cast<AppleKeyLayout>(layout)));
}

int MenuInterface::getAppleKeyLayout() {
	return static_cast<int>(current_apple_key_layout());
}

std::vector<MenuDriveInfo> MenuInterface::getDriveList() {
	std::vector<MenuDriveInfo> result;
	if (!computer_ || !computer_->mounts) return result;

	for (const drive_info_t &info : computer_->mounts->get_all_drives()) {
		MenuDriveInfo mdi;
		mdi.key               = info.key;
		mdi.is_mounted        = info.status.is_mounted;
		mdi.is_modified       = info.status.is_modified;
		mdi.is_write_protected = info.status.is_write_protected;
		mdi.filename          = info.status.filename;
		result.push_back(mdi);
	}
	return result;
}

static MenuInterface sInstance;

MenuInterface *getMenuInterface() {
	return &sInstance;
}
