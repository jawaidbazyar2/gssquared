# IIgs RGB: 14/16 MHz mode changes

**Status:** Proposed design. The initial calibration comes from photographs of
an AppleColor RGB monitor. The behavior of the IIgs video pipeline during a
mid-line switch still needs hardware tests.

The motivating case is the IIgs XMAS Demo in [Tests.md](Tests.md). A single
frame can contain both legacy and Super Hi-Res (SHR) video. Selecting one
source rectangle from the final value of `$C029` cannot display both correctly.

Keep the RGB pixels packed exactly as `VideoScanGenerator_RGB` produces them.
Record the dot clock alongside the pixels, one bit per video cycle. On a GPU,
use a single fragment pass to map the packed raster to a common horizontal
coordinate system and apply the monitor's horizontal displacement. Without
that pass, display the existing texture as today.

## Three separate effects

1. **Dot spacing.** A legacy video cycle emits 14 dots; an SHR cycle emits
   16. Both occupy the same amount of beam time. This is a property of the
   source signal and may change within a scanline.
2. **Video pipeline artifacts.** Which dots appear at a switch depends on the
   hardware's fetch, shift and output timing. Model these in the scanner or
   RGB generator, where the old and new pixel data are available.
3. **Monitor phase.** After a mode change the whole picture is displaced
   horizontally and settles over several lines. This is a property of the
   display model. It must not change the number of dots consumed from the
   source or feed back into emulated timing.

For example, a IIe switching between 40- and 80-column text has a half-cycle
(seven-dot) alignment difference. A character can appear repeated at the
join. Both modes are 14-dot modes, so a clock mask alone cannot describe
that effect. Do not apply the IIe half-cycle shift to the IIgs, or assume
which character the IIgs would repeat at a different kind of switch.

## Timing and observations

Here "14" and "16" mean the VGC's nominal dot clocks, approximately
14.318 and 16.364 MHz, not the processor speed. `$C029` (NEWVIDEO) bit 7
selects SHR. Both SHR 320 and 640 use the 16-dot clock; the generator already
emits each 320-mode pixel twice. Legacy text, lores, HGR and DHGR all use 14.

There are 40 active video cycles. A full legacy line has 560 active dots;
an SHR line has 640. A switch after 20 legacy cycles gives 280 legacy dots
followed by 320 SHR dots. Each occupies **half the displayed width**, even
though the packed source contains 600 dots. Stretching the 600-dot row as a
unit would put the join at 46.7% instead of 50%.

The monitor receives analog RGB and sync, not a 14/16 MHz dot-clock input.
The following is an empirical model of the visible result, not a claim about
the monitor's circuit or the precise phase of the VGC's sync pulse.

Measurements from the December 14, 2026 photographs:

- In the full-width photograph, matching the same scanlines across the
  tilted image, the upper transition's left edge moved from x = 30.3 to 52.2
  and the right edge from 965.9 to 987.7. Width stayed about 936 image pixels.
  The lower transition moved in the opposite direction; its tail was cropped.
- The initial offset was about 22 / 936 = **2.35% of active width**. This is
  close to one video cycle (1 / 40 = 2.5%), not proof of a one-cycle delay.
  There was no evidence for a transient 8:7 change in picture width.
- Fits to the two close-ups gave exponential time constants of about 4.4 and
  4.0 scanlines. A shared 4.27-line fit gave approximately 0.68 image pixels
  RMS error versus 1.17 for a quadratic ease-out. Start with one decay rate
  for both directions. Roughly 6% of the offset remains after 12 lines and
  2.4% after 16.

## Existing data path

- [`VideoScannerIIgs`](../src/devices/displaypp/VideoScannerIIgs.cpp) applies
  queued mode changes at video-cycle boundaries. Its delay table currently
  assigns SHR a one-cycle delay. Use the effective mode in the scan stream,
  not the CPU write time. The exact hardware latch timing is an open question.
- [`VideoScanGenerator_RGB`](../src/devices/displaypp/VideoScanGenerator_RGB.cpp)
  consumes `ScanBuffer` commands and pushes RGBA dots into
  [`FrameVSG`](../src/devices/displaypp/frame/Frames.hpp), a streaming texture
  with capacity `65 * 16` by 263. A full legacy row uses only 910 texels.
  Unwritten space at the end of a row is not valid black padding.
- `record_line()` already supplies `LineInfo { burst, clock16 }` to
  [`GsCompositeGpu`](../src/display/GsCompositeGpu.cpp). `clock16` describes
  the last clock, not the sequence of clocks. Keep that interface intact.
