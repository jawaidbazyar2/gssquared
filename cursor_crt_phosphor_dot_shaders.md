# CRT phosphor dot shaders
_Exported on 12/22/2026 at 20:32:32 EST from Grok Build (3.35.19)_

---

**User**

if I get you high resolution close up photos of 3 different old CRT monitors
applecolor rgb
applecolor composite
monitor III greenscreen

Can you devise shaders to simulate the shadow mask for each one?

The current "CRT shader" is a generic example provided by the SDL3 people. It looks really good, but it's not quite right.

Given the ultra high resolution of the Apple Retina display (218ppi) I have previously identified that it should be feasible to fairly accurately render the CRT phosphor dots.

Tell me if I'm crazy

---

**Grok Build**

No, you're not crazy. **I think this is entirely feasible, and we could get remarkably close to the appearance of the original monitors.**

In fact, I found your earlier calculations in `Docs/DevelopLog.md` about the AppleColor RGB's 0.37 mm tri-dot pattern. You're thinking along exactly the right lines.

## Do we have enough resolution?

At 218 PPI, a Retina display has a physical pixel pitch of **0.1165 mm**.

Assuming the AppleColor RGB's specified 0.37 mm dot pitch:

- At original physical size: **3.18 Retina pixels per phosphor pitch**
- At 1.5× physical size: **4.76 pixels**
- At 2× physical size: **6.35 pixels**

At original size, we're somewhat resolution constrained, particularly for individual phosphor shapes. At 2×, we have considerable room to reproduce the actual geometry, including the spaces between phosphors.

And we can use analytical antialiasing in the shader to represent fractional pixel coverage. We don't need integer-sized dots.

## What we could model

**AppleColor RGB**
- Actual RGB phosphor arrangement and spacing.
- Phosphor shape, size and black matrix.
- Stagger between adjacent rows.
- Electron beam spot size and scanline profile.
- Brightness-dependent bloom.

**AppleColor Composite**
- Its own measured phosphor geometry and pitch.
- Potentially quite different phosphor shapes and spacing.
- Its characteristic beam focus and diffusion.
- Combined with our existing NTSC decoder.

**Monitor III**
- Interestingly, this one doesn't have a shadow mask! A monochrome CRT has a continuous phosphor coating.
- Instead, we'd model the electron beam's intensity distribution, scanline spacing, phosphor grain, green emission color, bloom and persistence.
- We already have a head start with our phosphor persistence implementation.

## What I found in our existing shader

Looking at `assets/shaders/crt.frag.hlsl`, the current shader doesn't actually simulate a color shadow mask.

Its grille effect is essentially a periodic brightness variation applied equally to all three color channels. With its current constants, that's only about ±0.5% brightness variation.

Most of the convincing CRT appearance is coming from the scanlines, vignette and brightness compensation.

We have a **lot** of room for improvement.

The good news is that GSSquared's existing rendering architecture is already well suited to this. The final CRT pass operates on the output-sized texture and blits it 1:1 to the display. That's precisely where I'd want to implement this.

## What I'd like you to photograph

For each monitor, ideally:

| Test image | What we can determine |
|---|---|
| Solid white | Phosphor geometry, spacing, alignment |
| Solid red | Red phosphor shape and position |
| Solid green | Green phosphor shape and position |
| Solid blue | Blue phosphor shape and position |
| Medium gray | Normal operating phosphor appearance |
| Single white horizontal line | Vertical beam profile |
| Single white vertical line | Horizontal beam profile |
| White text on black | Bloom, focus, practical appearance |
| 80-column text | Real-world validation |

Obviously skip the color tests on the Monitor III.

A few photography suggestions:

- **Get as close as possible while maintaining sharp focus.**
- Shoot perpendicular to the center of the glass.
- Use manual exposure and avoid clipping the bright phosphors.
- Try 1/15 or 1/30 second exposures to integrate multiple raster sweeps.
- RAW would be wonderful, but full-resolution JPEGs are useful too.
- Include a physical scale reference if possible, and measure the actual illuminated picture width.
- Take a couple of photographs at different magnifications so we can distinguish camera sensor moiré from the actual phosphor structure.

I'd also love a photograph of the entire screen displaying the same test pattern, for comparison.

## How I'd approach the shader

