#if defined(__APPLE__) && defined(__MACH__)

#include <Cocoa/Cocoa.h>
#include <Foundation/Foundation.h>
#include <SDL3/SDL.h>

#include "util/MenuInterface.h"
#include "util/CheckForUpdates.hpp"
#include "platform-specific/menu.h"
#include "gs2.hpp"

/* ========================================================================
   Menu Tracking and Resize Tracking Helpers
   
   When macOS enters a modal tracking loop (menu pulldown or window resize),
   the normal SDL event pump is blocked. These helpers fire an NSTimer at
   60 Hz that calls SDL_AppIterate directly, keeping emulation running.
   ======================================================================== */

static MenuIterateCallback s_iterateCallback = NULL;
static void *s_iterateAppState = NULL;
static NSTimer *s_menuTrackingTimer = nil;
static NSTimer *s_resizeTrackingTimer = nil;

@interface MenuTrackingHelper : NSObject
+ (void)menuDidBeginTracking:(NSNotification *)notification;
+ (void)menuDidEndTracking:(NSNotification *)notification;
+ (void)timerFired:(NSTimer *)timer;
@end

@implementation MenuTrackingHelper
+ (void)menuDidBeginTracking:(NSNotification *)notification {
	if (s_iterateCallback && !s_menuTrackingTimer) {
		gs2_app_values.modal_tracking = true;
		s_menuTrackingTimer = [NSTimer timerWithTimeInterval:1.0/59.9226
		                                             target:self
		                                           selector:@selector(timerFired:)
		                                           userInfo:nil
		                                            repeats:YES];
		[[NSRunLoop mainRunLoop] addTimer:s_menuTrackingTimer forMode:NSRunLoopCommonModes];
	}
}

+ (void)menuDidEndTracking:(NSNotification *)notification {
	[s_menuTrackingTimer invalidate];
	s_menuTrackingTimer = nil;
	gs2_app_values.modal_tracking = false;
}

+ (void)timerFired:(NSTimer *)timer {
	if (s_iterateCallback) {
		s_iterateCallback(s_iterateAppState);
	}
}
@end

@interface ResizeTrackingHelper : NSObject
+ (void)windowWillStartLiveResize:(NSNotification *)notification;
+ (void)windowDidEndLiveResize:(NSNotification *)notification;
+ (void)timerFired:(NSTimer *)timer;
@end

@implementation ResizeTrackingHelper
+ (void)windowWillStartLiveResize:(NSNotification *)notification {
	if (s_iterateCallback && !s_resizeTrackingTimer) {
		gs2_app_values.modal_tracking = true;
		s_resizeTrackingTimer = [NSTimer timerWithTimeInterval:1.0/59.9226
		                                               target:self
		                                             selector:@selector(timerFired:)
		                                             userInfo:nil
		                                              repeats:YES];
		[[NSRunLoop mainRunLoop] addTimer:s_resizeTrackingTimer forMode:NSRunLoopCommonModes];
	}
}

+ (void)windowDidEndLiveResize:(NSNotification *)notification {
	[s_resizeTrackingTimer invalidate];
	s_resizeTrackingTimer = nil;
	gs2_app_values.modal_tracking = false;
}

+ (void)timerFired:(NSTimer *)timer {
	if (s_iterateCallback) {
		s_iterateCallback(s_iterateAppState);
	}
}
@end

/*
This is where Claude fixed Claude's bad code:
Here's a summary of both changes:
The real bug — menu.mm replacing SDL's window delegate:
SDL3's internal SDL3Window class has a sendEvent: override that, after a window move completes (mouse-up), clears the isMoving flag by calling [delegate windowDidFinishMoving]. But it first checks [delegate isKindOfClass:[SDL3Cocoa_WindowListener class]]. Your MyDelegate wrapping the original delegate fails this isKindOfClass: check, so windowDidFinishMoving is never called after a window drag. The isMoving flag stays YES permanently.
This poisons both mouse grab mechanisms:
Cocoa_SetRelativeMouseMode(true) early-returns without calling CGAssociateMouseAndMouseCursorPosition(NO)
ShouldAdjustCoordinatesForGrab() returns false, so mouseConfinementRect is never set
The fix removes the delegate replacement entirely. The menu items are added to [NSApp mainMenu], which is application-level and doesn't need a window delegate. The fileClose: action now targets a standalone MenuActionHandler object instead. SDL's original delegate stays intact, preserving all of its internal window management state tracking.
The initMenu function signature is unchanged so no callers need updating. The window parameter is still accepted (for API stability) but is no longer used.
--
I don't know what all these words mean exactly. But I confirmed it does seem to be working correctly again.
*/

@interface MenuActionHandler : NSObject <NSMenuItemValidation>
- (void)fileClose:(id)sender;
- (void)fileOpenConfig:(id)sender;
- (void)newDiskImage:(id)sender;
- (void)fileSaveScreenshot:(id)sender;
- (void)fileSaveCollection:(id)sender;
- (void)toggleMountDrivers:(id)sender;
- (void)appQuit:(id)sender;
- (void)machineReset:(id)sender;
- (void)machineControlPanel:(id)sender;
- (void)machineRestart:(id)sender;
- (void)machinePauseResume:(id)sender;
- (void)machineCaptureMouse:(id)sender;
- (void)speed1_0:(id)sender;
- (void)speed2_8:(id)sender;
- (void)speed7_1:(id)sender;
- (void)speed14_3:(id)sender;
- (void)toggleSleepMode:(id)sender;
- (void)togglePauseWhenMinimized:(id)sender;
- (void)toggleCpuTrace:(id)sender;
- (void)toggleSaveTraceOnExit:(id)sender;
- (void)toggleAudioDecorrelation:(id)sender;
- (void)ayWaveform:(id)sender;
- (void)toggleRightMouseAccel:(id)sender;
- (void)controllerMode:(id)sender;
- (void)joyportSelect:(id)sender;
- (void)appleKeyLayout:(id)sender;
- (void)toggleDeleteAsBackspace:(id)sender;
- (void)toggleKeyboardWindow:(id)sender;
- (void)toggleDisconnectedWhenNoGamepad:(id)sender;
- (void)monitorComposite:(id)sender;
- (void)monitorGSRGB:(id)sender;
- (void)monitorGSComposite:(id)sender;
- (void)monitorMonoGreen:(id)sender;
- (void)monitorMonoAmber:(id)sender;
- (void)monitorMonoWhite:(id)sender;
- (void)displayFullScreen:(id)sender;
- (void)adjustPicture:(id)sender;
- (void)toggleCrtShader:(id)sender;
- (void)togglePersistence:(id)sender;
- (void)scalingSmooth:(id)sender;
- (void)scalingSharp:(id)sender;
- (void)toggleHudStats:(id)sender;
- (void)toggleHudDrives:(id)sender;
- (void)cardMonitorPrimary:(id)sender;
- (void)cardMonitorSeparate:(id)sender;
- (void)toggleSsTextMode:(id)sender;
- (void)editCopyScreen:(id)sender;
- (void)editCopyTextScreen:(id)sender;
- (void)editPasteText:(id)sender;
- (void)diskToggleDrive:(id)sender;
- (void)helpOpenDocs:(id)sender;
- (void)helpFindSoftware:(id)sender;
- (void)helpDonate:(id)sender;
- (void)helpCheckForUpdates:(id)sender;
@end

