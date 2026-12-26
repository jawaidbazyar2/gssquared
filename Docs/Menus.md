# Menus

GSSquared provides a top menu bar appropriate to your platform: a native menu bar on macOS, an in-window menu bar on Windows, Linux and Web.

Saving a machine configuration is done from the [config editor](ConfigEditor.md) (**Save** / **Save As**), not from the File menu. To launch a saved `.gs2`, `.gs2pack`, or `… Settings.txt` without editing it, use **File → Launch Config…** or a [System Select](Select.md) tile. A pack is a config plus its disk images; see [GS2 Packs](Gs2Pack.md).

On Linux, several File items appear only when they apply: **Launch Config…** and **Quit** at System Select; **Drives**, **Mount Drivers**, **Save to Collection**, **Save Screenshot**, and **Close Emulation** while a machine is running.

### File
  * Launch Config… (only when the machine is off)
  * New Disk Image
    * 5.25 Unformatted
    * 5.25 Formatted DOS 3.3
    * 5.25 Formatted ProDOS
    * 3.5 Formatted ProDOS
    * 32M HD Unformatted
    * 32M HD Formatted ProDOS
  * Drives (only when a machine is running)
    * Slot 6, Drive 1 — …
    * Slot 6, Drive 2 — …
    * (one item per mounted or empty drive)
  * Mount Drivers
  * Save to Collection
  * Save Screenshot
  * Close Emulation (when a machine is running)
  * Quit

**Launch Config…** picks a `.gs2`, a `.gs2pack`, or `… Settings.txt` and boots it immediately (System Select only). See [Selecting a System](Select.md) and [GS2 Packs](Gs2Pack.md).

**New Disk Image** opens a save dialog and writes a blank image to the chosen path. It does not mount the file — use **File → Drives**, the Control Panel, or drag-and-drop afterwards. Floppy types copy a shipped `.woz` template; **32M HD Unformatted** creates a 32M file of zeros (`.hdv`), and **32M HD Formatted ProDOS** creates the same file with an empty ProDOS volume already on it. Available whether or not a machine is running. See [Blank Disk Images](BlankFloppy.md).

**Drives** is a dynamic per-drive list. Choose a drive to mount or unmount an image the same way as the Control Panel. See [Storage](Storage.md).

**Mount Drivers** is a checkable item that mounts or unmounts the built-in `/GS2.DRIVERS` volume on BazFast (write-protected). Grayed out when BazFast is not in the current machine. The installer on that disk has options to install the [BazFast driver](BazFastDriver.md), **Host FST**, **Marinetti**, and **Uthernet II**. See [Host FST](HostFST.md) and [Uthernet II](Cards_UthernetII.md).

**Save to Collection** rewrites the running `.gs2pack` and uploads that file to arQyv. It is available only while a Collection title that can be saved is running. The machine keeps running. See [Arqyv Integration](Arqyv.md).

**Save Screenshot** writes the current display (with borders) to a PNG on your Desktop, named like `GS2 Screenshot YYYY-MM-DD HH.MM.SS.png`. Shortcut: Shift+PrintScreen. Only one screenshot write can be in progress at a time.

**Close Emulation** powers off the virtual machine and returns to System Select. On Windows, Quit is grayed out while a machine is running — use Close Emulation first. On macOS and Linux, Quit is available in both states. Dirty floppy images prompt to save or discard unless you launched with [`--no-quit-confirm`](CommandLine.md).

**Quit** exits the application.

### Edit
  * Copy Screen
  * Paste Text

Copy Screen copies the current display - with borders - into your computer's copy/paste buffer, where you can easily paste it into documents, Slack, Facebook, Twitter, etc. Shortcut: PrintScreen.

Paste Text pastes text from your computer’s clipboard into the emulated Apple, as if you were typing it. Works on II / IIe and on IIgs ADB: characters are injected one per frame so the guest can keep up. Shortcut: Shift+Insert. Reset or a keyboard flush aborts an in-progress paste.

### Machine
  * Reset
  * Restart
  * Control Panel (Ctrl-Open Apple-Esc)
  * Pause / Resume
  * ---
  * Capture Mouse

Reset issues a Ctrl-RESET to the Apple.
Restart issues a Ctrl-OA-RESET to the Apple (also works on II+, even though a real II+ has no Open-Apple on the game port).

On the IIgs, **Machine → Control Panel** sends **Control–Open Apple–Escape** even if your computer intercepts that shortcut. **F4** opens GSSquared’s own [Control Panel](OSD.md).

