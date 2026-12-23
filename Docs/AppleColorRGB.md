# AppleColor RGB monitor study

The experimental AppleColor RGB model runs as the final guest pass on the
primary Apple RGB raster. The video generator, RGB decoding, card composition,
and scaling run first. The host draws menus, messages, and debugger overlays
after the pass. Guest screenshots and debugger PNGs still capture the guest
image before the monitor effect.

## Trying it

Start a IIgs with `./build/GSSquared -p 5 -g`. F7 retains its normal Shadow Mask
on/off behavior. With the primary Apple RGB picture visible, Shift+F7 switches
between AppleColor RGB and generic CRT and turns the effect on. This choice
lasts for the session. F2 changes display engine. The generic CRT remains the
fallback if the new GPU pass cannot load, and is used for composite, monochrome,
card-only displays and additional windows. Classic renderers still have no GPU
effects.

The three intended physical models are AppleColor RGB, AppleColor Composite,
and Monitor ///. Only RGB is calibrated here. A single-gun monochrome model can
start with continuous phosphor coverage, a beam response and time-dependent
decay. Do not assume that green, amber and paper-white tubes share a coating or
decay curve. A short decay needs measurements within a frame. Static photographs
cannot determine it. Existing monochrome persistence and tint handling are
unchanged.

## Testing HDR on macOS

Run `./build/GSSquared -p 5 --hdr` or use the launcher in the test archive.
This opts the primary window into extended linear sRGB and enables the CRT
effect. **Option+F7** switches between SDR and EDR intensity on the same
AppleColor RGB image. The on-screen message includes the available multiplier.
Use the function-key modifier too if the keyboard normally sends media keys.
The comparison changes the light level only. F7 and Shift+F7 retain their
normal roles. Start without `--hdr` to restore the original SDR renderer.

Look for `AppleColor EDR` in the terminal. A floating-point swapchain alone
does not establish usable headroom. The log shows the current and potential
limits reported by the window's NSScreen. At 1.00× the comparison should look
identical. Try lowering display brightness and wait for the current value to
settle. Headroom depends on the screen, current settings and operating system.
A screenshot of the original guest frame cannot show the effect.

* The macOS path verifies RGBA16F at startup. If unavailable it retries the
  normal SDR renderer. The shader samples current headroom four times a
  second while active and caps it at 4×. Potential headroom is diagnostic only.
* The boost is applied after the SDR shoulder, in linear light. Each channel
  ramps from unchanged black to the available multiplier at 0.42 linear
  intensity. This is an experimental highlight curve. UI, generic CRT and
  other monitors receive no AppleColor boost.
* SDL's linear renderer automatically converts 8-bit sRGB textures on sample
  and store. The video passes use `transfer.hlsli` to recover signal values
  for decoding, including packed NTSC bytes, and convert output back to
  linear for the renderer. Fragment slot 0 holds draw parameters and slot 1
  holds the renderer transfer setting. Regenerate all dependent shaders
  (applecolor, ntsc, gscomposite, gsrgb and voc) after changing the helper.
* Run `./build/vsgtest --gpu-linear` to compare video decoding to the CPU
  reference and check AppleColor in an offscreen floating-point target with
  simulated 1× and 3× headroom. This verifies values above white independently
  of the monitor. Run `./build/vsgtest --gpu` for the normal SDR comparison.

## Measurements

These numbers come from one AppleColor RGB and a IIgs running the local
`testdev/masks/` disk on December 22, 2026. A Pixel 6a captured close-ups at
ISO 64 and about 1/30 second. The first set consists of 18 ordered 2560 × 1280
JPEGs. The second set consists of 4032 × 3024 RGGB DNGs of A–E. The approximate
eight-inch measurement refers to the full illuminated picture. The close-ups
show only part of it.

| Keys | Image | Purpose |
| --- | --- | --- |
| A–F | SHR 320 white, red, green, blue, $888 and $444 | Lattice, color separation and exposure |
| G–K | SHR 640 one-pixel white, red, green, blue and $888 crosses | Vertical and horizontal line response |
| L, M | Alternating vertical stripes in 320 and 640 | Local horizontal calibration |
| N | Black | Background check |
| O, P | HGR white and crosshair | Legacy raster checks |
| Q, R | 40- and 80-column text | Visual comparison |

### Pitch and triads

A windowed Fourier analysis of 35 patches per field separates the scanline
frequency from the three principal reciprocal lattice vectors. Near the
crosshair the same-color columns are about 5.31 JPEG pixels apart, with a
vertical repeat of 6.09 and a half-repeat stagger. The median angle across
the primary fields is about 60 degrees. In the white DNG, the individual
primaries calibrate the sensor response. After accounting for the Bayer sample
positions, red and blue are approximately ±1/3 of a horizontal repeat from
green. Measuring their phases within A avoids registering independent exposures.

There are 160 stripe pairs across L and 320 across M. Multiply the local ratio
of column frequency to stripe frequency by these counts. The two estimates at
(1626, 440) are 598.3 and 597.9 column intervals. Across the field the medians
are 607.2 and 606.6. Use 600 for the model. Local geometry, lens distortion and
the estimate of full screen width limit absolute precision. The inferred pitch
is about 203.2 mm / (600 × cos 30°) = 0.39 mm. The nominal 0.37 mm cited in
[DevelopLog](DevelopLog.md) remains a reference. Rendering uses raster ratios
and requires no host DPI assumption.

