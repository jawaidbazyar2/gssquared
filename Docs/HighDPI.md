# HiDPI and IIgs 640-mode desktop dithering

**Experimental, off by default.** Use Display → Scaling → Sharp and press
**Shift-F5** to switch between direct and filtered rendering. Box is
the initial filter. **Shift-F7** advances to Tent, Gaussian, Lanczos-2,
Mitchell-Netravali, Horizontal light, Horizontal full, Horizontal adaptive
and back to Box.
Cycling turns filtering on.
Shift-F5 retains the selected filter when toggling. F5 alone switches
between Smooth and Sharp. F7 alone toggles the CRT shader.
The experiment is session-only.
Start with IIgs RGB and the CRT shader off.
The goal is to keep dithered desktop colors uniform at fractional window
scales on macOS, Windows, and Linux while retaining sharp text and icons.

## Window size presets

Use **Display → Window Size** on macOS or **Shift-F3** to cycle through
widths that fit the current display in windowed mode. F3 alone still toggles
fullscreen. The presets preserve the monitor aspect ratio and use window
points. At 1× density with the nominal 736-dot SHR crop, 1104, 1288, 1472,
1656, 1840 and 2208 points correspond to horizontal scales of 1.5×, 1.75×,
2×, 2.25×, 2.5× and 3×. Try 1472 first. Each source column then occupies
two output columns. Changing the picture crop or backing density changes
the ratio. The presets do not constrain manual resizing.

## What prompted this

On a Mac with two 27-inch LG 2560 × 1440 monitors, enabling HiDPI in
BetterDisplay made the IIgs 640-mode desktop look much closer to the
intended result. Several visible phase artifacts disappeared. The same
physical panels were capable of displaying a much cleaner image.

The leading explanation is that rendering at higher density and filtering
back down reduces aliasing during final presentation. We still need to
confirm the desktop mode, backing resolution, and contribution of each
scaling stage on the original setup.

## Why dither exposes scaling errors

The IIgs desktop uses repeating pixel patterns to suggest intermediate
colors. A flat-looking area depends on preserving the relative contribution
of each color. Phase here means where the pattern falls relative to the
output pixel grid.

Consider an alternating row at 2.5 output pixels per source pixel. These
are illustrative samples, with M denoting an equal mix of A and B.

~~~text
Source                         ABAB
Nearest at 2.5×                AAABBAAABB
Intermediate at 5×             AAAAABBBBBAAAAABBBBB
Average adjacent pairs         AAMBBAAMBB
~~~

In this alignment, nearest sampling gives A 60% of the row. Shifting the
sampling grid can favor B instead. At nearby scales the alignment drifts
across the row, which can turn a fine pattern into broad visible bands.
The two-stage example restores equal contributions. This example isolates
the sampling problem. SDL's pixel-art filter already blends some edges,
and a 2× intermediate will not eliminate every possible phase error.

## What changes on macOS

If the desktop still looks like 2560 × 1440 points, a 2× backing scale
gives macOS a 5120 × 2880 desktop to reduce to the panel's 2560 × 1440
pixels. A window of unchanged point size gets twice as many rendering
pixels on each axis. Other logical desktop sizes imply different ratios.
The exact macOS reconstruction filter is unknown.

GSSquared already participates in this path.

- [AppleVideo.cpp](../src/display/AppleVideo.cpp) presents the 640 × 200
  active SHR area inside a nominal 736 × 240 frame including borders.
  Use the actual source rectangle when calculating scale.
- [videosystem.cpp](../src/videosystem.cpp) requests
  `SDL_WINDOW_HIGH_PIXEL_DENSITY`. `update_target_from_output()` uses
  renderer pixels to calculate the aspect-correct destination.
  `render_frame()` selects `SDL_SCALEMODE_PIXELART` for sharp rendering
  or `SDL_SCALEMODE_LINEAR` for fuzzy rendering.
- The startup `Display:` log reports window points, pixels, display scale,
  and pixel density. A density of 2 confirms a 2× window backing surface.
  Check the display mode separately to establish the final panel scaling.

