# Storage & Disks

GS2 supports the following virtual disk media formats:

| File Type | Sizes | Description |
|--|--|--|
| .do / .po | 140K | DOS33 or ProDOS ordered |
| .dsk | 140K | DOS33 ordered |
| .nib | 140K | Read only Nibblized 5.25" |
| .2mg | 140K, 800K | 5.25 and 3.5 |
| .woz 1.0 | 140K, 800K | 5.25 and 3.5 |
| .woz 2.0 | 140K, 800K | 5.25 and 3.5 |
| .woz 2.1 | 140K, 800K | Images containing flux tracks mount read-only, including their bitstream tracks. Bitstream-only images retain normal write support. |
| .hdv, .img, .hda | any | Can be any size, raw block device. * |
| .iso | any | CD-ROM dump: raw 512-byte blocks, always write-protected * |
| .pmap | any .2mg, .hdv, .img, .hda, .po, .iso | "Partition Map" to mount multiple hard drive images at once |

* If the image has an Apple Partition Map, BazFast mounts each ProDOS and HFS partition as its own SmartPort unit 

A `.gs2pack` is a container that holds a machine config together with disk images in the formats above. See [GS2 Packs](Gs2Pack.md).

Woz format is the heart of GS2 floppy emulation. GS2 supports copy-protected 5.25 and 3.5 disks in WOZ 1.0 and 2.0, including weak bits and spiral tracks. **Half- and quarter-track seeks on 5.25″ are supported**. Cassette tape load/save is [intentionally omitted](Unimplemented.md).

## Creating a blank image

**File → New Disk Image** writes a new file via the system save dialog. It does **not** mount the image.

| Menu item | Typical use |
|---|---|
| 5.25 Unformatted | Format from DOS / ProDOS / a copier |
| 5.25 Formatted DOS 3.3 | Immediate DOS 3.3 data disk |
| 5.25 Formatted ProDOS | Immediate ProDOS 5.25″ volume |
| 3.5 Formatted ProDOS | Immediate ProDOS 800K volume |
| 32M HD Unformatted | Raw 32M image, for formatting as HFS or another filesystem from GS/OS |
| 32M HD Formatted ProDOS | Immediate 32M ProDOS volume on BazFast |

Full walkthrough: [Blank Disk Images](BlankFloppy.md).

## Mounting disks

There are several ways to mount disks depending on your preference.

### Control Panel

Open the Control Panel - F4 or the OSD Button.

Click a disk drive that you want to mount a disk on. If a disk is already mounted there, clicking will unmount that disk.

If the disk is a 5.25 and has been modified, you will be asked if you want to Save or Discard changes, or Cancel the unmount.

Click an empty drive to open the file picker. GSSquared remembers the last image across drives. Your operating system determines whether the picker highlights that file.

On macOS, Windows, and Linux, you can select several images at once for an empty BazFast icon. GSSquared mounts them in alphabetical order by filename, ignoring case. Each image gets its own SmartPort unit, and clicking the icon again ejects the whole group. Partition maps keep their internal order.

If the disk image is not compatible with that drive, you will see an error at the top of the screen.

Once done, Close the OSD (F4 again or the OSD Button).

### Menus

You can choose a storage device from the menu (**File → Drives**), and mount/unmount images to the device the same as above.

### Drag and Drop

If you drag a file from your operating system Finder / Explorer / Linuxything on top of GS2, the Control Panel will automatically open, and then you can drag the disk image on top of the drive you want to mount on.

In the [browser build](Web.md), mounts use a file picker or drag-drop into an in-memory filesystem. They are **not saved across a page reload**.

### Mount Drivers

**File → Mount Drivers** mounts GSSquared’s built-in drivers disk (`/GS2.DRIVERS`) onto an empty BazFast drive. Check the menu item to mount; uncheck it to unmount that same drive.

