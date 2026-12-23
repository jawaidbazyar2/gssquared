# GSSquared v1.2.0

I'm pleased to announce the release of **GSSquared 1.2.0**.

GSSquared is an Apple II series computer emulator. With 1.2 you can put IIgs graphics over live video, run two monitors side by side, and share files between your Mac and ProDOS 8.

* **Supported machines** include the Apple ][, ][ Plus, //e, Enhanced //e, Enhanced //e with 65816 and Super Hires video, and Apple IIgs ROM 01 and ROM 03.
* **Pre-built binaries** are available for macOS (Intel and Apple Silicon), Windows 10+ and Linux (AppImage). You can also [run GSSquared in your browser](https://gssquared.net/live).
* **Find Apple II Software** takes you directly to [arQyv](https://arqyv.net).

## Video

* **Apple IIgs Video Overlay Card.** Use Apple VideoMix to put titles and graphics over live video from a camera or capture device. On the desktop versions, put the card in slot 3, select your camera under **F4 → Connections → Video Overlay Card** and turn on mixing in VideoMix. The card's 640x400 mode doesn't support overlay.
* **Two monitors.** Choose **Display → Card Monitor → Separate** to see the regular IIgs screen alongside the Video Overlay Card output. This works with the Videx VideoTerm too, so you can have 40 and 80 columns on screen at the same time. One real monitor will do!
* **Adjust Picture.** The knobs are under **Display → Adjust Picture…**. Adjust the size and position of the picture on any monitor, plus hue and saturation on composite monitors. GSSquared remembers your settings.

## File sharing and hard drives

* **ProDOS 8 file sharing (macOS).** On an Enhanced //e or IIgs with BazFast 3 in slot 7, you can now save an Applesoft program directly to your Mac. There's nothing to install on your ProDOS disk.
  * Check the shared folder under **F4 → Connections → Host Folder**. Boot ProDOS 8 (2.4.3 for example) and try `CATALOG /HOST` from BASIC.SYSTEM.
  * With a program in memory, type `SAVE /HOST/HELLO`. You'll see HELLO in the Mac Finder. Boot another ProDOS disk and `LOAD /HOST/HELLO` will get it back.
  * **ProDOS 8 and GS/OS can both change or delete files in the shared folder by default.** You can set either one to Read Only or turn it off independently. The GS/OS Host FST also works on Windows and Linux.
* **Faster GS/OS file access.** A new native GS/OS BazFast driver reads and writes multiple blocks at a time. Choose **File → Mount Drivers**, run the installer on GS2.Drivers, select **BazFast Driver** and restart GS/OS.
* **Mount several hard drives at once.** Click an empty BazFast drive and select the disk images (multiple) you want. They mount in filename order. Click the same drive to eject them all.
* **8 or 32 SmartPort units.** Use 32 for large GS/OS setups. If a ProDOS 8 program needs a slot and drive number for `/HOST`, choose 8 under **F4 → Connections → BazFast 3** and reboot to make room in the ProDOS device table.

## Keyboards

* **International IIgs keyboards.** GSSquared now maps your keys for all supported languages in the IIgs Control Panel.
* **On-screen IIgs keyboard.** Choose **Settings → Keyboard → Show IIgs Keyboard** to see the original keyboard for that language. Keys light up as you type. You can also click a key to type it, or hold it down to repeat.
* **IIgs Control Panel.** If your computer intercepts Control-Open Apple-Escape, use **Machine → Control Panel**.
* **//e Backspace.** Prefer the Delete key to work like the left arrow key on a //e? Turn on **Settings → Keyboard → Delete as Backspace**.

## Floppies

* **WOZ 2.1 flux tracks.** If you have a copy-protected disk image containing flux tracks that wouldn't boot before, give it another try. Images with flux tracks are read only.
* **Beach-Head II** now gets past the copy protection check on track 18. It turns out GSSquared was playing back WOZ images about 2% too fast on an NTSC Apple II.
* **3.5" drives** now give programs more accurate motor speed and head position information, even while the disk is coasting to a stop.
* **Disk image selection** remembers where you left off, even when you're putting the next disk in a different drive.

## Speed and other improvements

* **Ludicrous Speed** is now multiple times faster. I spent several days speeding up the CPU, all on account of a two-line Applesoft program that draws a Thanksgiving turkey in Hires! On my Mac Mini M4, I get emulated speeds of 400MHz to 500MHz on both IIe and IIgs.
* **Pause** no longer uses 100% of a CPU.
* **IIgs video.** Software can now switch between 50 Hz PAL and 60 Hz NTSC timing. I also fixed several display problems with programs that switch video modes partway across a scan line. The No Hard Feelings demo intro, XMas Demo, GS<>IRC and more now all render with correct display skewing.
* **HyperCard IIgs.** The mouse now points where it should in the Color.Gallery stack and other programs that mix 320 and 640 mode.
* **Ensoniq stereo.** In MIDI Synth and NinjaTrackerPlus the sound no longer jumps to the center every time one channel goes quiet for a moment. Thanks to Geoff Pursell for this fix and for his work on the Linux builds.

## Debugger

* **Single stepping.** See the effect of each instruction on the screen without advancing the video scanner a whole frame.
* **Raster breakpoints.** Stop when the beam reaches the part of the screen you're interested in. Turn on **Scanner** in the Trace window to watch the new picture being drawn over a dimmed copy of the previous frame.
* **Python scripts** can now move and click the mouse, grab a PNG of the Apple II screen and save changes to a floppy image. Thanks to Matt Jenkins for adding mouse events to the debug protocol.