With same-color pitch P the rectangular repeat is √3 P wide and P tall. The
second row starts at half the width and half the height. Same-row R, G and B
centers are separated by P / √3. A scanline spans roughly 1.81 pitches near
the center. The Python reference uses that vertical ratio. The live shader
keeps the dots round and derives pitch from the window's unadjusted picture
width, so the actual vertical ratio depends on the aspect ratio and crop.

### Dot profiles

Each of nine adjacent central 192 × 192 patches supplies its own lattice fit.
Fold unsaturated sensor samples into radial bins of 0.02 P, normalize each
plane at the center and average two planes per field. Around 10% of the green
sensor samples in the center of A clipped. E had no clipping. For the green
field C, use the red and blue sensor planes. For D, use both green planes.
The gray field is a consistency check with contributions from all primaries.

| Field | Disk diameter / P | Effective blur σ / P | Gaussian error | Blurred disk error |
| --- | ---: | ---: | ---: | ---: |
| B | 0.381 | 0.125 | 2.04% | 1.99% |
| C | 0.385 | 0.078 | 3.25% | 1.91% |
| D | 0.374 | 0.069 | 3.92% | 1.94% |
| E | 0.378 | 0.082 | 3.55% | 2.85% |

Errors are RMS fractions of peak signal on one held-out patch, rotating
through all nine. The circular model is an approximation. Camera optics,
sampling, faceplate diffusion and registration error all contribute to the
blur. The first implementation shares diameter 0.38 P and blur σ 0.08 P
across channels.

### Effective beam response

Center 128-pixel sections separately to follow curvature, omit the crossing,
subtract the background, normalize by area and fit a Gaussian to the average.
Assume sRGB decoding of the JPEGs and local scales of 11.1 photographic pixels
per line and 4.93 per SHR 640 pixel. White and gray use the green channel.

| Crosshair | Vertical FWHM in scanlines | Horizontal FWHM in 640 pixels |
| --- | ---: | ---: |
| G | 0.64 | 1.31 |
| H | 0.68 | 1.48 |
| I | 0.69 | 1.42 |
| J | 0.69 | 1.40 |
| K | 0.48 | Too dim |

The horizontal stroke measures vertical spread. The vertical stroke includes
the video bandwidth, phosphor phase and the finite source pulse. The fitted
widths include photographic processing. Using those full widths as an
additional blur would count some contributions twice.

## Rendering choices

* The raster descends 40/65 of a line across active video, anchored at the
  middle. This is a hypothesis from continuous deflection and the timing in
  [VideoScanner](VideoScanner.md). Yoke alignment and compensation could
  change it. The glass stays fixed when monitor position or size changes.
* The Python model integrates horizontal pulses with σ 0.49 in 640-pixel
  units. The shader approximates that plus the finite pulse with σ 0.57
  and four samples on each of two adjacent sweeps. Spot σ in scanlines is
  0.175 + 0.049 √drive before diffusion and tone mapping. The low endpoint
  and interpolation are provisional.
* The GPU approximates disk coverage with a softened radial edge, including
  pixel integration. Between 4.5 and 2 output pixels per pitch it gradually
  replaces the dot pattern with its mean area fraction to reduce moiré.
  The pass samples the already composed scene, so upstream filtering matters.
* In linear light the simulation adds a wider local contribution, then
  applies gain 2.5 and a soft shoulder x/(1+x). Compensation 1.8 approximates
  the preferred 70% blend between the original and brighter Python renders
  on 40-column text. That blend was a visual preference on one screen.
  It does not measure absolute luminance. The GPU uses a cheaper approximation
  of the wide contribution. No EDR or intensity controls are required.

## Reproducing the study

The scripts require Python, Pillow, NumPy and SciPy. The measurement script
expects the original filename order and DNG timestamps, black level, Bayer
layout and camera scale. The photographs and disk images remain local.

```sh
python3 scripts/measure_applecolor.py "$HOME/Downloads/Shadow masks"
python3 scripts/applecolor.py guest.png simulated.png --width 3200 --compensation 1.8
python3 scripts/applecolor.py guest.png level.png --compensation 1.8 --slope 0
```

Use [gs2debug](gs2debug.md) to obtain a guest PNG. The reference renderer
recognizes the default 736 × 480 and 644 × 480 IIgs captures, removes the
border and doubled lines, and also accepts active 640/320 × 200 or 560 × 192
rasters. Inspect at native pixel scale. The reference sums individual dots
and convolves the light field, so expect some differences from the GPU.

Build the new pass separately from the hand-maintained generic CRT shader.
Regenerate Metal on macOS and the two DXC artifacts on the Windows build host.

```sh
bash scripts/compile_shaders_macos.sh applecolor
bash scripts/compile_crt_shader.sh all applecolor
```

For a live check use `./build/GSSquared -p 5 -g -ds5d1=testdev/masks/masks.po`
with the local disk. Inspect A for neutral white, G for stroke widths, L/M
for stripe contrast and Q/R for legibility. Toggle Shift+F7 twice on a static
frame and check that the original appearance returns. Resize and switch
monitor engines. Check the host text and letterbox independently.

A development Metal readback before host overlays at 1813 × 1306 gave about
0.74 lines vertical and 1.41 pixels horizontal for G (RGB average) and 0.329
mean linear light for the center of A. The corresponding white field at the
preferred Python blend was about 0.297. The live result is slightly wider and
brighter. Recheck at Retina resolution before tuning these values further.
