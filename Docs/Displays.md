# Displays

GS2 provides a variety of display modes, emulations, and controls.

These are matters of personal preference, so you get to pick the one you like best!

Typically any mode / control can be used with any computer.


## Display Engines

GS2 supports four Apple II Display Engines:

* Composite / NTSC
* IIgs RGB
* **GS Composite** (Apple IIgs only)
* Monochrome (green, amber, or white)

You can use Composite, RGB, and Monochrome with any computer type. **GS Composite** is IIgs-only: it takes the IIgs RGB picture and encodes it as composite, the way a real GS looks on an AppleColor composite monitor. **F2** skips it on II / //e.

In the Control Panel, there are buttons to change the display engine — NTSC, RGB, and Monochrome — and buttons to change the Monochrome color (green, amber, white). **GS Composite** is on **Display → Monitor** (and **F2** on a IIgs). The hover color buttons do not include it yet.

Display engine can be selected by menu, from the Control Panel, from the hover Display picker (Composite / RGB / mono), or by pressing **F2** to cycle through the engines.

NTSC and GS Composite have additional controls for Hue (Color) and Saturation, just like real composite monitors. Horizontal and vertical size and position are also adjustable, on every display engine.

Open **Display → Adjust Picture…** (also on the hover **Display** flyout). Sliders sit on plates over the bezel: Hue and Saturation (Composite / GS Composite only), H/V position and size, **Reset**, and **Close**. Close, Escape, or choosing Adjust Picture again dismisses the overlay. Settings are remembered in app settings.

Reducing Saturation to 0.5 results in colors that are a little more subdued, similar to some other emulators and certain CRT monitors.
Reducing Saturation to 0 results in a grayscale (not monochrome) display.

Composite and monochrome decoding run on the GPU when one is available (macOS Metal, Windows D3D12, Linux Vulkan). The browser build and machines without that GPU path use the CPU decoder.

## Display Configuration

In the OSD, there are buttons to change the display engine - NTSC, RGB, and Monochrome. And, buttons to change the Monochrome color (green, amber, white).

* F2 cycles through the display engines (including GS Composite on a IIgs).  
* F5 toggles **Display → Scaling**: Smooth (a little more analog upscaling) and Sharp (square pixels).
* F3 toggles between Full-Screen and Windowed modes.

These are matters of personal preference, so you get to pick the one you like best.

## Shadow Mask (CRT effect)

**Display → Shadow Mask** turns on a CRT-style shadow-mask effect over the current picture.

The effect modifies the normal display output, applying a shadow mask and some other enhancements to attempt to emulate the way pixels appear on an 80s-era CRT display.

Available on macOS (Metal), Windows (D3D12), and Linux (Vulkan / SPIR-V). Works best on Retina / high-DPI displays but works pretty well on other monitors such as 27" e.g. 1440p (2560 x 1440).

Activate it with **Display → Shadow Mask**, or by pressing **F7**. The [`-g`](CommandLine.md) command-line flag enables it at boot.

With **Second Sight (with Z180)**, the same option adds scanlines to the card's picture, also in the web build. See [Second Sight with Z180](#second-sight-with-z180).

## Phosphor Persistence

**Display → Phosphor Persistence** (on by default when the GPU decoder is available) keeps a short glow from the previous frame on green, amber, and white monitors, like a real phosphor. Uncheck it for a perfectly sharp mono picture.

## Second Sight Text

If the current machine has the simulated **Second Sight** card, **Display → Second Sight Text** renders Apple II fullscreen 40- or 80-column text through the card’s VGA path, using an Apple-ified font from the Second Sight ROM. Graphics modes and Second Sight’s own VGA modes are unchanged.

The menu item is grayed out when no Second Sight card is present. The setting is remembered in app settings. See [Second Sight](Cards_SecondSight.md).

## Second Sight with Z180

Second Sight with Z180 has its own monitor output, separate from the Apple's display. **Display → Second Sight → Monitor → VGA CRT**, **VGA LCD** and **AppleColor RGB** (default) select its monitor. The ROM reads the monitor sense at each card mode change and offers different modes for VGA and AppleColor RGB. The choice of cable takes effect at the next card mode change; **Machine → Restart** shows it at once. VGA CRT and VGA LCD use the same cable, so a change between them shows at once.

**Display → Second Sight → View → IIgs monitor** (**IIe monitor** on a IIe), **Second Sight monitor**, and **Both** select one or both outputs. With one selected, the main window and full screen show that monitor. With both selected, the native app uses a separate card window; the browser shows both pictures side by side. **F11** cycles these three views. Both is the default.

The Apple's renderer runs normally every frame, independently of the card. The card monitor shows only its own VRAM and DAC output, including any Apple picture captured and mirrored by its firmware. Hiding either monitor does not stop it. Closing the separate card window selects **IIgs monitor**.

The **Second Sight** menu shows only when the machine has **Second Sight (with Z180)**. The choices are remembered in app settings, just like Second Sight Text. Browser settings last until the page is reloaded. See [Second Sight](Cards_SecondSight.md) for card selection and the included firmware.

