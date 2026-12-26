# Host FST

Host FST lets GS/OS on an Apple IIgs see a folder on your real computer as a GS/OS volume named **`:Host`** (also `/Host`). Copy files between the host and the emulated machine without packing them into a disk image first.

Host FST is built into every Apple IIgs configuration in GSSquared (ROM 01 and ROM 03). It is **not** a slot card.

## One-time setup: install the drivers into GS/OS

You only need to do this once per GS/OS boot volume (or after you rebuild that System folder).

1. Boot **GS/OS** on an Apple IIgs config that has **BazFast** available.
2. Choose **File → Mount Drivers**.  
   That mounts the write-protected `/GS2.DRIVERS` volume on an empty BazFast drive.  
   (Grayed out if there is no BazFast, emulation is not running, or every BazFast icon already has media — free a drive and try again.)
3. Run **Installer** on `/GS2.DRIVERS`. It has options to install the [BazFast driver](BazFastDriver.md), **Host FST**, **Marinetti**, and **Uthernet II** drivers. Select **Host FST** (and the others if you want TCP/IP — see [Uthernet II](Cards_UthernetII.md)).
4. Restart GS/OS (or otherwise let it load the new FST/driver) so Host FST becomes active.
5. You can uncheck **File → Mount Drivers** when you no longer need the drivers volume mounted.

## Choose the host-side folder

1. With the IIgs running, open **F4 → Connections → Host Folder**.
2. Check the displayed path. The default is `Documents/GS2HostFiles`. GSSquared keeps any folder you previously selected. Click the path to choose a different folder.
3. In the **GS/OS** row, choose **Read Only** to let programs read files without changing them, **Read/Write** to allow changes, or **Off** to take the volume offline.

**Read/Write is the default.** Guest programs can overwrite or delete real files. The folder and access settings apply across machines. On macOS, [ProDOS 8](ProdosHostFiles.md) uses the same folder as `/HOST` with its own access setting, also **Read/Write** by default. Turning off GS/OS access leaves the ProDOS 8 setting unchanged.

On Windows and Linux, the access selector applies only to GS/OS. Launching BASIC.SYSTEM from GS/OS switches to ProDOS 8, where the shared folder is unavailable on those hosts.

Changing the host folder while GS/OS is running remounts `:Host` to the new path.

## Using `:Host`

After the FST is installed and loaded, the shared folder appears in the GS/OS Finder (and to apps) as **`:Host`**. Copy files to and from it like any other volume.

## Notes

- Requires an **Apple IIgs** platform and **GS/OS** (not plain ProDOS 8 on a //e).
- On **Windows**, Host FST stores ProDOS type/auxtype, Finder info, and resource forks in NTFS Alternate Data Streams (`:AFP_AfpInfo` and `:AFP_Resource`, the same convention as CiderPress and Services for Macintosh). Use an **NTFS** folder; FAT/exFAT and some network shares will not keep that metadata.
- The **Host Folder** picker is not available in the [GSSquared Live!](Web.md).
- Mount Drivers only supplies the installer disk; you use it to install the drivers/FST on each bootable GS/OS volume you use.

## Related

- [Storage & Disks](Storage.md) — BazFast, Mount Drivers overview
- [OSD / Control Panel](OSD.md)
- [Menus](Menus.md)
- [Play in the browser](Web.md) — no Host Folder picker
- [Host FST resource forks: Native vs AppleDouble](HostFST_AD.md) — Linux gaps, ADS vs xattr, proposed sidecar toggle