@implementation MenuActionHandler
- (void)fileClose:(id)sender {
	if (SDL_EventEnabled(SDL_EVENT_QUIT)) {
		SDL_Event event;
		event.type = SDL_EVENT_QUIT;
		SDL_PushEvent(&event);
	}
	(void)sender;
}

- (void)fileOpenConfig:(id)sender {
	getMenuInterface()->openSystemConfig();
	(void)sender;
}

- (void)newDiskImage:(id)sender {
	NSInteger tag = [sender tag];
	getMenuInterface()->newDiskImage(static_cast<int>(tag));
}

- (void)fileSaveScreenshot:(id)sender {
	getMenuInterface()->fileSaveScreenshot();
	(void)sender;
}

- (void)fileSaveCollection:(id)sender {
	getMenuInterface()->fileSaveCollection();
	(void)sender;
}

- (void)toggleMountDrivers:(id)sender {
	getMenuInterface()->toggleMountDrivers();
	(void)sender;
}

- (void)appQuit:(id)sender {
	[NSApp terminate:nil];
	(void)sender;
}

- (BOOL)validateMenuItem:(NSMenuItem *)menuItem {
	if (menuItem.action == @selector(appQuit:)) {
		return !getMenuInterface()->isEmulationRunning();
	}
	if (menuItem.action == @selector(machineControlPanel:)) {
		return getMenuInterface()->canOpenControlPanel();
	}
	if (menuItem.action == @selector(machinePauseResume:)) {
		[menuItem setState:getMenuInterface()->isPaused() ? NSControlStateValueOn : NSControlStateValueOff];
	}
	if (menuItem.action == @selector(controllerMode:)) {
		int current = getMenuInterface()->getCurrentControllerMode();
		[menuItem setState:([menuItem tag] == current) ? NSControlStateValueOn : NSControlStateValueOff];
	}
	if (menuItem.action == @selector(joyportSelect:)) {
		int current = getMenuInterface()->getJoyportSelect();
		[menuItem setState:([menuItem tag] == current) ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning()
			&& getMenuInterface()->getCurrentControllerMode() == 2;
	}
	if (menuItem.action == @selector(toggleKeyboardWindow:)) {
		[menuItem setState:getMenuInterface()->keyboardWindowOpen() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->canShowKeyboardWindow();
	}
	if (menuItem.action == @selector(toggleDeleteAsBackspace:)) {
		[menuItem setState:getMenuInterface()->getDeleteAsBackspace() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->canToggleDeleteAsBackspace();
	}
	if (menuItem.action == @selector(appleKeyLayout:)) {
		int current = getMenuInterface()->getAppleKeyLayout();
		[menuItem setState:([menuItem tag] == current) ? NSControlStateValueOn : NSControlStateValueOff];
		return YES;
	}
	if (menuItem.action == @selector(toggleAudioDecorrelation:)) {
		[menuItem setState:getMenuInterface()->getAudioDecorrelation() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning();
	}
	if (menuItem.action == @selector(ayWaveform:)) {
		int current = getMenuInterface()->getAyWaveform();
		[menuItem setState:([menuItem tag] == current) ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning();
	}
	if ([[menuItem title] isEqualToString:NSLocalizedString(@"Keyboard", nil)]) {
		return YES;
	}
	if ([[menuItem title] isEqualToString:NSLocalizedString(@"Debug", nil)]) {
		return YES;
	}
	if (menuItem.action == @selector(toggleCpuTrace:)) {
		[menuItem setState:getMenuInterface()->getCpuTrace() ? NSControlStateValueOn : NSControlStateValueOff];
		return YES;
	}
	if (menuItem.action == @selector(toggleSaveTraceOnExit:)) {
		[menuItem setState:getMenuInterface()->getSaveTraceOnExit() ? NSControlStateValueOn : NSControlStateValueOff];
		return YES;
	}
	if (menuItem.action == @selector(toggleDisconnectedWhenNoGamepad:)) {
		[menuItem setState:getMenuInterface()->getDisconnectedWhenNoGamepad() ? NSControlStateValueOn : NSControlStateValueOff];
	}
	if (menuItem.action == @selector(toggleHudStats:)) {
		[menuItem setState:getMenuInterface()->getHudStats() ? NSControlStateValueOn : NSControlStateValueOff];
	}
	if (menuItem.action == @selector(toggleHudDrives:)) {
		[menuItem setState:getMenuInterface()->getHudDrives() ? NSControlStateValueOn : NSControlStateValueOff];
	}
	if ([[menuItem title] isEqualToString:NSLocalizedString(@"Card Monitor", nil)]) {
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->hasCardOutput();
	}
	if (menuItem.action == @selector(cardMonitorPrimary:) || menuItem.action == @selector(cardMonitorSeparate:)) {
		bool separate = getMenuInterface()->getCardMonitorSeparate();
		bool is_separate = menuItem.action == @selector(cardMonitorSeparate:);
		[menuItem setState:(separate == is_separate) ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->hasCardOutput();
	}
	if (menuItem.action == @selector(toggleSsTextMode:)) {
		[menuItem setState:getMenuInterface()->getSsTextMode() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->hasSecondSight();
	}
	if (menuItem.action == @selector(toggleCrtShader:)) {
		[menuItem setState:getMenuInterface()->getCrtShader() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->getCrtShaderAvailable();
	}
	if (menuItem.action == @selector(togglePersistence:)) {
		[menuItem setState:getMenuInterface()->getMonoPersistence() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->getMonoPersistenceAvailable();
	}
	if (menuItem.action == @selector(scalingSmooth:) || menuItem.action == @selector(scalingSharp:)) {
		bool sharp = getMenuInterface()->getScalingSharp();
		bool is_sharp_item = menuItem.action == @selector(scalingSharp:);
		[menuItem setState:(sharp == is_sharp_item) ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning();
	}
	if (menuItem.action == @selector(toggleMountDrivers:)) {
		[menuItem setState:getMenuInterface()->getMountDrivers() ? NSControlStateValueOn : NSControlStateValueOff];
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->hasBazFast();
	}
	// Help items are always available regardless of emulation state
	if (menuItem.action == @selector(helpOpenDocs:) ||
	    menuItem.action == @selector(helpFindSoftware:) ||
	    menuItem.action == @selector(helpDonate:) ||
	    menuItem.action == @selector(helpCheckForUpdates:)) {
		return YES;
	}
	if (menuItem.action == @selector(fileOpenConfig:)) {
		return !getMenuInterface()->isEmulationRunning();
	}
	if (menuItem.action == @selector(fileSaveCollection:)) {
		return getMenuInterface()->isEmulationRunning() && getMenuInterface()->canSaveCollection();
	}
	if (menuItem.action == @selector(newDiskImage:)) {
		return YES;
	}
	if (menuItem.action == @selector(togglePauseWhenMinimized:)) {
		return YES;
	}
	// All other items (File, Edit, Machine, Settings, Display) require emulation
	return getMenuInterface()->isEmulationRunning();
}

- (void)machineReset:(id)sender       { getMenuInterface()->machineReset(); (void)sender; }
- (void)machineControlPanel:(id)sender { getMenuInterface()->machineControlPanel(); (void)sender; }
- (void)machineRestart:(id)sender     { getMenuInterface()->machineRestart(); (void)sender; }
- (void)machinePauseResume:(id)sender { getMenuInterface()->machinePauseResume(); (void)sender; }
- (void)machineCaptureMouse:(id)sender{ getMenuInterface()->machineCaptureMouse(); (void)sender; }

- (void)speed1_0:(id)sender  { getMenuInterface()->setSpeed(SPEED_1_0); (void)sender; }
- (void)speed2_8:(id)sender  { getMenuInterface()->setSpeed(SPEED_2_8); (void)sender; }
- (void)speed7_1:(id)sender  { getMenuInterface()->setSpeed(SPEED_7_1); (void)sender; }
- (void)speed14_3:(id)sender { getMenuInterface()->setSpeed(SPEED_14_3); (void)sender; }

- (void)toggleSleepMode:(id)sender { getMenuInterface()->toggleSleepMode(); (void)sender; }
- (void)togglePauseWhenMinimized:(id)sender { getMenuInterface()->togglePauseWhenMinimized(); (void)sender; }
- (void)toggleCpuTrace:(id)sender { getMenuInterface()->toggleCpuTrace(); (void)sender; }
- (void)toggleSaveTraceOnExit:(id)sender { getMenuInterface()->toggleSaveTraceOnExit(); (void)sender; }
- (void)toggleAudioDecorrelation:(id)sender { getMenuInterface()->toggleAudioDecorrelation(); (void)sender; }
- (void)ayWaveform:(id)sender {
	NSMenuItem *item = (NSMenuItem *)sender;
	getMenuInterface()->setAyWaveform((int)[item tag]);
}
- (void)toggleRightMouseAccel:(id)sender { getMenuInterface()->toggleRightMouseAccel(); (void)sender; }

- (void)controllerMode:(id)sender {
	NSMenuItem *item = (NSMenuItem *)sender;
	getMenuInterface()->setControllerMode((int)[item tag]);
}

- (void)joyportSelect:(id)sender {
	NSMenuItem *item = (NSMenuItem *)sender;
	getMenuInterface()->setJoyportSelect((int)[item tag]);
}

- (void)toggleKeyboardWindow:(id)sender { getMenuInterface()->toggleKeyboardWindow(); (void)sender; }
- (void)toggleDeleteAsBackspace:(id)sender { getMenuInterface()->toggleDeleteAsBackspace(); (void)sender; }

- (void)appleKeyLayout:(id)sender {
	NSMenuItem *item = (NSMenuItem *)sender;
	getMenuInterface()->setAppleKeyLayout((int)[item tag]);
}

- (void)toggleDisconnectedWhenNoGamepad:(id)sender {
	getMenuInterface()->toggleDisconnectedWhenNoGamepad();
	(void)sender;
}

- (void)monitorComposite:(id)sender { getMenuInterface()->setMonitor(MONITOR_COMPOSITE); (void)sender; }
- (void)monitorGSRGB:(id)sender     { getMenuInterface()->setMonitor(MONITOR_GS_RGB); (void)sender; }
- (void)monitorGSComposite:(id)sender { getMenuInterface()->setMonitor(MONITOR_GS_COMPOSITE); (void)sender; }
- (void)monitorMonoGreen:(id)sender  { getMenuInterface()->setMonitor(MONITOR_MONO_GREEN); (void)sender; }
- (void)monitorMonoAmber:(id)sender  { getMenuInterface()->setMonitor(MONITOR_MONO_AMBER); (void)sender; }
- (void)monitorMonoWhite:(id)sender  { getMenuInterface()->setMonitor(MONITOR_MONO_WHITE); (void)sender; }
- (void)displayFullScreen:(id)sender { getMenuInterface()->displayFullScreen(); (void)sender; }
- (void)adjustPicture:(id)sender     { getMenuInterface()->toggleAdjustPicture(); (void)sender; }
- (void)toggleCrtShader:(id)sender   { getMenuInterface()->toggleCrtShader(); (void)sender; }
- (void)togglePersistence:(id)sender { getMenuInterface()->toggleMonoPersistence(); (void)sender; }
- (void)scalingSmooth:(id)sender     { getMenuInterface()->setScaling(false); (void)sender; }
- (void)scalingSharp:(id)sender      { getMenuInterface()->setScaling(true); (void)sender; }
- (void)toggleHudStats:(id)sender    { getMenuInterface()->toggleHudStats(); (void)sender; }
- (void)toggleHudDrives:(id)sender   { getMenuInterface()->toggleHudDrives(); (void)sender; }
- (void)cardMonitorPrimary:(id)sender  { getMenuInterface()->setCardMonitorSeparate(false); (void)sender; }
- (void)cardMonitorSeparate:(id)sender { getMenuInterface()->setCardMonitorSeparate(true); (void)sender; }
- (void)toggleSsTextMode:(id)sender  { getMenuInterface()->toggleSsTextMode(); (void)sender; }
- (void)editCopyScreen:(id)sender    { getMenuInterface()->editCopyScreen(); (void)sender; }
- (void)editCopyTextScreen:(id)sender    { getMenuInterface()->editCopyTextScreen(); (void)sender; }
- (void)editPasteText:(id)sender     { getMenuInterface()->editPasteText(); (void)sender; }

// representedObject points to the item's device_menu_entry_t. This pointer
// stays valid because updateDeviceMenus() rebuilds the items each time the menu
// opens.
- (void)deviceMenuSelect:(id)sender {
	NSValue *value = (NSValue *)[(NSMenuItem *)sender representedObject];
	const device_menu_entry_t *entry = static_cast<const device_menu_entry_t *>([value pointerValue]);
	if (entry && entry->select) entry->select();
}

- (void)diskToggleDrive:(id)sender {
	NSMenuItem *item = (NSMenuItem *)sender;
	NSNumber *keyNumber = (NSNumber *)[item representedObject];
	storage_key_t key((uint64_t)[keyNumber unsignedLongLongValue]);
	getMenuInterface()->diskToggle(key);
}

- (void)helpOpenDocs:(id)sender {
	SDL_OpenURL("https://jawaidbazyar2.github.io/gssquared/");
	(void)sender;
}

- (void)helpFindSoftware:(id)sender {
	SDL_OpenURL("https://arqyv.net");
	(void)sender;
}

- (void)helpDonate:(id)sender {
	SDL_OpenURL("https://gssquared.net/support");
	(void)sender;
}

- (void)helpCheckForUpdates:(id)sender {
	openCheckForUpdates();
	(void)sender;
}
@end

@interface SpeedMenuDelegate : NSObject <NSMenuDelegate>
@end

@implementation SpeedMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	int currentMode = getMenuInterface()->getCurrentSpeed();
	for (NSMenuItem *item in [menu itemArray]) {
		[item setState:([item tag] == currentMode) ? NSControlStateValueOn : NSControlStateValueOff];
	}
}
@end

#define SETTINGS_TAG_SLEEP_MODE    1
#define SETTINGS_TAG_RMB_ACCEL     3
#define SETTINGS_TAG_PAUSE_MINIMIZED 4

static void updateDeviceMenus(NSMenu *menu, device_menu_place place);

@interface SettingsMenuDelegate : NSObject <NSMenuDelegate>
@end

@implementation SettingsMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	updateDeviceMenus(menu, DEVICE_MENU_SETTINGS);
	for (NSMenuItem *item in [menu itemArray]) {
		if ([item tag] == SETTINGS_TAG_SLEEP_MODE) {
			[item setState:getMenuInterface()->getSleepMode() ? NSControlStateValueOn : NSControlStateValueOff];
		} else if ([item tag] == SETTINGS_TAG_PAUSE_MINIMIZED) {
			[item setState:getMenuInterface()->getPauseWhenMinimized() ? NSControlStateValueOn : NSControlStateValueOff];
		} else if ([item tag] == SETTINGS_TAG_RMB_ACCEL) {
			[item setState:getMenuInterface()->getRightMouseAccel() ? NSControlStateValueOn : NSControlStateValueOff];
		}
	}
}
@end

@interface MonitorMenuDelegate : NSObject <NSMenuDelegate>
@end

@implementation MonitorMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	int activeTag = getMenuInterface()->getCurrentMonitor();
	if (activeTag < 0) return;
	for (NSMenuItem *item in [menu itemArray]) {
		[item setState:([item tag] == activeTag) ? NSControlStateValueOn : NSControlStateValueOff];
	}
}
@end

@interface ControllerMenuDelegate : NSObject <NSMenuDelegate>
@end

#define CONTROLLER_TAG_ABSENT_DISCONNECTED 100

@implementation ControllerMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	int current = getMenuInterface()->getCurrentControllerMode();
	bool absentDisconnected = getMenuInterface()->getDisconnectedWhenNoGamepad();
	bool joyport_on = (current == 2);
	bool running = getMenuInterface()->isEmulationRunning();
	for (NSMenuItem *item in [menu itemArray]) {
		if ([item isSeparatorItem]) {
			continue;
		}
		if ([item hasSubmenu]) {
			[item setEnabled:running && joyport_on];
			continue;
		}
		if ([item tag] == CONTROLLER_TAG_ABSENT_DISCONNECTED) {
			[item setState:absentDisconnected ? NSControlStateValueOn : NSControlStateValueOff];
		} else {
			[item setState:([item tag] == current) ? NSControlStateValueOn : NSControlStateValueOff];
		}
	}
}
@end

@interface HudMenuDelegate : NSObject <NSMenuDelegate>
@end

#define HUD_TAG_STATS  1
#define HUD_TAG_DRIVES 2

@implementation HudMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	for (NSMenuItem *item in [menu itemArray]) {
		if ([item tag] == HUD_TAG_STATS) {
			[item setState:getMenuInterface()->getHudStats() ? NSControlStateValueOn : NSControlStateValueOff];
		} else if ([item tag] == HUD_TAG_DRIVES) {
			[item setState:getMenuInterface()->getHudDrives() ? NSControlStateValueOn : NSControlStateValueOff];
		}
	}
}
@end

@class DrivesMenuDelegate;
@class ControllerMenuDelegate;
@class DisplayMenuDelegate;

static MenuActionHandler *sMenuHandler = nil;
static SpeedMenuDelegate *sSpeedMenuDelegate = nil;
static SettingsMenuDelegate *sSettingsMenuDelegate = nil;
static MonitorMenuDelegate *sMonitorMenuDelegate = nil;
static HudMenuDelegate *sHudMenuDelegate = nil;
static DrivesMenuDelegate *sDrivesMenuDelegate = nil;
static ControllerMenuDelegate *sControllerMenuDelegate = nil;
static DisplayMenuDelegate *sDisplayMenuDelegate = nil;

// Menus added by devices with computer_t::register_device_menu(), at the end of
// the Settings or Display menu. updateDeviceMenus() replaces all items with
// this tag each time the menu opens.
static const NSInteger kDeviceMenuTag = 9000;

static void addDeviceMenuEntries(NSMenu *menu, const std::vector<device_menu_entry_t> &entries) {
	for (const device_menu_entry_t &entry : entries) {
		NSString *title = [NSString stringWithUTF8String:entry.label.c_str()];
		NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""] autorelease];
		[item setTag:kDeviceMenuTag];
		if (!entry.entries.empty()) {
			NSMenu *submenu = [[[NSMenu alloc] initWithTitle:title] autorelease];
			addDeviceMenuEntries(submenu, entry.entries);
			[item setSubmenu:submenu];
		} else if (entry.select) {
			[item setAction:@selector(deviceMenuSelect:)];
			[item setTarget:sMenuHandler];
			[item setRepresentedObject:[NSValue valueWithPointer:&entry]];
			[item setState:(entry.checked && entry.checked()) ? NSControlStateValueOn : NSControlStateValueOff];
		}
		[menu addItem:item];
	}
}

static void updateDeviceMenus(NSMenu *menu, device_menu_place place) {
	for (NSInteger i = [menu numberOfItems] - 1; i >= 0; --i) {
		if ([[menu itemAtIndex:i] tag] == kDeviceMenuTag) [menu removeItemAtIndex:i];
	}
	const std::vector<device_menu_entry_t> &menus = getMenuInterface()->getDeviceMenus(place);
	if (menus.empty()) return;
	NSMenuItem *separator = [NSMenuItem separatorItem];
	[separator setTag:kDeviceMenuTag];
	[menu addItem:separator];
	addDeviceMenuEntries(menu, menus);
}

@interface DisplayMenuDelegate : NSObject <NSMenuDelegate>
@end

@implementation DisplayMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	updateDeviceMenus(menu, DEVICE_MENU_DISPLAY);
}
@end

@interface DrivesMenuDelegate : NSObject <NSMenuDelegate>
@end

@implementation DrivesMenuDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	[menu removeAllItems];

	std::vector<MenuDriveInfo> drives = getMenuInterface()->getDriveList();
	if (drives.empty()) {
		NSMenuItem *empty = [[[NSMenuItem alloc]
			initWithTitle:NSLocalizedString(@"(no drives)", nil)
			       action:nil
			keyEquivalent:@""] autorelease];
		[empty setEnabled:NO];
		[menu addItem:empty];
		return;
	}

	for (const MenuDriveInfo &info : drives) {
		std::string label = "S" + std::to_string(info.key.slot)
		                  + "D" + std::to_string(info.key.drive + 1);
		if (info.is_mounted && !info.filename.empty()) {
			// Show only the filename, not the full path
			std::string fname = info.filename;
			size_t slash = fname.rfind('/');
			if (slash != std::string::npos) fname = fname.substr(slash + 1);
			label += ": " + fname;
			if (info.is_modified) label += " *";
			if (info.is_write_protected) label += " 🔒";
		} else {
			label += ": (empty)";
		}

		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:[NSString stringWithUTF8String:label.c_str()]
			       action:@selector(diskToggleDrive:)
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setRepresentedObject:[NSNumber numberWithUnsignedLongLong:info.key.key]];
		[menu addItem:item];
	}
}
@end