See [SDL3 high DPI support](https://wiki.libsdl.org/SDL3/README-highdpi)
and [BetterDisplay's explanation of render resolution](https://github.com/waydabber/BetterDisplay/discussions/173).

## Prototype design

1. Keep the emulated raster and its timing unchanged. The switch applies
   to sharp, double-scanline base frames on the primary output, including
   other Apple modes. Smooth scaling and secondary outputs bypass the pass.
   The [implementation](../src/display/Supersample.hpp) logs the source,
   intermediate and output dimensions on the first draw after allocation.
2. In the presentation path, draw the Apple frame with the existing
   pixel-art filter into a reusable per-output texture twice the drawable
   width and height. Double the destination coordinates as well, preserving
   fractional offsets, borders, and letterboxing.
3. For Box, reduce the texture to the drawable with a linear blit. At an exact 2:1
   ratio with aligned pixel centers, each output pixel averages a 2 × 2
   block. Keep mouse coordinates and UI rendering at their existing sizes.
   If testing with the CRT pass, resolve before applying the shadow mask
   so its spacing stays tied to output pixels.
4. Fall back to direct rendering on allocation failure or texture size
   limits. A full 5120 × 2880 RGBA8 target alone costs 56.25 MiB. Avoid
   automatically stacking this cost on top of an existing HiDPI surface.
   If the experiment works, compare a single-pass shader that computes
   source pixel coverage against the two-pass reference.

## Running the GPU comparison

Build the desktop application first. On macOS, run these commands from the
repository root. The first run generates alternating columns and a checkerboard.
The optional second run takes a 32 KiB dump of IIgs memory from $E1:2000
through $E1:9FFF with all 200 scanlines in 640 mode, including the scanline
control bytes and palette RAM.

~~~sh
c++ -std=c++17 -O2 -Isrc -Ivendored/SDL/include tests/harnesses/hidpi/main.cpp \
    -Lbuild/lib -lgs2_ntsc -lgs2_paths -lSDL3 -Wl,-rpath,"$PWD/build/lib" -o build/hidpi-test
build/hidpi-test
mkdir -p build/hidpi-comparison
build/hidpi-test path/to/finder.shr build/hidpi-comparison
~~~

The optional output directory receives PNG captures at widths 1287, 1288,
and 1289. Filenames use the width followed by 0 for direct or 1–8 for
the filters in cycling order.

The [harness](../tests/harnesses/hidpi/main.cpp) uses the same supersampling
pass as the emulator and reads back the GPU output. Its CPU reference weights
each source pixel by the area it covers in the destination pixel. This tests
geometric accuracy in encoded RGB values. It does not simulate CRT optics
or the macOS compositor.

- `rms` measures per-pixel luma error on a 0–255 scale.
- `local_rms` first averages signed errors across each complete horizontal
  block of 16 pixels, then takes the RMS across blocks. This exposes local
  brightness changes even when the global mean is correct.
- `dither_row_rms` uses the same blocks across the middle 75% of the
  output on source row 194 of the active screen. Check that the row
  contains uninterrupted dither before interpreting this metric.
- `dither_contrast` is the peak-to-peak luma range in the same row region.
  A smaller range means the alternating pixels blend more strongly.
- Times average eight offscreen draws with one final readback after warmup.
  They include synchronization and exclude emulation and window presentation.

## Metal results on Apple M4, 2026-12-29

The emulator reported 1288 × 928 points and pixels at density 1.0.
A disposable boot of the GSHD1 Finder test disk reached the desktop. Two
Shift-F5 enable cycles logged a 736 × 240 source, 2576 × 1856 intermediate
and 1288 × 928 destination. The table uses a memory capture from that boot,
decoded with its scanline palettes. Active row 194 was entirely $DD.
Values are RMS luma error, lower is better.

| Output | Direct pixel | 2× pixel | Direct dither row | 2× dither row |
| --- | ---: | ---: | ---: | ---: |
| 1287 × 927 | 9.63 | 4.96 | 1.60 | 4.37 |
| 1288 × 928 | 9.27 | 0.66 | 1.00 | 0.07 |
| 1289 × 929 | 9.62 | 4.96 | 1.63 | 4.33 |
| 1472 × 960 (integer control) | 0 | 0 | 0 | 0 |
| 1839 × 1325 | 8.48 | 4.12 | 6.73 | 0.30 |
| 1840 × 1326 | 1.04 | 0.53 | 0.09 | 0.09 |
| 1841 × 1326 | 8.48 | 4.11 | 6.73 | 0.32 |
| 1998 × 1440 | 7.64 | 3.81 | 1.33 | 2.09 |

At 1288 × 928 the frame scales horizontally by exactly 1.75×. Doubling
it maps a two-pixel dither pair to seven intermediate pixels. A one-pixel
window change breaks that alignment. Per-pixel error fell at all 13
fractional sizes, but dither row error increased at three of them. The
synthetic patterns also showed higher local error at 1287, 1289 and 1998.
Both inputs passed the integer control.

At default size, direct and 2× draws averaged 0.25 and 0.80 ms respectively
in this run. The extra RGBA8 texture requires about 18.2 MiB before driver
overhead. These measurements support keeping the switch optional. Next,
compare exact area weighting in a single shader against the same sweep.
SDL's pixel-art filter uses smoothstep near texel boundaries. A linear
coverage ramp would more closely follow the CPU reference.

## Filter comparison on Metal

The four wider filters use the [downsample shader](../assets/shaders/downsample.frag.hlsl).
The kernel is symmetric and separable. At 2:1, output centers sit between
intermediate texels. Evaluate the kernel at ±0.25, ±0.75, ±1.25 and ±1.75
output pixels along each axis. Combine adjacent same-sign taps with bilinear
sampling. Tent uses a radius of one output pixel, Gaussian uses σ = 0.625
output pixels, Lanczos uses two lobes, and Mitchell uses B = C = 1/3.
All five operate on encoded color values. Only the Metal shader is built
for this experiment. Without the shader, Shift-F5 still offers Box.

At 1288 × 928 with the same Finder capture, the wider kernels trade
dither contrast for edge sharpness. The area reference favors Box by
design. Neither metric identifies the compositor filter.

| Mode | Dither contrast | Dither row RMS error | ms per draw |
| --- | ---: | ---: | ---: |
| Direct | 225.93 | 1.00 | 0.30 |
| Box | 225.93 | 0.07 | 0.79 |
| Tent | 197.58 | 1.51 | 1.13 |
| Gaussian | 146.19 | 2.96 | 1.37 |
| Lanczos-2 | 225.93 | 0.49 | 1.36 |
| Mitchell-Netravali | 214.41 | 1.11 | 1.39 |

Gaussian blended the dither most strongly. At widths 1287 and 1289,
all five filters had higher local dither error than direct rendering.
Compare the disabled menu titles, disk labels and flat desktop together
when deciding whether the softer appearance is worth the tradeoff.

## Native horizontal filtering on Metal

The [horizontal shader](../assets/shaders/horizontal.frag.hlsl) combines
three adjacent source pixels before Sharp scaling. It operates at the
resolution of the source crop and clamps the first and last columns.
It leaves the vertical axis alone and bypasses the 2× intermediate.

| Mode | Left, center, right weights | Finder row contrast at 1288 × 928 |
| --- | --- | ---: |
| Direct | 0, 1, 0 | 225.93 |
| Horizontal light | 1/8, 3/4, 1/8 | 112.52 |
| Horizontal full | 1/4, 1/2, 1/4 | 0.00 |
| Horizontal adaptive | Full or direct at high-contrast neutral edges | 0.00 |

For alternating A and B columns, the full kernel returns (A+B)/2 at
both phases. That explains why the test row stayed uniform at all 18
output sizes, including 1287, 1288 and 1289. It also softens vertical
strokes in text and icons. Light retains half the original contrast in
the native raster. Other patterns, including four-column repeats, can
still show phase effects. The unfiltered area reference penalizes deliberate
blending, so use row contrast and inspect text as well as RMS error.

Horizontal adaptive preserves the center pixel when either adjacent pair
forms a high-contrast neutral edge. Each pixel must have an RGB channel
spread of at most 8 out of 255, and the green values must differ by at
least 128. This preserves black text even on the Finder menu gradient
down to $888. The blue and white desktop still gets the full filter.
The sampled desktop row stayed uniform at all 18 test sizes. Intentional
black-and-white checkerboards also stay sharp, so use Horizontal full
when those should blend into gray.

The harness offsets the source crop within a larger texture. At the integer
control it checks all three horizontal modes against the expected weighted luma
at every output pixel, including row transitions and crop boundaries.

## Remaining visual checks

- Compare direct 1×, BetterDisplay HiDPI, and 1× with the prototype on
  the same panel. Match the physical size of the active image and record
  the source and destination rectangles, desktop mode, and startup log.
  Inspect the panel directly. A capture taken before macOS downsamples
  can miss the effect being evaluated.
- Use a stationary Finder desktop and synthetic alternating columns and
  checkerboards. Sweep the window width a pixel at a time around a
  fractional scale. Watch for moving bands, color shifts, and shimmer.
  Compare local average colors across the flat areas over several pattern
  periods. A global average alone can hide alternating light and dark bands.
- Check integer scales as a control. Verify that small text, one-pixel
  rules, and icons stay sharp. Measure frame time and GPU memory before
  deciding whether to enable the feature by default.