The image is write-protected. Run the installer on that volume; it has options to install **[BazFast Driver](BazFastDriver.md)**, **Host FST**, **Marinetti**, and **Uthernet II**. See [Host FST](HostFST.md) and [Uthernet II](Cards_UthernetII.md). The menu item is grayed out if the current machine has no BazFast card, or if emulation is not running. If all six BazFast icons already have media mounted, Mount Drivers does nothing until you free a drive.

## Controllers

* **Disk II** (`disk_ii`) — expansion card, typically slot 6, two 5.25″ drives. You can install more than one controller. See the 5.25″ notes below.
* **IWM** (Integrated Woz Machine) — built into Apple IIgs platforms (not a slot card). Provides 5.25″ and 3.5″ (800K) drives. The HUD / Control Panel drive icons are the IIgs AppleDisk set.
* **BazFast** (`bazfast3`) — SmartPort block storage, up to six drive icons. See below.
* **`prodos_block` / `prodos_block2`** — older generic ProDOS block cards. Deprecated; use BazFast for new configs.

## Drive-specific details:

* 5.25" Drives

You can mount any exactly 140K disk image to a 5.25" drive. Changes written to these drives are held in memory until you unmount them. At that time the system will ask if you want to save changes back to the original disk image file.

Because .nib format loses information about which FF nybbles are 10-bit sync bytes and which are regular data bytes, it is not possible to safely/accurately convert .nib to .woz. We can load them, however, we cannot write them. So they are mounted readonly (write protected).

Bare read-only NIB images also lack a physical track map. For compatibility
with AppleWin, GSSquared reads the nearest whole track, choosing the lower
track on an exact half-track tie. Quarter-track index `q` maps to
`(q + 1) / 4` using integer division while the result is in 0–34.
This convention applies only to bare NIB imports. Native WOZ maps, including
empty positions, remain authoritative.

