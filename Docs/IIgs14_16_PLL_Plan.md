# IIgs RGB: CPU-only PLL displacement plan

Implement the settling effect from [IIgs14_16_ModeChange.md](IIgs14_16_ModeChange.md)
in the existing **CPU-generated IIgs RGB** path on both classic and
GPU-backed SDL renderers. This step adds displacement only.

**Success:** after a legacy/SHR transition, the first active dot approaches
the new mode's normal X position over about 12–16 scanlines. Both edges of
the active picture move by the same amount. A steady-state line is unchanged.

**Not in scope:** 560/640 width normalization, clock masks, new textures,
shaders, changes to the frame crop, or reconstructing HGR/DHGR pipeline
artifacts. A mixed-mode frame will still have the wrong width in one mode.
Measure displacement relative to each mode's own settled origin, not by
expecting the two modes' edges to line up on screen.

## 1. Isolate the path

In [`update_display_apple2_cycle()`](../src/display/display.cpp), set a
dedicated enable flag on `ds->vsgr` before calling `generate_frame()`.
Require all of:

- `ds->is_iigs` and `engine == DM_ENGINE_RGB`;
- `!vs->base_overlay_active()` (VOC needs the raw RGB pixels).

SDL's GPU renderer presents the same CPU-generated RGB texture. Do not
gate the PLL on `vs->gpu_device`. When a future RGB shader applies its
own displacement, disable the CPU PLL only while that pass is active.
Leave GS Composite, monochrome, the IIe half-cycle shift, and the IIe with
a 65816 untouched. Do not repurpose `set_display_shift()`.

Default to disabled. Clear the PLL state on a change of eligibility and
in the IIgs reset handler in `display.cpp`, **not** every time the setter
is called. No new preference or command-line option is needed.

## 2. Add a small, independently testable accumulator

Keep the state per [`VideoScanGenerator_RGB`](../src/devices/displaypp/VideoScanGenerator_RGB.hpp)
instance. Use a signed floating-point **fraction of active width**, so that
a reversal while settling does not mix 560-dot and 640-dot units.

- `initialized`: has an active line been observed since reset?
- `previous_shr`: clock sampled on the previous active line.
- `phase`: unrounded residual, initially zero. Positive moves right.

Use `amplitude = 0.0235` and `decay = exp(-1 / 4.27) ≈ 0.79121`.
Precompute the decay factor. No exponentiation in the scan loop.

```text
first active command on a line:
    shr = (effective mode == VM_SHR)
    if initialized and shr != previous_shr:
        phase += shr ? -amplitude : +amplitude
    previous_shr = shr
    initialized = true
    shift_dots = round(phase * (shr ? 640 : 560))

at each physical HSYNC:
    phase *= decay
```

Apply the full step **before** the first decay. Round only the write offset,
never the accumulator. The first observation establishes a baseline; it is
not a switch. If the direction reverses early, add the opposite step to
the remaining error rather than restarting at full amplitude.

## 3. Latch once per line

In [`VideoScanGenerator_RGB::generate_frame()`](../src/devices/displaypp/VideoScanGenerator_RGB.cpp),
use a dedicated per-line latch after `eff_mode` is resolved and before the
mode handler emits its first dots. `VM_TEXT40` through `VM_SHR` are active
commands. SCB, palette, blank and border commands do not sample the mode.
Neither `hcount` nor `modeChecks` reliably identifies the first SHR command.

- Clear the latch at HSYNC. Retain it across calls that drain only part of
  a line. A line with no active commands decays the residual but does not
  change the remembered mode.
- Changing 40/80 columns or SHR 320/640 does not cause a phase step.
  A later change within the same line does not reposition the writer again.
  Sample the next line's first active clock. This is provisional until
  mid-line hardware measurements are available.
- Do not decay or reset at VSYNC. The generator preserves horizontal position
  there. Keep the phase across frames. For PAL, account once for the 50
  omitted blank lines using `decay^50` at the vertical blank frame boundary;
  do not add raster rows. A non-clocked debugger repaint must not advance
  live phase; save/restore the PLL state around the synthetic repaint.

## 4. Replace the inherited offset at the active origin

