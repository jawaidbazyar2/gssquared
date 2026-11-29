# OSD - On-Screen Display

Aside from Menus, you can interact with the emulated system through a few On-Screen Display (OSD) elements:

* [Control Panel](#control-panel)
* [Hover controls](#hover-controls)
* [Disk Drive Status](#disk-drive-status)


## Control Panel

This is the "Control Panel" of the system.

To open, press **F4** or click the triangle tab that appears near the upper left corner of the display when the mouse is moving.

Inside the Control Panel, you can select:

### Display mode

NTSC, RGB, and three colors of monochrome. On an Apple IIgs, **Display → Monitor → GS Composite** (or **F2**) is the extra engine that encodes IIgs RGB as composite. The Control Panel color buttons do not include it.

### Speed

1 MHz, 2.8 MHz, 7.1 MHz, 14.3 MHz, 33.3 MHz, and TURBO (Ludicrous). TURBO uses the host-calibrated CPU rate. Video, audio, and disk timing continue to follow the normal emulated clocks. On Appletini, software can write `$01` to `$C074` to lock the CPU to 1 MHz and `$00` to restore the selected speed.

### Slots

Displays what virtual cards are present in slots.

If you are seeing the Control Panel from the System Select screen, it's because you asked to create or edit a System Config, and you will be able to change what is in the slots. Otherwise, it is display-only.

### Connections: Serial / Parallel / Host Folder

A row of cards for each serial or parallel port on the machine (IIgs built-in SCC, Super Serial, Parallel, etc.). Click a port card to attach **None**, **File**, **Printer**, **Clipboard**, **Modem**, **Net Printer**, or a listed host serial port. **Net Printer** shows the current host:port under the button. See [Serial & Parallel Connections](SerialConnections.md).

On Apple IIgs systems, a **Host Folder** card sits in the same section. Click the pencil to choose which real-computer directory is shared through Host FST (volume `:Host`). If you never pick a folder, GSSquared shares your **Documents** folder. Not available in the [browser build](Web.md). See [Host FST](HostFST.md).

### Disk Drives / Storage

Drive icons show slot, drive, and the mounted filename (if any).

* Click an **empty** drive to open a file picker and mount an image.
* Click a **mounted** floppy to unmount. If the image has buffered writes, you are asked to Save, Discard, or Cancel.
* Drag a disk image onto the window: the Control Panel opens so you can drop the file on the drive you want.

See [Storage](Storage.md) for formats, write-back, BazFast, and errors.


## Hover controls

When the mouse is over the main window and is **not** captured, a strip of face buttons fades in on the left:

| Button | Action |
|--------|--------|
| **RESET** | Same as Machine → Reset (Ctrl-Reset) |
| **Capture** | Capture the mouse for guest pointer software |
| **Debug** | Open the debugger window (same as **F10**) |
| **Speed** | Shows the current throttle (`1.0`, `2.8`, `7.1`, `14.3`, `33.3`, or `TURBO`). Click to open a picker. |
| **Display** | Opens a picker for Composite / RGB / mono. The button accent follows the current monitor. **GS Composite** is on the Display menu / **F2**, not this picker. |

The strip hides automatically when **Capture Mouse** is on, so you do not click buttons while using mouse-aware software. There is no Display → Hover Enable menu; the strip appears whenever hover is possible.

The triangle **Control Panel** tab (upper left) is separate from this strip.

## Disk Drive Status

When the Control Panel is not open, if disk drives are active, they will be displayed at the bottom of the screen, indicating slot, drive, track number, and disk image filename if an image is present.

You can hide this strip with **Display → HUD → Drives**. The stats overlay (if enabled) is toggled with **Display → HUD → Stats**. See [Menus](Menus.md) and [Displays](Displays.md).