static NSMenu *addMenu(NSString *title) {
	[[NSApp mainMenu] addItem:[[[NSMenuItem alloc] init] autorelease]];
	NSMenu *menu = [[[NSMenu alloc] initWithTitle:title] autorelease];
	[[[NSApp mainMenu] itemArray].lastObject setSubmenu:menu];
	return menu;
}

static void setupMenus(void) {
	sMenuHandler = [[MenuActionHandler alloc] init];
	sDrivesMenuDelegate = [[DrivesMenuDelegate alloc] init];
	sControllerMenuDelegate = [[ControllerMenuDelegate alloc] init];

	// Remove SDL's default menus so we can replace them with our own
	NSMenu *mainMenu = [NSApp mainMenu];
	while ([mainMenu numberOfItems] > 0) {
		[mainMenu removeItemAtIndex:0];
	}

	// App menu (first menu, same name as process)
	NSMenu *appMenu = addMenu([[NSProcessInfo processInfo] processName]);
	[appMenu addItem:[[[NSMenuItem alloc]
		initWithTitle:[NSString stringWithFormat:NSLocalizedString(@"About %@", nil),
						[[NSProcessInfo processInfo] processName]]
		       action:@selector(orderFrontStandardAboutPanel:)
		keyEquivalent:@""] autorelease]];
	[appMenu addItem:[NSMenuItem separatorItem]];
	NSMenuItem *quitItem = [[[NSMenuItem alloc]
		initWithTitle:[NSString stringWithFormat:NSLocalizedString(@"Quit %@", nil),
						[[NSProcessInfo processInfo] processName]]
		       action:@selector(appQuit:)
		keyEquivalent:@""] autorelease];
	[quitItem setTarget:sMenuHandler];
	[appMenu addItem:quitItem];
#if 0
	[appMenu addItem:[NSMenuItem separatorItem]];
#ifdef __MAC_13_0
	[appMenu addItem:[[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Settings...", nil)
		       action:@selector(settings)
		keyEquivalent:@","] autorelease]];
#else
	[appMenu addItem:[[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Preferences", nil)
		       action:@selector(settings:)
		keyEquivalent:@","] autorelease]];
#endif
	[appMenu addItem:[NSMenuItem separatorItem]];
	[appMenu addItem:[[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Show All", nil)
		       action:@selector(unhideAllApplications:)
		keyEquivalent:@""] autorelease]];
	[appMenu addItem:[NSMenuItem separatorItem]];
#endif

	// File menu
	NSMenu *fileMenu = addMenu(NSLocalizedString(@"File", nil));

	NSMenuItem *openConfigItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Launch Config...", nil)
		       action:@selector(fileOpenConfig:)
		keyEquivalent:@""] autorelease];
	[openConfigItem setTarget:sMenuHandler];
	[fileMenu addItem:openConfigItem];

	NSMenu *newDiskMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"New Disk Image", nil)] autorelease];
	struct { const char *title; int tag; } newDiskItems[] = {
		{ "5.25 Unformatted",       MENU_FILE_NEW_DISK_525_UNFMT },
		{ "5.25 Formatted DOS 3.3", MENU_FILE_NEW_DISK_525_DOS33 },
		{ "5.25 Formatted ProDOS",  MENU_FILE_NEW_DISK_525_PRODOS },
		{ "3.5 Formatted ProDOS",   MENU_FILE_NEW_DISK_35_PRODOS },
		{ "32M HD Unformatted",     MENU_FILE_NEW_DISK_32M_HD },
		{ "32M HD Formatted ProDOS", MENU_FILE_NEW_DISK_32M_PRODOS },
	};
	for (size_t i = 0; i < sizeof(newDiskItems) / sizeof(newDiskItems[0]); ++i) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:NSLocalizedString([NSString stringWithUTF8String:newDiskItems[i].title], nil)
			       action:@selector(newDiskImage:)
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:newDiskItems[i].tag];
		[newDiskMenu addItem:item];
	}
	NSMenuItem *newDiskMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"New Disk Image", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[newDiskMenuItem setSubmenu:newDiskMenu];
	[fileMenu addItem:newDiskMenuItem];

	[fileMenu addItem:[NSMenuItem separatorItem]];

	// Drives submenu — populated dynamically by DrivesMenuDelegate on each pull-down
	NSMenu *drivesMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"Drives", nil)] autorelease];
	[drivesMenu setDelegate:sDrivesMenuDelegate];

	NSMenuItem *drivesMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Drives", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[drivesMenuItem setSubmenu:drivesMenu];
	[fileMenu addItem:drivesMenuItem];

	NSMenuItem *mountDriversItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Mount Drivers", nil)
		       action:@selector(toggleMountDrivers:)
		keyEquivalent:@""] autorelease];
	[mountDriversItem setTarget:sMenuHandler];
	[fileMenu addItem:mountDriversItem];

	[fileMenu addItem:[NSMenuItem separatorItem]];

	NSMenuItem *saveCollectionItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Save to Collection", nil)
		       action:@selector(fileSaveCollection:)
		keyEquivalent:@""] autorelease];
	[saveCollectionItem setTarget:sMenuHandler];
	[fileMenu addItem:saveCollectionItem];

	NSMenuItem *saveScreenshotItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Save Screenshot", nil)
		       action:@selector(fileSaveScreenshot:)
		keyEquivalent:@""] autorelease];
	[saveScreenshotItem setTarget:sMenuHandler];
	[fileMenu addItem:saveScreenshotItem];

	[fileMenu addItem:[NSMenuItem separatorItem]];

	NSMenuItem *closeItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Close Emulation", nil)
		       action:@selector(fileClose:)
		keyEquivalent:@""] autorelease];
	[closeItem setTarget:sMenuHandler];
	[fileMenu addItem:closeItem];

	// Edit menu
	NSMenu *editMenu = addMenu(NSLocalizedString(@"Edit", nil));

	NSMenuItem *copyScreenItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Copy Screen", nil)
		       action:@selector(editCopyScreen:)
		keyEquivalent:@""] autorelease];
	[copyScreenItem setTarget:sMenuHandler];
	[editMenu addItem:copyScreenItem];

	NSMenuItem *copyTextScreenItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Copy Text Screen", nil)
		       action:@selector(editCopyTextScreen:)
		keyEquivalent:@""] autorelease];
	[copyTextScreenItem setTarget:sMenuHandler];
	[editMenu addItem:copyTextScreenItem];

	NSMenuItem *pasteTextItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Paste Text", nil)
		       action:@selector(editPasteText:)
		keyEquivalent:@""] autorelease];
	[pasteTextItem setTarget:sMenuHandler];
	[editMenu addItem:pasteTextItem];

	// Machine menu
	NSMenu *machineMenu = addMenu(NSLocalizedString(@"Machine", nil));

	NSMenuItem *resetItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Reset", nil)
		       action:@selector(machineReset:)
		keyEquivalent:@""] autorelease];
	[resetItem setTarget:sMenuHandler];
	[machineMenu addItem:resetItem];

	NSMenuItem *restartItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Restart", nil)
		       action:@selector(machineRestart:)
		keyEquivalent:@""] autorelease];
	[restartItem setTarget:sMenuHandler];
	[machineMenu addItem:restartItem];

	NSMenuItem *pauseItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Pause / Resume", nil)
		       action:@selector(machinePauseResume:)
		keyEquivalent:@""] autorelease];
	[pauseItem setTarget:sMenuHandler];
	[machineMenu addItem:pauseItem];

	NSMenuItem *controlPanelItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Control Panel (Ctrl-Open Apple-Esc)", nil)
		       action:@selector(machineControlPanel:)
		keyEquivalent:@""] autorelease];
	[controlPanelItem setTarget:sMenuHandler];
	[machineMenu addItem:controlPanelItem];

	[machineMenu addItem:[NSMenuItem separatorItem]];

	NSMenuItem *captureMouseItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Capture Mouse", nil)
		       action:@selector(machineCaptureMouse:)
		keyEquivalent:@""] autorelease];
	[captureMouseItem setTarget:sMenuHandler];
	[machineMenu addItem:captureMouseItem];

	// Settings menu
	sSettingsMenuDelegate = [[SettingsMenuDelegate alloc] init];
	NSMenu *settingsMenu = addMenu(NSLocalizedString(@"Settings", nil));
	[settingsMenu setDelegate:sSettingsMenuDelegate];

	// Speed submenu
	sSpeedMenuDelegate = [[SpeedMenuDelegate alloc] init];
	NSMenu *speedMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"Speed", nil)] autorelease];
	[speedMenu setDelegate:sSpeedMenuDelegate];

	struct { NSString *title; SEL action; NSInteger tag; } speedItems[] = {
		{ @"1.0 MHz",  @selector(speed1_0:),  1 },
		{ @"2.8 MHz",  @selector(speed2_8:),  2 },
		{ @"7.1 MHz",  @selector(speed7_1:),  3 },
		{ @"14.3 MHz", @selector(speed14_3:), 4 },
	};
	for (auto &si : speedItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:si.title
			       action:si.action
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:si.tag];
		[speedMenu addItem:item];
	}

	NSMenuItem *speedMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Speed", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[speedMenuItem setSubmenu:speedMenu];
	[settingsMenu addItem:speedMenuItem];

	// Game Controller submenu
	NSMenu *controllerMenu = [[[NSMenu alloc]
		initWithTitle:NSLocalizedString(@"Game Controller", nil)] autorelease];
	[controllerMenu setDelegate:sControllerMenuDelegate];

	struct { NSString *title; NSInteger tag; } controllerItems[] = {
		{ @"Joystick - Gamepad",          0 },  // JOYSTICK_APPLE_GAMEPAD
		{ @"Joystick - Mouse",            1 },  // JOYSTICK_APPLE_MOUSE
		{ @"Sirius / Atari Joyport",      2 },  // JOYSTICK_ATARI_DPAD
	};
	for (auto &ci : controllerItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:ci.title
			       action:@selector(controllerMode:)
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:ci.tag];
		[controllerMenu addItem:item];
	}
	[controllerMenu addItem:[NSMenuItem separatorItem]];

	NSMenu *joyportSelectMenu = [[[NSMenu alloc]
		initWithTitle:NSLocalizedString(@"Joyport Controller Select", nil)] autorelease];
	struct { NSString *title; NSInteger tag; } selectItems[] = {
		{ @"Left",   0 },
		{ @"Center", 1 },
		{ @"Right",  2 },
	};
	for (auto &si : selectItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:si.title
			       action:@selector(joyportSelect:)
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:si.tag];
		[joyportSelectMenu addItem:item];
	}
	NSMenuItem *joyportSelectMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Joyport Controller Select", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[joyportSelectMenuItem setSubmenu:joyportSelectMenu];
	[controllerMenu addItem:joyportSelectMenuItem];

	[controllerMenu addItem:[NSMenuItem separatorItem]];
	NSMenuItem *absentDisconnectedItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Disconnected When No Gamepad", nil)
		       action:@selector(toggleDisconnectedWhenNoGamepad:)
		keyEquivalent:@""] autorelease];
	[absentDisconnectedItem setTarget:sMenuHandler];
	[absentDisconnectedItem setTag:CONTROLLER_TAG_ABSENT_DISCONNECTED];
	[controllerMenu addItem:absentDisconnectedItem];

	NSMenuItem *controllerMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Game Controller", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[controllerMenuItem setSubmenu:controllerMenu];
	[settingsMenu addItem:controllerMenuItem];

	NSMenu *mockingboardMenu = [[[NSMenu alloc]
		initWithTitle:NSLocalizedString(@"Mockingboard", nil)] autorelease];

	NSMenuItem *audioDecorrItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Mono Helper", nil)
		       action:@selector(toggleAudioDecorrelation:)
		keyEquivalent:@""] autorelease];
	[audioDecorrItem setTarget:sMenuHandler];
	[mockingboardMenu addItem:audioDecorrItem];

	NSMenu *ayWaveformMenu = [[[NSMenu alloc]
		initWithTitle:NSLocalizedString(@"Timbre", nil)] autorelease];
	struct { NSString *title; NSInteger tag; } ayWaveformItems[] = {
		{ @"Square",      0 },
		{ @"Soft Square", 1 },
		{ @"Warm Sine",   2 },
		{ @"Organ",       3 },
		{ @"Sawtooth",    4 },
	};
	for (auto &wf : ayWaveformItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:NSLocalizedString(wf.title, nil)
			       action:@selector(ayWaveform:)
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:wf.tag];
		[ayWaveformMenu addItem:item];
	}
	NSMenuItem *ayWaveformMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Timbre", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[ayWaveformMenuItem setSubmenu:ayWaveformMenu];
	[mockingboardMenu addItem:ayWaveformMenuItem];

	NSMenuItem *mockingboardMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Mockingboard", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[mockingboardMenuItem setSubmenu:mockingboardMenu];
	[settingsMenu addItem:mockingboardMenuItem];

	NSMenu *keyboardMenu = [[[NSMenu alloc]
		initWithTitle:NSLocalizedString(@"Keyboard", nil)] autorelease];
	struct { NSString *title; NSInteger tag; } appleKeyItems[] = {
		{ @"Command = Open Apple",     0 },
		{ @"Alt = Open Apple",         1 },
		{ @"Left Option = Open Apple", 2 },
	};
	for (auto &ak : appleKeyItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:ak.title
			       action:@selector(appleKeyLayout:)
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:ak.tag];
		[keyboardMenu addItem:item];
	}
	[keyboardMenu addItem:[NSMenuItem separatorItem]];
	NSMenuItem *deleteAsBackspaceItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Delete as Backspace", nil)
		       action:@selector(toggleDeleteAsBackspace:)
		keyEquivalent:@""] autorelease];
	[deleteAsBackspaceItem setTarget:sMenuHandler];
	[keyboardMenu addItem:deleteAsBackspaceItem];
	NSMenuItem *keyboardWindowItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Show IIgs Keyboard", nil)
		       action:@selector(toggleKeyboardWindow:)
		keyEquivalent:@""] autorelease];
	[keyboardWindowItem setTarget:sMenuHandler];
	[keyboardMenu addItem:keyboardWindowItem];

	NSMenuItem *keyboardMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Keyboard", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[keyboardMenuItem setSubmenu:keyboardMenu];
	[settingsMenu addItem:keyboardMenuItem];

	NSMenu *debugMenu = [[[NSMenu alloc]
		initWithTitle:NSLocalizedString(@"Debug", nil)] autorelease];

	NSMenuItem *cpuTraceItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"CPU Trace", nil)
		       action:@selector(toggleCpuTrace:)
		keyEquivalent:@""] autorelease];
	[cpuTraceItem setTarget:sMenuHandler];
	[debugMenu addItem:cpuTraceItem];

	NSMenuItem *saveTraceOnExitItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Write Trace File on Exit", nil)
		       action:@selector(toggleSaveTraceOnExit:)
		keyEquivalent:@""] autorelease];
	[saveTraceOnExitItem setTarget:sMenuHandler];
	[debugMenu addItem:saveTraceOnExitItem];

	NSMenuItem *debugMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Debug", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[debugMenuItem setSubmenu:debugMenu];
	[settingsMenu addItem:debugMenuItem];

	NSMenuItem *sleepItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Sleep / Busy Wait", nil)
		       action:@selector(toggleSleepMode:)
		keyEquivalent:@""] autorelease];
	[sleepItem setTarget:sMenuHandler];
	[sleepItem setTag:SETTINGS_TAG_SLEEP_MODE];
	[settingsMenu addItem:sleepItem];

	NSMenuItem *pauseMinimizedItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Pause when Minimized", nil)
		       action:@selector(togglePauseWhenMinimized:)
		keyEquivalent:@""] autorelease];
	[pauseMinimizedItem setTarget:sMenuHandler];
	[pauseMinimizedItem setTag:SETTINGS_TAG_PAUSE_MINIMIZED];
	[settingsMenu addItem:pauseMinimizedItem];

	NSMenuItem *rmbAccelItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Right Mouse Button Accelerate", nil)
		       action:@selector(toggleRightMouseAccel:)
		keyEquivalent:@""] autorelease];
	[rmbAccelItem setTarget:sMenuHandler];
	[rmbAccelItem setTag:SETTINGS_TAG_RMB_ACCEL];
	[settingsMenu addItem:rmbAccelItem];

	// Display menu
	sDisplayMenuDelegate = [[DisplayMenuDelegate alloc] init];
	NSMenu *displayMenu = addMenu(NSLocalizedString(@"Display", nil));
	[displayMenu setDelegate:sDisplayMenuDelegate];

	// Monitor submenu
	sMonitorMenuDelegate = [[MonitorMenuDelegate alloc] init];
	NSMenu *monitorMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"Monitor", nil)] autorelease];
	[monitorMenu setDelegate:sMonitorMenuDelegate];

	struct { NSString *title; SEL action; NSInteger tag; } monitorItems[] = {
		{ @"Composite",          @selector(monitorComposite:),  MONITOR_COMPOSITE },
		{ @"GS RGB",             @selector(monitorGSRGB:),      MONITOR_GS_RGB },
		{ @"GS Composite",       @selector(monitorGSComposite:), MONITOR_GS_COMPOSITE },
		{ @"Monochrome - Green", @selector(monitorMonoGreen:),  MONITOR_MONO_GREEN },
		{ @"Monochrome - Amber", @selector(monitorMonoAmber:),  MONITOR_MONO_AMBER },
		{ @"Monochrome - White", @selector(monitorMonoWhite:),  MONITOR_MONO_WHITE },
	};
	for (auto &mi : monitorItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:mi.title
			       action:mi.action
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[item setTag:mi.tag];
		[monitorMenu addItem:item];
	}

	NSMenuItem *monitorMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Monitor", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[monitorMenuItem setSubmenu:monitorMenu];
	[displayMenu addItem:monitorMenuItem];

	NSMenu *scalingMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"Scaling", nil)] autorelease];
	struct { NSString *title; SEL action; } scalingItems[] = {
		{ @"Smooth", @selector(scalingSmooth:) },
		{ @"Sharp",  @selector(scalingSharp:) },
	};
	for (auto &si : scalingItems) {
		NSMenuItem *item = [[[NSMenuItem alloc]
			initWithTitle:NSLocalizedString(si.title, nil)
			       action:si.action
			keyEquivalent:@""] autorelease];
		[item setTarget:sMenuHandler];
		[scalingMenu addItem:item];
	}

	NSMenuItem *scalingMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Scaling", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[scalingMenuItem setSubmenu:scalingMenu];
	[displayMenu addItem:scalingMenuItem];

	sHudMenuDelegate = [[HudMenuDelegate alloc] init];
	NSMenu *hudMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"HUD", nil)] autorelease];
	[hudMenu setDelegate:sHudMenuDelegate];

	NSMenuItem *hudStatsItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Stats", nil)
		       action:@selector(toggleHudStats:)
		keyEquivalent:@""] autorelease];
	[hudStatsItem setTarget:sMenuHandler];
	[hudStatsItem setTag:HUD_TAG_STATS];
	[hudMenu addItem:hudStatsItem];

	NSMenuItem *hudDrivesItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Drives", nil)
		       action:@selector(toggleHudDrives:)
		keyEquivalent:@""] autorelease];
	[hudDrivesItem setTarget:sMenuHandler];
	[hudDrivesItem setTag:HUD_TAG_DRIVES];
	[hudMenu addItem:hudDrivesItem];

	NSMenuItem *hudMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"HUD", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[hudMenuItem setSubmenu:hudMenu];
	[displayMenu addItem:hudMenuItem];

	NSMenuItem *fullScreenItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Full Screen", nil)
		       action:@selector(displayFullScreen:)
		keyEquivalent:@""] autorelease];
	[fullScreenItem setTarget:sMenuHandler];
	[displayMenu addItem:fullScreenItem];

	NSMenuItem *adjustPictureItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Adjust Picture…", nil)
		       action:@selector(adjustPicture:)
		keyEquivalent:@""] autorelease];
	[adjustPictureItem setTarget:sMenuHandler];
	[displayMenu addItem:adjustPictureItem];

	NSMenu *cardMonitorMenu = [[[NSMenu alloc] initWithTitle:NSLocalizedString(@"Card Monitor", nil)] autorelease];
	NSMenuItem *cardMonitorPrimaryItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Primary", nil)
		       action:@selector(cardMonitorPrimary:)
		keyEquivalent:@""] autorelease];
	[cardMonitorPrimaryItem setTarget:sMenuHandler];
	[cardMonitorMenu addItem:cardMonitorPrimaryItem];
	NSMenuItem *cardMonitorSeparateItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Separate", nil)
		       action:@selector(cardMonitorSeparate:)
		keyEquivalent:@""] autorelease];
	[cardMonitorSeparateItem setTarget:sMenuHandler];
	[cardMonitorMenu addItem:cardMonitorSeparateItem];
	NSMenuItem *cardMonitorMenuItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Card Monitor", nil)
		       action:nil
		keyEquivalent:@""] autorelease];
	[cardMonitorMenuItem setSubmenu:cardMonitorMenu];
	[displayMenu addItem:cardMonitorMenuItem];

	NSMenuItem *ssTextItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Second Sight Text", nil)
		       action:@selector(toggleSsTextMode:)
		keyEquivalent:@""] autorelease];
	[ssTextItem setTarget:sMenuHandler];
	[displayMenu addItem:ssTextItem];

	NSMenuItem *crtShaderItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Shadow Mask", nil)
		       action:@selector(toggleCrtShader:)
		keyEquivalent:@""] autorelease];
	[crtShaderItem setTarget:sMenuHandler];
	[displayMenu addItem:crtShaderItem];

	NSMenuItem *persistenceItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Phosphor Persistence", nil)
		       action:@selector(togglePersistence:)
		keyEquivalent:@""] autorelease];
	[persistenceItem setTarget:sMenuHandler];
	[displayMenu addItem:persistenceItem];

	// Docs menu — intentionally NOT named "Help" to prevent macOS from
	// injecting its search bar (which requires an Apple Help Book bundle)
	// and to stop macOS from intercepting Cmd+? which must pass through
	// to the emulated Apple II.
	NSMenu *helpMenu = addMenu(NSLocalizedString(@"Docs", nil));

	NSMenuItem *checkUpdatesItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Check For Updates", nil)
		       action:@selector(helpCheckForUpdates:)
		keyEquivalent:@""] autorelease];
	[checkUpdatesItem setTarget:sMenuHandler];
	[helpMenu addItem:checkUpdatesItem];

	NSMenuItem *onlineDocsItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Online Documentation", nil)
		       action:@selector(helpOpenDocs:)
		keyEquivalent:@""] autorelease];
	[onlineDocsItem setTarget:sMenuHandler];
	[helpMenu addItem:onlineDocsItem];

	NSMenuItem *findSoftwareItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Find Apple II Software", nil)
		       action:@selector(helpFindSoftware:)
		keyEquivalent:@""] autorelease];
	[findSoftwareItem setTarget:sMenuHandler];
	[helpMenu addItem:findSoftwareItem];

	NSMenuItem *donateItem = [[[NSMenuItem alloc]
		initWithTitle:NSLocalizedString(@"Donate", nil)
		       action:@selector(helpDonate:)
		keyEquivalent:@""] autorelease];
	[donateItem setTarget:sMenuHandler];
	[helpMenu addItem:donateItem];
}