- [`update_display_apple2_cycle()`](../src/display/display.cpp) currently
  selects the crop and content inset from `ds->new_video & 0x80` for the
  whole frame. Only the normalized GPU result gets new horizontal geometry.

## CPU-side metadata

Suggested members of `VideoScanGenerator_RGB` or a small helper it owns:

```cpp
static constexpr int kRows = FrameVSG::max_height();  // 263 storage rows

struct RgbTiming {
    uint64_t clock_mask[kRows];  // bit c: 0 = 14 dots, 1 = 16 dots
    float shift[kRows];          // signed displacement in 640-dot coordinates
};

struct RgbLineBuilder {
    uint64_t mask;
    unsigned cycle;              // raster slots, not ScanBuffer entries
    unsigned expected_dots;      // for checking the packed stream
    bool have_active;
    bool first_active_16;
};

struct RgbPhase {
    bool initialized;
    bool previous_16;
    float residual;              // signed offset carried to the next line
};
```

Expose the completed metadata as a const reference, alongside `get_line_info()`.
Keep the line builder across partial `generate_frame()` calls and the phase
state across frames. Initialize unused rows and padding deterministically.
Do not change `Scan_t`, add markers to the pixel stream, or insert two
dummy texels after legacy cycles.

### Where bit zero is

Use the first raster slot **after** `VM_HSYNC` as cycle 0, which also
corresponds to texel 0 of a complete `FrameVSG` row. The IIgs scanner emits
the sync command *after* the raster sample at horizontal count 12. In a
normal active row the mapping is:

- `c = 0..5`: scanner `hc = 13..18`, leading horizontal blanking.
- `c = 6..11`: `hc = 19..24`, left border.
- `c = 12..51`: `hc = 25..64`, active picture.
- `c = 52..58`: `hc = 0..6`, right border.
- `c = 59..64`: `hc = 7..12`, trailing horizontal blanking.

Thus the active picture starts at `12 * 14 = 168` or `12 * 16 = 192`
on uniform lines. Include leading blanking and border in the mask: their
packed widths determine where the first active dot actually lives.

There are **65 slots but only 64 bits**. Record slots 0 through 63. Slot 64
is always trailing blanking; count and emit it normally, but never shift by
64. The shader returns black for blanking, including slot 64, before looking
up a bit. No visible pixel depends on the width of that last slot.

### Recording a row

1. Count one raster slot for each active video command, `VM_BORDER_COLOR`
   or `VM_BLANK`. `VM_SHR_MODE` (SCB), `VM_SHR_PALETTE`, `VM_HSYNC` and
   `VM_VSYNC` consume **no** raster slots. The scanner can send a palette
   command and a blanking sample for the same cycle.
2. For each slot use the clock actually used to generate its pixels.
   `VM_SHR` sets `scanner_freq = 16`; legacy data sets it to 14. Border
   and blanking currently inherit `scanner_freq`. Do not retroactively
   assign the new data clock to the left border. Save the first active
   clock separately for the phase model.
3. If `cycle < 64` and the clock is 16, set `mask |= uint64_t{1} << cycle`.
   Accumulate the expected 14 or 16 dots and advance `cycle` exactly once.
   Neither `beam_h` (counts commands) nor `hcount` (legacy data handling)
   is a suitable mask index as currently implemented.
4. At `VM_HSYNC`, commit the mask and shift to the same `beam_v` as
   `record_line()` before advancing the row. Clear the builder for the
   next line. Check 65 slots on complete rows, not on a partial boot row.
5. `VM_VSYNC` currently calls `set_line_v(0)` without resetting the
   horizontal write position. Mirror that split in metadata: publish the
   partial tail if needed, carry the horizontal slot and prefix to row 0,
   and do not advance the PLL twice for one physical line. The split is
   in vertical blanking. Never expose stale pixels from an incomplete row.

The 263 entries are texture storage, not 263 physical line periods. PAL's
extra 50 vertical blanking lines emit no texture rows or HSYNC commands
(see [IIgsPALScanner.md](IIgsPALScanner.md)). Account for their elapsed time
in phase decay without indexing past the texture.

### Pixel pipeline contract

The mask describes **time**, not how often `push()` was called. At each
clock boundary the packed start of the next run must equal the sum of
the nominal widths of all preceding slots. Check this at run boundaries
and at line end, not after every invocation of the HGR color lookup.

`render_hires()` consumes a bit stream and emits groups of four dots with
lookahead. Its current startup and flush logic uses `hcount == 0` and
`hcount == 39`; `VM_SHR` does not advance `hcount`. A mid-line HGR/SHR
switch therefore needs explicit testing in both directions. Matching the
total row length alone would not catch a misplaced join.