HSYNC is too early to know the new clock. At the first border after six
blank cycles, apply the residual using the inherited `scanner_freq`, placing
the first border dot at `6 * scanner_freq + shift_dots`. Extend or trim
black blanking to do this. This moves the entire visible border even on
lines without active commands. It does not latch a clock or step the phase.

By the first active command the cursor normally holds 168 or 192 dots plus
that inherited shift. Adding another shift would double the displacement
and retain an accidental ±24-dot jump on a clock change.

For a normal active line, use the **new** clock to compute an absolute target:

```text
native_origin = 12 * (shr ? 16 : 14)
target_x      = native_origin + shift_dots
correction    = target_x - actual_prefix_dots
```

Examples starting from a settled screen:

- **Legacy → SHR:** prefix 168, target `192 - 15 = 177`. Extend the left
  border by 9 dots. The next line starts at `192 - 12 = 180`.
- **SHR → legacy:** prefix 192, target `168 + 13 = 181`. Back up 11 dots
  into the left border. The next line starts at `168 + 10 = 178`.

Keep the write change local to the RGB generator:

1. Count the actual blank/border dots emitted before the first active
   command and remember the last emitted left-border color. Count raster
   slots separately from non-pixel commands. Only rebase active video after a complete
   12-slot prefix following a known HSYNC. Leave partial startup rows and
   lines that first become active later in the row alone.
2. If `correction > 0`, use `push_n()` with the last border color to fill
   the gap. Do not advance over uninitialized streaming-texture memory.
   If negative, reposition within the already written border using
   `set_line(beam_v)` followed by `advance(target_x)`; neither operation
   clears pixels. If zero, do nothing. Never rewind into active data.
3. Emit active pixels and right border normally. Preserve their dot counts.
   Absorb `shift_dots` in the **trailing horizontal blanking**: shorten
   it for a right shift and lengthen it for a left shift. Adjust by the
   final signed shift, **not** by `correction`, because the prefix has already
   been rebased to the new clock. Do not change the number of scanner
   cycles or move HSYNC.
4. Keep blanking counts nonnegative and check the row bound **before**
   writing. A full SHR row already occupies all `65 * 16 = 1040` texels.
   Carry any outstanding blanking adjustment across buffer splits and
   clear it after use. Verify that no write spills into the next row.

This moves the active picture without copying it. Extending or trimming
the innermost border color is an approximation for software that changes
border color within the left border. No full-line buffer or resampling is
required. The accumulator has no dependency on the write cursor, so a
future shader can reuse the phase calculation without applying it twice.

## 5. Test before judging the picture

Extend [`tests/harnesses/vsgtest/main.cpp`](../tests/harnesses/vsgtest/main.cpp) using the
software renderer, `StreamBuilder` and sentinel checks in `check_shr_scanline()`.

- Check zero startup, both isolated steps, exponential decay, a rapid
  reversal, same-clock mode changes, blank lines, reset and re-enable.
  Verify the floating residual even after the integer offset rounds to zero.
- Feed complete legacy → SHR → legacy lines with contrasting active and
  border colors. Assert the first two X positions above, unchanged active
  widths, intact right borders, initialized gaps and an untouched next row.
- Replay SPLIT: SHR → TEXT40 on line 188, then border colors 2, 15 and 1
  at horizontal counts 23, 39 and 55 from line 195. The first white stripe
  starts at `26 * 14 + 3 = 367` and settles at 364. All stripes move together.
- Split the same stream before the first active command and during trailing
  blanking. Compare against an uninterrupted run. Include SCB/palette
  commands, a partial first row, a mid-line toggle and a VSYNC split.
- With the feature off, compare against the existing RGB output. Verify
  that steady-state legacy and SHR rows are unchanged when enabled.
- Build `vsgtest` and run `ctest --test-dir build -R '^vsgtest$' --output-on-failure`.
  In IIgs RGB, inspect the XMAS Demo on both the default GPU renderer and
  the classic fallback (`SDL_GPU_DRIVER=none`). Verify the direction and
  settling of both joins. Check that pausing and repainting does not
  walk the image sideways. Do not treat the remaining width mismatch as
  a PLL calibration error.
