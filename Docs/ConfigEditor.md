# Creating Custom System Configs

GSSquared lets you build and save your own system configurations — which Apple II model, which cards are in which slots, which disk images to mount at launch, and what is attached to serial/parallel ports.

Saved configs are `.gs2` files. You can also open community profile packs that use `… Settings.txt` files. For hand-editing the file format itself, see [Writing Config Files Manually](ConfigFiles.md).

## From the System Select screen

When you start GSSquared, you see **Choose your retro experience** with the built-in system tiles (including IIgs ROM 01 and ROM 03), recent custom configs, plus:

* **+** — create a new custom config from scratch. Opens the config editor with a default Enhanced //e setup you can change.
* **Edit...** — open an existing config file (`.gs2` or `… Settings.txt`) and load it into the editor so you can change it and save.
* **Recent profile tile** — click boots it. Right-click, or Cmd-click / Alt-click, opens that profile in the editor (same as **Edit...** after picking the file). Hover the tile for a reminder. A `.gs2pack` tile only launches.

Hover the **+** or **Edit…** tile to see a short description at the bottom of the screen.

## Launch Config… (menu)

From the System Select screen, use **File → Launch Config…**.

Pick a `.gs2`, a `.gs2pack`, or `… Settings.txt` file. Unlike **Edit...**, this loads the config and boots it immediately — it does not open the editor. A `.gs2pack` is a machine plus its disks in one file; see [GS2 Packs](Gs2Pack.md). **Edit...** does not open a pack. The file dialog starts in `Documents/GSSquared/` (where shipped examples are copied on first run).

Launch Config is only available when the machine is off (at the System Select screen).

## Double-click a `.gs2` file

On macOS, `.gs2` files are associated with GSSquared. Double-click one in Finder (or use Open With → GSSquared). On Windows, double-click starts GSSquared with the path on the command line; a second click while the app is already running starts **another** instance.

* If the System Select screen is showing, GSSquared loads that config and launches it.
* If emulation is already running, a prompt asks whether to stop the current machine and launch the new config. Cancel keeps the current machine. Launch saves any dirty disks, then boots the new profile.

You can also drag a `.gs2` (or `… Settings.txt`) onto the GSSquared window while at System Select — same result as launching it.

File types, Finder icons, and the `gssquared:` pack URL are specified in [File types and URL protocols](ProtocolHandlers.md).

## Open With… for `Settings.txt` files

Community profile packs (arqyv / A2Fusion) ship as folders with disk images and one or more files named like `Something Settings.txt`.

These are not double-click associated the way `.gs2` is (because we don't want to overload .txt files on your system). To open one:

1. Right-click the `… Settings.txt` file.
2. Choose **Open With → GSSquared**.

GSSquared loads the profile and boots it, the same as Launch Config. You can also use Launch Config or **Edit...** and pick the Settings file from the file dialog.

## Using the config editor

The editor title is **Edit System Configuration**. You can set:

* **Name** and **description** — shown on the badge / for your own reference.
* **Platform** — Apple II, II+, //e, Enhanced //e, IIgs ROM 01, IIgs ROM 03, etc.
* **Slots** — click a slot to pick which card goes there (or None). On a //e the first slot is labeled **Aux** (not 0); that is where [RamWorks](Cards_RamWorks.md) goes. Other card choices include Disk II, BazFast, [Mockingboard](Cards_Mockingboard.md), [Phasor](Cards_Phasor.md), [Uthernet II](Cards_UthernetII.md), [Super Serial](Cards_SuperSerial.md), [Apple Mouse](Cards_AppleMouse.md), [Parallel](Cards_Parallel.md), [Videx](Cards_Videx.md) (II/II+ slot 3), [clock cards](Cards_Clock.md), [VIDHD](Cards_VIDHD.md) (65816 //e), [Z-80 SoftCard](Cards_SoftCard.md), [Second Sight](Cards_SecondSight.md) (IIgs and enhanced //e), [Video Overlay Card](Cards_VOC.md) (IIgs slot 3), language card (slot 0 on II / II+), and Slinky memory expansion.
* **Storage (pre-mount)** — click a drive to choose a disk image that will be mounted when you later launch this config. Click again to clear it. Any valid disk image including .pmap (BazFast multi-image) can be "pre-mounted" this way.
* **Serial / Parallel** — click a port button and choose **None**, **File**, **Printer**, **Clipboard**, **Modem**, **Net Printer**, or a listed host serial port (serial jacks only). **Net Printer** asks for host and TCP port; the address is shown under the port button. See [Serial & Parallel Connections](SerialConnections.md).

Speed and Display controls on this screen are for preview only; they are **not saved** into the config file.

**Save** overwrites the current `.gs2` and skips the dialog. On a brand-new profile (and when editing a `Settings.txt`, which is not a `.gs2`), Save stays grayed out. **Save As** asks for a path. A new path mints a new machine `id` (IIgs BRAM is copied). A brand-new edit uses Save As to name the first file. This is configuration only — not a full CPU/RAM save state (that is planned). **Cancel** returns to System Select without saving.

After saving, use **Launch Config…**, double-click the `.gs2`, or Open With to run it. Recent configs also appear as tiles on System Select.

## Machine identity (BRAM)

Each `.gs2` file gets a stable **`id`** (UUID). On Apple IIgs configs, battery RAM / Control Panel NVRAM is stored in the `.gs2` (`bram`) and written when you close the machine. You normally do not need to edit `id` by hand; GSSquared assigns one when missing. See [Writing Config Files Manually](ConfigFiles.md#machine-identity-id).