Do not "fix" this by stretching a short run or resetting the shift register
every cycle. If a run ends with pending output, establish which dots the
hardware emits in the remaining time and how it primes the next run.
Repeated, stale, clipped or blank dots belong in those time slots, not in
an extra gap or a second PLL displacement. Changes to that behavior are a
separate generator accuracy task. Until a run meets the contract, flag it
in diagnostics and use the existing RGB path for that frame rather than
sampling invalid offsets. No CPU-side repacking is required for valid runs.

## Horizontal phase model

Compute one displacement per line on the CPU, not a history search in
every fragment. Use positive X to the right. With 640 normalized active
dots, `A = 0.0235 * 640 = 15.04` dots and `r = exp(-1 / 4.27) ≈ 0.7912`.
Do not use the 1040-dot texture width or the border-inclusive crop for `A`.

For an isolated change, the first affected line is `n = 0`:

```text
legacy -> SHR:  shift(n) = -A * r^n    (starts left, settles right)
SHR -> legacy:  shift(n) = +A * r^n    (starts right, settles left)
```

For rapid switches, preserve the unexpired part of the previous response:

```text
on each physical line:
    if there is active video:
        m = first active clock (legacy = 0, SHR = 1)
        if initialized:
            residual += A * (previous_mode - m)
        previous_mode = m
        initialized = true
    shift[y] = residual
    residual *= r
```

Start with zero residual on reset. A first observation is not a transition.
Decay through border/blank lines without inventing mode changes. Do not reset
on VSYNC or advance the live model again on a debugger repaint of the same
frame. Use a copy of the phase state for non-clocked redraws.

**Provisional mid-line rule:** sample the first active clock for the line's
phase. A later switch changes dot spacing immediately but does not move
pixels already drawn. If the new mode persists, it affects phase on the
next active line. A switch and return between samples produces no new phase
step. This is a testable approximation, not established hardware behavior.
The latch rule, amplitude and decay should be independently replaceable
without changing the pixel mapping. In particular, the inherited blanking
clock in the packed buffer must not itself produce an extra phase step.

## GPU pass

Add an IIgs RGB pass (proposed `GsRgbGpu`, `gsrgb.frag.hlsl`) following
`GsCompositeGpu` and `GpuFragmentPass`: one sampled texture, one fragment
uniform buffer, one draw. No GPU 64-bit integer capability is required.

### Uniform layout

Use 16-byte array elements on both sides of the shader interface. Pack two
lines' masks into each `uint4`, low word first, and four shifts per `float4`.
Pad to 264 rows. Do not declare an HLSL `uint2[263]` and assume an 8-byte
constant-buffer array stride.

```cpp
struct alignas(16) Uniforms {
    uint32_t masks[132][4];  // lo(even), hi(even), lo(odd), hi(odd)
    float shifts[66][4];
};
static_assert(sizeof(Uniforms) == 3168);
```

```hlsl
cbuffer GsRgb : register(b0, space3) {
    uint4 masks[132];
    float4 shifts[66];
};
```

Split CPU masks explicitly with `uint32_t(mask)` and `uint32_t(mask >> 32)`;
zero the spare row. The raw masks are 2,104 bytes. With shifts and padding
the upload is 3,168 bytes per frame, about 190 KB/s at 60 Hz, in addition
to the existing RGB texture. The pass also reads and writes a GPU texture;
it adds no expanded CPU framebuffer or readback.

### Inverse mapping

Draw to a `1040 x 263` target. Each output cycle occupies 16 texels. For
each output fragment, first subtract the line's displacement, then identify
the cycle and the fractional position in it. Use pixel centers. The number
of **preceding** 16-dot slots determines the source address:

```text
base(c) = 14 * c + 2 * popcount(mask bits [0, c))
```

HLSL sketch for a nearest-sample reference implementation:

```hlsl
uint y = uint(input.pos.y);
float x = input.pos.x - shifts[y >> 2][y & 3u];  // SV_Position centers
if (x < 6.0 * 16.0 || x >= 59.0 * 16.0)
    return float4(0, 0, 0, 1);

uint c = uint(x) >> 4;
float local = x - float(c * 16u);
uint4 pair = masks[y >> 1];
uint2 mask = (y & 1u) ? pair.zw : pair.xy;
uint word = mask[c >> 5];
uint flag = 1u << (c & 31u);
uint preceding = countbits(word & (flag - 1u));
if (c >= 32u) preceding += countbits(mask.x);
uint base = 14u * c + 2u * preceding;
uint width = (word & flag) ? 16u : 14u;
uint dot = min(uint(local * (float(width) / 16.0)), width - 1u);
return u_src.Load(int3(base + dot, y, 0));
```