Pause / Resume will pause the emulator, and then resume it.
Capture Mouse - see [Using a Mouse](Mouse.md)

### Settings
  * Speed
    * 1.0 MHz
    * 2.8 MHz
    * 7.1 MHz
    * 14.3 MHz
  * Game Controller
    * Joystick - Gamepad
    * Joystick - Mouse
    * Sirius / Atari Joyport
    * Joyport Controller Select
      * Left
      * Center
      * Right
    * Disconnected When No Gamepad
  * Mockingboard
    * Mono Helper
    * Timbre
      * Square
      * Soft Square
      * Warm Sine
      * Organ
      * Sawtooth
  * Keyboard
    * Command = Open Apple
    * Alt = Open Apple
    * Left Option = Open Apple
    * Delete as Backspace
    * Show IIgs Keyboard
  * Debug
    * CPU Trace
    * Write Trace File on Exit
  * Sleep / Busy Wait
  * Pause when Minimized
  * Right Mouse Button Accelerate
  * Second Sight (with the card in the machine)
    * Firmware: 1.4-BEEF (original) / 1.5-CBFC / 2.0-3277
    * Lattice chip: Original (BE8C) / v2.0 (BBB1)
    * INT0 pull-up: None (stock card) / Added (card modification)

**Speed** sets the host CPU throttle. **Ludicrous / Unlimited** (video still runs at about 1 MHz so speaker, Ensoniq, and disks keep working) is not in this submenu — use **F9**, the Control Panel speed row, or the hover speed button. See [On-Screen Display](OSD.md) and [Command Line](CommandLine.md).

**Joyport Controller Select** emulates the physical Left / Center / Right switch on a Sirius Joyport. Center (default) lets software pick joystick 1 vs 2 with Annunciator 0. The submenu is available only in Joyport mode. See [Joysticks](Joysticks.md).

**Disconnected When No Gamepad** — when checked, paddle/button lines float as if no joystick were plugged in. When unchecked (default), an absent gamepad still reports a centered stick so software like Total Replay keeps joystick titles visible. See [Joysticks](Joysticks.md).

**Mockingboard** is available while a machine is running. **Mono Helper** decorrelates the right channel so certain Mockingboard sounds don't interfere with each other. **Timbre** chooses the "voice": **Square** is the default; the others (Soft Square, Warm Sine, Organ, Sawtooth) are "reimaginings" of Mockingboard sound. See [Mockingboard](Cards_Mockingboard.md).

**Keyboard** lets you choose the host keys for Open Apple and Closed Apple. These layouts are available even when no machine is running. **Delete as Backspace** is available only while emulating an Apple IIe model. It makes Backspace act like Left Arrow. On a IIgs, **Show IIgs Keyboard** opens a clickable keyboard that follows the language selected in the IIgs Control Panel. See [Using a Keyboard](KeyboardShortcuts.md).

**Second Sight** selects the firmware and Lattice chip for **Second Sight (with Z180)**. The menu shows only when the machine has that card. The choices are remembered in app settings and applied at power-on or **Machine → Restart**. Every firmware/chip pairing is selectable. Changing firmware leaves the chip choice intact. Defaults are 1.4-BEEF (original) and Original (BE8C). **INT0 pull-up** adds a card modification that lets the VGA retrace interrupt reach the Z180; the default is the stock card. See [Second Sight](Cards_SecondSight.md).

**Debug → CPU Trace** enables or disables CPU instruction trace recording into the ring buffer (on by default). Toggling it here updates the live machine (if running) and saves the default in `system_settings.toml` (`debug.cpu_trace`). You can still toggle tracing temporarily inside the debugger window with **T**.

**Debug → Write Trace File on Exit** controls whether `gssquared-trace.bin` is written to your documents folder when closing emulation or exiting (off by default, stored in `system_settings.toml` as `debug.save_trace_on_exit`).

**Sleep / Busy Wait** — when checked, the emulator sleeps between frames instead of busy-waiting (lower host CPU). Same as the [`-s`](CommandLine.md) flag. When the emulator and debugger windows are both unfocused, GSSquared sleeps between frames anyway, so an idle window does not spin the host CPU.

**Pause when Minimized** — when checked, the guest pauses while the main window is minimized (dock / taskbar). A focused debugger window still counts as being in the app. Off by default; stored in `system_settings.toml`.

**Right Mouse Button Accelerate** — hold the right mouse button to run at a faster CPU speed (same idea as the INS accelerate path). See [Using a Mouse](Mouse.md).