Rather than simply turning a photograph into a repeating texture, I'd use the photographs to derive a **mathematical model of each tube**.

We could measure the repeating phosphor lattice, reconstruct its geometry procedurally, and calculate the emitted light for each output pixel. That would allow the shader to adapt to different display resolutions and window sizes without introducing excessive moiré.

Importantly, we'd keep three things independent:

- **Video signal** — what our existing RGB and composite engines produce.
- **Electron beam** — how that signal illuminates the tube.
- **Phosphor structure** — where light can actually be emitted.

The phosphor lattice should be independent of the Apple II's pixel grid, just as it is in the real monitor. That distinction alone could make a substantial difference in the appearance of IIgs 640-mode graphics and 80-column text.

---

**I would absolutely pursue this.** Especially on a 5K Retina display, where a fullscreen emulation of a 12-inch CRT gives us substantially more physical rendering area than the original tube.

We could move beyond a generic *CRT effect* and start emulating three specific historical displays, based on measurements of actual hardware. That's a much more interesting target.

---

**User**

Does it matter whether we use HGR or SHR

---

**Grok Build**

For measuring the **phosphor geometry**, no. For characterizing the **electron beam and video response**, yes.

I'd recommend **SHR 320 mode** for the initial photographs of both AppleColor monitors, using the IIgs.

SHR gives us precise control over the color being generated, without relying on HGR artifact colors.

Use these palette values for solid screens:

- `$FFF` — White
- `$F00` — Red
- `$0F0` — Green
- `$00F` — Blue
- `$888` — Medium gray
- `$444` — Dark gray

The darker grays are particularly interesting because they'll show us the phosphor structure with less bloom.

For beam characterization, I'd want:
- Single white horizontal line on black (either HGR or SHR).
- Single white vertical line on black (SHR 640 preferred).
- Alternating black and white vertical lines in both SHR 320 and 640.

The last test will also help us characterize the monitor's horizontal bandwidth — something we've previously discussed regarding the AppleColor RGB and IIgs 640-mode dithering.

**For the Monitor III**, HGR is perfectly fine. Solid white, horizontal lines, vertical lines, and normal 80-column text would be excellent.

I'd also capture HGR on both color monitors eventually, but primarily as a validation test rather than a measurement source.

The phosphor structure is a physical property of the tube. It doesn't know or care what video mode we're using.

---

**User**

how about if I draw a vertical and horizontal, crossing in center screen. then repeat for each color, the horizontal and vertical will then be in the same pics.

---

**Grok Build**

Yes! A **single-pixel crosshair on a black background** is an excellent test pattern. We get both axes under identical photographic and monitor conditions.

I'd use SHR 640 mode, with the intersection at (320, 100).

Repeat for:
- White `$FFF`
- Red `$F00`
- Green `$0F0`
- Blue `$00F`
- Medium gray `$888`

From each photograph we can measure:

- **Horizontal arm:** Vertical beam profile, phosphor illumination and scanline thickness.
- **Vertical arm:** Horizontal video response, beam spread and color bleeding.
- **Intersection:** How the two profiles interact.
- **Surrounding darkness:** Optical diffusion and glow.

Comparing the individual RGB photographs against white will also help reveal convergence errors.

Keep the camera stationary between exposures if possible, and lock focus, exposure and white balance.

I'd still like the solid-color photographs separately, because those will give us the uninterrupted repeating phosphor lattice needed to reconstruct the mask geometry.

**One important SHR 640 detail:** Make sure all four subpalettes are programmed identically so the horizontal line is genuinely solid, without any dithering.

---

**User**

ok I have to buy a tripod for this. so hold tight.

in meantime, write the program to display and run through the test cases. put it in testdev/masks/

---

**Grok Build**

I’ll make this a bootable ProDOS disk with manual stepping, so each pattern stays on screen until you’re ready. The IIgs will get the full sequence, and the HGR and text patterns will also run on a IIe for the Monitor III.

Both disk images boot in GSSquared. I verified the framebuffer, palettes and scanline settings for all 14 SHR patterns, plus the HGR and text screens on both the IIgs and IIe. The crosshairs are one pixel wide, and the 640-mode colors stay consistent across all four subpalettes.

Done. Everything is in `testdev/masks/`, including two bootable ProDOS disk images:

- `masks.po` — 800K, 3.5-inch
- `masks.do` — 140K, 5.25-inch

**18 test patterns:**
- **A–F:** SHR 320 solid white, red, green, blue, medium gray, dark gray.
- **G–K:** SHR 640 single-pixel crosshairs in white, red, green, blue, medium gray.
- **L–M:** Alternating vertical stripes, 320 and 640.
- **N:** Black reference.
- **O–P:** HGR white and crosshair.
- **Q–R:** 40- and 80-column text.

**Controls:** Space or Right advances, Left goes back, letters select directly, `?` displays the menu, Esc quits.

Each pattern remains stationary indefinitely, without labels or a cursor interfering with photography.

The program automatically detects the IIgs or IIe and offers the appropriate tests. For the Monitor III, start at **O**.

Built and verified all 18 patterns in GSSquared, including framebuffer contents and palette values. Both disk images are ready to transfer to real hardware.

---

**User**

<timestamp>Wednesday, Dec 16, 2026, 8:28 AM (UTC-5)</timestamp>
<system_notification>
The following task has finished. If you were already aware, ignore this notification and do not restate prior responses.

<task>
kind: shell
status: error
task_id: 853554
title: Merlin32 assembly and CiderPress disk builds
tool_call_id: call_c1a84366c0234540b972eb37adb42c8f
fc_0eaf4e6380e8cbde016b22919ebc9087d282186ca47c4685e4
detail: exit_code=2
output_path: /Users/bazyar/.cursor/projects/Users-bazyar-src-gssquared/terminals/853554.txt
</task>
</system_notification>

<timestamp>Wednesday, Dec 16, 2026, 8:28 AM (UTC-5)</timestamp>
<system_notification>
The following task has finished. If you were already aware, ignore this notification and do not restate prior responses.

<task>
kind: shell
status: success
task_id: 853555
title: Boot IIgs image and inspect menu, video registers and patterns
tool_call_id: call_60b2f0ba945d4a78810c5fbe38d7a2af
fc_0eaf4e6380e8cbde016b2291aaea9487d2a88da70179377464
output_path: /Users/bazyar/.cursor/projects/Users-bazyar-src-gssquared/terminals/853555.txt
</task>
</system_notification>

<timestamp>Wednesday, Dec 16, 2026, 8:28 AM (UTC-5)</timestamp>
<system_notification>
The following task has finished. If you were already aware, ignore this notification and do not restate prior responses.

<task>
kind: shell
status: success
task_id: 853556
title: Build both images with explicit long bank E1 stores
tool_call_id: call_82bb3b9b7295494bb24566cc9231d594
fc_0eaf4e6380e8cbde016b2291bfab4c87d288c3a9f76395f3c9
output_path: /Users/bazyar/.cursor/projects/Users-bazyar-src-gssquared/terminals/853556.txt
</task>
</system_notification>

<timestamp>Wednesday, Dec 16, 2026, 8:28 AM (UTC-5)</timestamp>
<system_notification>
The following task has finished. If you were already aware, ignore this notification and do not restate prior responses.

<task>
kind: shell
status: success
task_id: 853557
title: IIgs full 18-target video memory and navigation check
tool_call_id: call_7a678a29372c44f6b5a46df1b6b8c962
fc_0eaf4e6380e8cbde016b2291d515c887d2a40557afa2cba931
output_path: /Users/bazyar/.cursor/projects/Users-bazyar-src-gssquared/terminals/853557.txt
</task>
</system_notification>

<timestamp>Wednesday, Dec 16, 2026, 8:28 AM (UTC-5)</timestamp>
<system_notification>
The following task has finished. If you were already aware, ignore this notification and do not restate prior responses.

<task>
kind: shell
status: success
task_id: 853558
title: IIe disk boot, HGR, 40/80 columns and navigation check
tool_call_id: call_485242da49b84264a69c26ebcdb15ecc
fc_0eaf4e6380e8cbde016b2291d6d75087d28db39f2dc78614f1
output_path: /Users/bazyar/.cursor/projects/Users-bazyar-src-gssquared/terminals/853558.txt
</task>
</system_notification>
<user_query>Briefly inform the user about the task result and perform any follow-up actions (if needed).</user_query>

---

**Grok Build**

Both disk images built successfully, and all IIgs and IIe tests passed. No further action needed.