This costs at most two 32-bit population counts and one source fetch,
independent of the number or position of switches. The signed range check
precedes conversion to unsigned. It clips against the **shifted** raster,
so the colored border moves along with the picture.

Nearest sampling is a reference, not a requirement to duplicate particular
legacy dots. Evaluate horizontal filtering with fine 80-column text and
slowly changing fractional offsets. If interpolating, use valid neighbors
in beam order, never unused row storage or a different scanline. Keep the
same center convention and phase sign in either version.

## Display integration and fallback

1. Create and destroy the pass with the other GPU passes in `videosystem`.
   In `display.cpp` ensure a target is allocated when this pass alone is
   available. The existing `frame_ntsc` target has the correct dimensions
   and can be reused when the passes are mutually exclusive. Never sample
   from and render to the same texture.
2. For IIgs `DM_ENGINE_RGB`, open, generate and close `frame_vsg` as now.
   Upload the matching metadata together with that frame. Run the pass
   before the ordinary `render_frame()` and CRT processing. Restore the SDL
   render target, GPU state and texture sampling mode as in `GsCompositeGpu`.
3. For normalized output use the IIgs SHR **horizontal** geometry regardless
   of the last `$C029` write: crop x = 144, width = 736; active inset x = 48,
   width = 640. Thus the active origin is x = 192. Preserve the existing
   vertical crop (y = 16, height = 240), active inset y = 19 and existing
   192/200-line content policy. Apply monitor calibration and mouse mapping
   in the same coordinate system. Do not bake the transient into mouse input.
4. With no GPU, missing shader, unavailable target or invalid packed timing,
   retain today's texture, mode-selected crop and inset. Do not expand 14
   dots to 16 on the CPU or allocate a 112-texel-per-cycle common grid.
   This fallback deliberately retains today's mixed-clock limitation.
5. Do not change II/IIe, NTSC, GS Composite, monochrome or VOC chroma-key
   behavior. In particular, bypass this pass for the raw RGB overlay path.
   The GS Composite encoder needs native dot spacing; it must not consume
   this resampled RGB result.

Uniform frames can bypass the pass to preserve native legacy text sharpness.
Only do so when the packed rows, including visible borders and preceding
blanking, agree with the chosen native crop and no visible phase residual
remains. Use the recorded timing, not just the final mode bit. If using a
small cutoff for the exponential tail, keep it below a visible fraction
of a dot. Continue tracking phase even on bypassed frames.

Build the Metal, DXIL and SPIR-V assets using the repository's shader
scripts and include them wherever GPU shader assets are packaged. See
[NTSCShader.md](NTSCShader.md) for the existing GPU pipeline.

## Verification

- **Mapping:** compare the shader's source addresses with a CPU reference
  that walks slots in order. Test all-zero, all-one, alternating and random
  masks, especially slots 0, 31, 32, 51, 58, 63 and the omitted 64th index.
  Exercise rows 0, 1, 261 and 262 and the padded uniform entry.
- **Known coordinates:** with zero shift the active origin x = 192 reads
  source 168 for an all-legacy prefix and 192 for all-SHR. With 12 legacy
  prefix cycles and 20 legacy active cycles followed by SHR, x = 512
  starts cycle 32 at source 448. The active end is source 768 exclusive.
  Reverse the clocks and test multiple switches in one row.
- **Packing:** compare emitted and expected run lengths for text, lores,
  HGR, DHGR, SHR 320/640 and border changes. SCB and palette fetches must
  not move the join. Test arbitrary `ScanBuffer` chunk boundaries, VSYNC
  splits, PAL and a partial first frame.
- **Phase:** test both directions, a reversal before settling, a switch
  and return within one line, frame wrap, reset and repeated debugger
  paints. Changing only text width or SHR 320/640 must not start a transient.
  With the phase term disabled the normalized edges must stay aligned.
- **Visual:** run the XMAS Demo and a legacy/SHR/legacy split with vertical
  reference bars at both edges. Expect the two edges to move together by
  about 15 normalized dots initially, with opposite signs at the two
  joins. Check sharpness, borders, calibration and unchanged classic output.
- **Hardware follow-up:** switch `$C029` at known horizontal positions,
  including during blanking, with distinctive patterns on both sides.
  Capture the join, both edges and the next lines. Determine when the VGC
  changes clocks, what stale or repeated dots survive, and which sync
  interval starts the monitor response. Refine those three rules separately.