The VGA CRT shows each mode as a user sets its size and position controls for it: the picture keeps the aspect of the monitor's factory raster at the signal's scan rates and fills the screen, with its border in the programmed overscan color. Border that does not fit is cropped evenly. On AppleColor RGB, a mode with the IIgs screen's shape shows the same visible time and line window as GS2's IIgs SHR display. Other modes keep the width and position that the factory sets with the IIgs signal, because those controls are inside the case; only the picture height follows the back-panel V-HEIGHT control, within its range. A signal that a monitor cannot lock to shows no picture and an on-screen message. On AppleColor RGB, a mode that locks only after the user turns H-HOLD or V-HOLD on the back panel, or that needs V-HEIGHT turned more than half way to an end, shows its picture and a short on-screen message. The CRT monitors use GS2's aspect fitting. The browser reserves space above them for its menu bar.

**VGA LCD** is a current LCD monitor, as its controller works: a Realtek RTD2556 with a 1920 x 1080 panel. It compares the signal's sync with its stored modes, samples the part of each line that the chosen mode holds with its own clock, and scales the samples to a 4:3 area of the panel with its own filter, at its factory sharpness. A 400-line mode, which can be 640 or 720 pixels wide at the same timing, gets the width setting that matches the picture. Each new mode gets the monitor's Auto adjustment, then Clock and Phase are set for a steady picture without moving bars, and a picture smaller than the mode is centered. A signal with no stored mode, or out of the monitor's range, shows no picture and an on-screen message. The panel's filter runs on the GPU where one is available. The web build offers VGA LCD only with WebGL on a hardware GPU.

**F7**, the CRT effect option, adds scanlines to the whole CRT card picture, including its border. It is off by default; the LCD has no scanlines. The line spacing follows the signal: VGA has fine 400- or 480-line scanning, including doubled 200-line modes; AppleColor RGB has visible gaps between progressive lines, or alternating fields for interlaced modes such as $61. AppleColor RGB cannot display 480p VGA timing.

The card effect is the same in native and web builds and reuses unchanged rows. It changes only the displayed picture; it does not change the card's pixels, timing, or monitor sense. The Apple's display keeps its existing native GPU effect.

## Scaling

**Display → Scaling** has two modes:

* **Smooth** — a little more analog upscaling of Apple II dots to modern displays
* **Sharp** — exact square upscaling/downscaling, common in other emulators

**F5** toggles Smooth and Sharp. F5 is **not** a switch between “accurate NTSC” and a legacy renderer — that path is always the Composite (or GS Composite) engine (**F2**).

## HUD overlays

**Display → HUD → Stats** shows a small performance overlay (off by default).  
**Display → HUD → Drives** shows the drive-activity strip at the bottom of the screen (on by default).

Both are remembered in app settings. Turn them off when you want a clean picture for recording.

Hover speed and display widgets are documented in [On-Screen Display](OSD.md).

## Windowed - Full Screen

GS2 Supports windowed (default) and full-screen modes.

Use full-screen mode to make your classic Apple II games the full size of your modern monitor.

**F3** toggles between Full-Screen and Windowed modes.

## Two monitors

On desktop, choose **Display → Card Monitor → Separate** to keep the Apple display in the main window and see a slot card's video output alongside it.

* With a [Videx VideoTerm](Cards_Videx.md), the second window shows 80-column text.
* With a [Video Overlay Card](Cards_VOC.md), the second window shows the card’s output, including any live video mix. The main window shows the normal IIgs screen.

Click the window you want to copy, then choose **Edit → Copy Screen** or press **PrintScreen**. Choose **Display → Card Monitor → Primary** to return to one window.

## PAL timing

On the IIgs, software can switch between 50 Hz (PAL) and 60 Hz (NTSC) by softswitch. This does not require using `clock` in the IIgs configuration .gs2 file.

II / II+ / IIe configs can use European **PAL** video timing (50 Hz) instead of NTSC. Shipped examples include a PAL //e `.gs2` in `Documents/GSSquared/`. In a hand-written config, set `clock = "pal"` (not valid on IIgs). See [Writing Config Files Manually](ConfigFiles.md).

On the **IIgs**, software selects 50 Hz by setting bit 4 of `$C02B` (LANGSEL), and 60 Hz by clearing it. The 14.31818 MHz clock stays the same. The 50 Hz setting adds 50 lines of vertical blanking (3,250 video cycles) without resizing the picture. The actual rates are about 50.32 and 59.92 Hz.

## Video fidelity notes

The video scanner records display changes during CPU execution. To inspect mid-scanline mode switches while stepping, enable [Scanner in the debugger’s Trace toolbar](UsingTheDebugger.md#main-window-display-while-stepping).

**Floating-bus** reads (video data appearing on unmapped reads) are implemented so demoscene titles that sample the bus can run. That is an emulator fidelity choice, not a Display menu item.