In [#268](https://github.com/jawaidbazyar2/gssquared/issues/268), the F-15
Strike Eagle NIB loader read the latch 2,636 times at 33.5 before failing
on an empty position. Mapping 33.5 to track 33 let it continue to 34.
The [Arqyv rev. 1 WOZ](https://arqyv.net/titles/f-15-strike-eagle) leaves
33.5 empty and its loader crosses that position without polling the latch.
The two images exercise different boot sequences.

* 3.5" Drives

You can mount any 800K image onto a 3.5 drive. As with a 5.25 floppy, changes are held in memory until you unmount, and you'll be asked then if you want to save changes back to the original disk image file.


* BazFast

BazFast is a SmartPort hard drive device — mount 512-byte block images **800K or larger**. 140K images are refused (ProDOS treats that size as a Disk II); put those on a 5.25" drive. The same host file cannot be mounted twice.

BazFast transfers data into the emulated machine using a kind of "Super DMA" that takes no processor cycles. The optional GS/OS driver batches contiguous reads and writes into one card request. Install it with **File → Mount Drivers** and restart GS/OS.

BazFast has six drive icons. Each mounted image or recognized partition gets its own SmartPort unit number, up to 32 units across the six icons. The maximum volume size is 32 MB under ProDOS 8 and 2 GiB under GS/OS.

Choose **F4 → Connections → BazFast 3 → SmartPort units** and reboot the guest to rescan devices. The default is **32** on the IIgs and **8** elsewhere. Choosing a value [overrides the default for all machines](ConfigFiles.md#bazfast-smartport-units).

* Choose **32** for GS/OS to see units beyond the first eight.
* On macOS, choose **8** to leave room for a `/HOST` slot and drive on a stock IIgs running ProDOS 2.4.3. This keeps all images mounted but limits discovery to the first eight units.

Unlike the other drive types that *replace* any existing image when mounting a new one, BazFast is additive - if you drag a new image over a device that has a mount, the new image is ADDED to the images there.

Clicking on a BazFast drive that has images mounted, will unmount -all- the images under that icon.

In addition to .hdv, .2mg, .po, .img, .hda, BazFast can mount a .pmap file. .pmap is a text file that contains a list of filenames of image files. For example:

wita2gs.pmap:
```
A_Boot.po
B_Action Games.hdv
C_Adventure and Sim Games.hdv
D_Board Games and RPGs.hdv
E_Sports and Unreleased Games.hdv
F_Demos.hdv
G_Games with Path Mods.hdv
```

If you mount this pmap on a BazFast device, all 7 images will be mounted at once, a big time-saver for those with complex setups, multi-disk collections like What Is the AppleIIgs or Golden Orchard.

BazFast also understands **Apple Partition Map** (APM) images — the on-disk partition scheme used on many 1990s Macintosh / Apple IIgs CD-ROMs and some hard disks such as BlueSCSI images. Mounting an APM `.iso` (or an APM `.hdv` / `.img` / `.hda`) on a BazFast icon expands each `Apple_PRODOS` and `Apple_HFS` partition into its own SmartPort unit, the same way a `.pmap` expands a list of files. Driver, free-space, and partition-map entries are skipped. `.iso` images are always mounted write-protected. They are identified as CD-ROM on the host, but BazFast still reports SmartPort device type `$02` (hard disk) - and GS/OS shows the hard drive icon. This is a GS/OS-SmartPort limitation. A plain ISO 9660 disc with no APM is mounted as a single block device (GS/OS already has an ISO 9660 FST). An APM image that contains no ProDOS or HFS partitions is refused.

## ProDOS 8 host files

**macOS only.** Windows and Linux support [GS/OS Host FST](HostFST.md) on the IIgs. ProDOS 8 cannot access the shared folder on those platforms, even when launched from GS/OS.

On macOS with an enhanced IIe or IIgs and BazFast 3 in slot 7, open **F4 → Connections → Host Folder**. Check the path and access mode before starting guest software. **Read/Write** lets programs change or delete host files. Choose **Read Only** to protect them. Boot a [supported ProDOS 8 version](ProdosHostFiles.md#kernel-recognition) and type `CATALOG /HOST` in BASIC.SYSTEM. See [ProDOS 8 host files](ProdosHostFiles.md) for examples.

## Host FST

Host FST shares a folder on your real computer with GS/OS as the **`:Host`** volume. Full setup (Mount Drivers, run the installer and choose **Host FST**, and the Control Panel Connections **Host Folder** section) is in [Host FST](HostFST.md).

## Write-protection

If the disk image permission in the host operating system is Read-Only (i.e., writes not allowed) then the image will be mounted into GS2 as Write Protected.

## Floppy Emulation Speeds

In a real Apple II or IIe or IIgs, the 5.25 Floppy disk is clocked to the I/O bus clock - exactly 1.0205MHz no matter what.

In GS2, however, in Apple II / IIe mode, the Floppy disk is clocked to the CPU clock, even if you have the CPU speed set to 2.8, 7.1, or 14.3MHz. This allows us to accelerate floppy reads/writes safely. This is especially useful with the right-mouse or INS "accelerate" mode.

In IIgs mode, the Floppy disk is clocked to the bus clock - always 1MHz. This is because the IIgs speed-shifts on its own. Don't worry, the 5.25 and 3.5 floppies still perform quite well, because lots of the floppy processing on a IIgs can happen at the fast CPU speed.


## Some Notes about Disk Formats

Whatever disk image format you mount, GS2 will always write back to the same format on disk - it does not convert your disk images, but assumes you want to update / keep the same format.

Floppy disk drives always convert whatever format is used on disk, to Woz format *internally*. This is so the virtual floppy disk always operates exactly the same way in the emulator. But when you unmount and choose to Save changes, GS2 converts the internal Woz format back to whatever format you had on the disk. GS2 thus cannot be used to convert other formats to Woz or vice-versa.

If you want to convert a file from a block format to Woz format or vice-versa, use a program like CiderPress2, or AppleSauce.