void initMenu(SDL_Window *window) {
	(void)window;
	setupMenus();
}

void setMenuTrackingCallback(MenuIterateCallback callback, void *appstate) {
	s_iterateCallback = callback;
	s_iterateAppState = appstate;

	// Menu tracking: fires SDL_AppIterate during menu pulldown
	[[NSNotificationCenter defaultCenter] addObserver:[MenuTrackingHelper class]
	                                         selector:@selector(menuDidBeginTracking:)
	                                             name:NSMenuDidBeginTrackingNotification
	                                           object:nil];
	[[NSNotificationCenter defaultCenter] addObserver:[MenuTrackingHelper class]
	                                         selector:@selector(menuDidEndTracking:)
	                                             name:NSMenuDidEndTrackingNotification
	                                           object:nil];

	// Resize tracking: fires SDL_AppIterate during window resize drag
	[[NSNotificationCenter defaultCenter] addObserver:[ResizeTrackingHelper class]
	                                         selector:@selector(windowWillStartLiveResize:)
	                                             name:NSWindowWillStartLiveResizeNotification
	                                           object:nil];
	[[NSNotificationCenter defaultCenter] addObserver:[ResizeTrackingHelper class]
	                                         selector:@selector(windowDidEndLiveResize:)
	                                             name:NSWindowDidEndLiveResizeNotification
	                                           object:nil];
}
#endif