Drive seek/activity sounds play in stereo (drive 1 toward the left, drive 2 toward the right). On the IIgs, Ensoniq DOC output is stereo when the guest software uses stereo; mono titles play on both speakers. There is no Sound menu and no user master-volume or FX on/off toggle.

### Display
  * Monitor
    * Composite
    * GS RGB
    * GS Composite
    * Monochrome - Green
    * Monochrome - Amber
    * Monochrome - White
  * Adjust Picture…
  * Card Monitor
    * Primary
    * Separate
  * Scaling
    * Smooth
    * Sharp
  * HUD
    * Stats
    * Drives
  * Full Screen
  * Second Sight Text
  * Shadow Mask
  * Phosphor Persistence
  * Second Sight (with the card in the machine)
    * Monitor
      * VGA CRT
      * VGA LCD
      * AppleColor RGB
    * View
      * IIgs monitor
      * Second Sight monitor
      * Both

**HUD → Stats** toggles the small performance/stats overlay (off by default).  
**HUD → Drives** toggles the drive-activity strip at the bottom of the screen (on by default).  
Both are useful when recording video and you want a clean picture. Preferences are remembered in app settings.

**GS Composite** (IIgs only) shows IIgs RGB through a composite encoder, like a real GS on an AppleColor composite monitor. **F2** skips it on II / //e. See [Displays](Displays.md).

**Adjust Picture…** changes size and position on every monitor and hue and saturation on composite monitors. GSSquared remembers the settings.

**Card Monitor** puts Videx or Video Overlay Card output in the main window (**Primary**) or a [second window](Displays.md#two-monitors) (**Separate**).

**Scaling → Smooth / Sharp** is how Apple II dots are upscaled to the window (**F5** toggles). Smooth is a little more analog; Sharp is square pixels.

**Second Sight Text** (IIgs with the simulated Second Sight card) renders Apple II 40/80-column text through the card’s VGA path. Grayed out if the current machine has no Second Sight. See [Second Sight](Cards_SecondSight.md) and [Displays](Displays.md).  
**Shadow Mask** applies a GPU CRT effect. Shortcut: **F7**. Available on macOS, Windows, and Linux. Same as the [`-g`](CommandLine.md) flag at boot. With **Second Sight (with Z180)** it also adds scanlines to the card's picture, in the web build too.  
**Phosphor Persistence** keeps a short glow on green / amber / white monitors. On by default when the GPU decoder is available. See [Displays](Displays.md).

**Second Sight → Monitor → VGA CRT / VGA LCD / AppleColor RGB** selects the monitor attached to **Second Sight (with Z180)**. AppleColor RGB is the default. VGA LCD is a current LCD monitor on the VGA cable; the web build shows it only with a hardware GPU. The ROM reads the monitor sense at each card mode change. A change of cable takes effect at the next card mode change; **Machine → Restart** shows it at once.

**Second Sight → View → IIgs monitor / Second Sight monitor / Both** selects the main-window picture or shows both independent outputs. Native builds use a separate card window for both; the browser shows them side by side. **F11** cycles the three choices. Both is the default. On a IIe the first choice is **IIe monitor**. The menu shows only when the machine has Second Sight (with Z180), and the choices are remembered in app settings. See [Second Sight](Cards_SecondSight.md).

Hover speed and display widgets appear automatically when the mouse is over the window and is not captured. There is no Hover Enable menu item. See [On-Screen Display](OSD.md).

### Debug

There is no Debug menu on the native menu bar. Open the debugger with **F10** or the hover **Debug** button.

See [Using the Debugger](UsingTheDebugger.md) for the full guide (panes, monitor commands, breakpoints, video views, and workflows).

  * **F10** or the hover **Debug** button — show/hide the debugger window
  * **Settings → Debug → CPU Trace** — enable/disable instruction trace recording (on by default)
  * **Settings → Debug → Write Trace File on Exit** — save `gssquared-trace.bin` in your documents folder on exit (off by default)

Menu items for Save Trace / Load Symbols / Save Symbols are planned; use monitor commands (`trsave`, `sload`, `sclear`, `slookup`) and the automatic trace save on quit for now.

### Docs
  * Check For Updates
  * Online Documentation
  * Find Apple II Software
  * Donate

**Find Apple II Software** opens [arQyv](https://arqyv.net) in your browser. See [Playing a Collection title](Arqyv.md).

**Check For Updates** opens the gssquared.net updates page for this version, build, and platform so you can download a newer package. **Online Documentation** opens the GSSquared user docs in your browser. **Donate** opens the project donation page. If a newer desktop release is available, System Select may also show **Click to get new version** under + New / Launch / Edit... — same HTML page.
