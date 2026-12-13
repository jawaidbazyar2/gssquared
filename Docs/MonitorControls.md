# Monitor controls — implementation spec

Picture calibration for the emulated monitor: NTSC hue and saturation, plus horizontal and vertical size and position. The controls are sliders drawn on the bezel while an adjust mode is open.

Today the widgets in `src/ui/` are buttons. Hue and saturation are keypad chords in `handle_display_event` (`src/display/display.cpp`). Size and position exist as `hsize`, `vsize`, `hpos`, and `vpos` on `display_state_t` and are applied to the source crop, but nothing in the emulator writes them, so they stay at 0.

## Slider tiles

`Slider_t` is a `Tile_t`. One slider holds one amount. `Tile_t::value()` stays the `int64_t` identity that `Container_t::selected_value` compares on buttons. The slider does not use it. `ScrollBar_t` is the precedent for a drag thumb on a tile, and for keeping that position off `Tile_t::value()`: its `set_position(int)` already collides with tile geometry `set_position(float, float)`. A scrollbar is a viewport over discrete content. A slider is a knob with a minimum, a maximum, a reset, and a step.

### Definition

```
enum class SliderAxis { Horizontal, Vertical };

Slider_t(UIContext *ctx, const Style_t &style,
         double min, double max, double reset, double quantum,
         SliderAxis axis);

double amount() const;
void set_amount(double v);
void reset();
void on_change(std::function<void(double amount)> cb);
void set_label(const std::string &text);
void set_thumb_size(float along, float across);
```

| Parameter | Meaning |
|---|---|
| `min`, `max` | Extent. Require `min < max`. |
| `reset` | Value restored by `reset()` and by double-click. Snapped onto a tick at construction. |
| `quantum` | Minimum step. Require `quantum > 0`. |
| `axis` | `Horizontal`: the track runs left to right, and the right end is `max`. `Vertical`: the track runs bottom to top, and the top end is `max`. |

The public amount is a `double`. Hue and saturation are already fractional, and the slider is the place that maps a pixel on the track to a number. Callers that want whole numbers pass a whole-number quantum (geometry uses `2`). `min + index * quantum` is then an integer, and the caller stores it in an `int32_t`.

### Tick index

Store an integer tick index, not a running float. The representable values are

```
amount = min + index * quantum
index  = 0 … floor((max - min) / quantum)
```

`max` is a limit. The top tick is the last multiple of `quantum` that is still at or below `max`. Construction snaps `reset` onto a tick the same way, then clamps it into that range, so a later drag cannot land beside the reset value.

`set_amount` snaps with

```
index = clamp(round((v - min) / quantum), 0, tick_count)
```

and does not call `on_change`. Gestures (drag, track click, scroll, key nudge, double-click, `reset()`) update the index and call `on_change` when the index changes.

Pointer position along the track maps onto that same index. Scrolling while the pointer is over the slider moves one tick per detent. Shift with a nudge moves ten ticks. A drag reports only when the tick changes.

### Gesture

- Drag the thumb, or click the track, to jump to the tick under the pointer.
- Scroll (mouse wheel or trackpad) over the slider to step one quantum.
- Double-click the slider to `reset()` it.
- While a slider is focused, the arrow along its axis steps one quantum. Shift steps ten. Those keys belong to the slider only while adjust mode is open, so they never reach the guest.

## Monitor controls

Six sliders, shown only while adjust mode is open. The picture stays live and updates on every tick.

| Slider | Axis | min | max | reset | quantum | Shown |
|---|---|---:|---:|---:|---:|---|
| Hue | Horizontal | −0.3 | 0.3 | 0.05 | 0.025 | Composite, GS Composite |
| Saturation | Horizontal | 0 | 2 | 1 | 0.1 | Composite, GS Composite |
| Horizontal position | Horizontal | symmetric | symmetric | 0 | 2 | every monitor |
| Horizontal size | Horizontal | symmetric | symmetric | 0 | 2 | every monitor |
| Vertical position | Vertical | symmetric | symmetric | 0 | 2 | every monitor |
| Vertical size | Vertical | symmetric | symmetric | 0 | 2 | every monitor |

Hue and saturation match the clamps and steps in `handle_display_event`, and the reset values match the startup writes in `ntsc.cpp` (`videoHue = 0.05`, `videoSaturation = 1.0`). Omit the color pair on RGB and monochrome. Changing either calls `ntsc_config_changed()`.

Size and position are source-crop pixels, the same units as `hsize`, `vsize`, `hpos`, and `vpos`. Extents are symmetric about 0 and multiples of 2. Pick ends wide enough to be useful, and keep the adjusted source rect inside the frame texture.

The keypad chords for hue and saturation (Alt or Shift with keypad plus and minus) go away when this panel exists. A MacBook has no keypad, and the function keys are already assigned. GS Composite phase, the held-dot model, and the luma trap stay on their keypad chords.

### Placement

Open adjust mode from **Display → Adjust Picture…**, from the hover **Display** key, or from a button on the Control Panel monitor row. No global shortcut.

Draw the sliders in the bezel, after the frame blit. The window is aspect-locked to the monitor, so that bezel is guest border, not empty margin. At the nominal window (`BORDER_WIDTH` 42 × `SCALE_X` 2, `BORDER_HEIGHT` 20 × `SCALE_Y` 4) it is about 84 points on the sides and 80 points on the top and bottom, and it scales with the window.

Two plates, each the bounding box of its controls plus a few points of padding. They do not run the length of the edge.

- **Right plate,** on the right edge and above the bottom plate: Vertical position, then Vertical size. Both slide up and down.
- **Bottom plate,** along the bottom and only as wide as its controls: Hue and Saturation at the left when that monitor uses them, then Horizontal position and Horizontal size, then **Reset**.

Leave this out of the sliding Control Panel. That panel covers the left of the screen, and size and position need the whole picture in view.

**Reset** calls `reset()` on every visible slider. Escape, or choosing Adjust Picture again, closes both plates.

### Drawing

The IIgs border (`$C034`) is any of the 16 colors in `AppleIIgs::RGB_COLORS`, from black through yellow and white. Composite decoding, the monochrome tint, phosphor, and the shadow mask recolor that bezel further. Ink chosen to contrast with the border register goes stale when the guest changes the border while adjust mode is open.

Each plate is filled the same way as the Control Panel slide-out: the platform `case_color` with alpha `0xE0`, drawn with `SDL_BLENDMODE_BLEND` (`OSD::render` uses `case_color & 0xFFFFFF00 | 0xE0`). The UI is composited after the frame, so the guest picture does not recolor the plate. Border that is not under a plate stays visible, including the inner edge used to judge size and position.

On the plate, each slider is a thin track, a tick at the reset index, and a thumb. The thumb is a light fill with a dark outline. The track is a dark groove. `set_label` is drawn by `Slider_t` with the UI font (`Style_t::text_color`): above a horizontal track, under a vertical one. The tile includes that label band, and the track sits in the remaining space. `Slider_t::render` does not call `Tile_t::render`'s solid fill. The hit rectangle is the whole cell.

### Polarity

The slider's top and right ends are its maximum `amount`. The crop in `update_display_apple2_cycle` is

```
ii_frame_src.x += hpos - hsize;
ii_frame_src.y += vpos - vsize;
ii_frame_src.w += hsize * 2;
ii_frame_src.h += vsize * 2;
```

Map the thumbs onto those fields so the picture follows the thumb:

| Thumb | Stored field | What the user sees |
|---|---|---|
| Horizontal position, toward the right | `hpos` decreases (`hpos = -amount`) | picture moves right |
| Vertical position, toward the top | `vpos` increases (`vpos = amount`) | picture moves up |
| Horizontal size, toward the right | `hsize` increases | more of the left and right border |
| Vertical size, toward the top | `vsize` increases | more of the top and bottom border |

A larger size grows the source rect about its center, which reveals border and shrinks the guest content on screen.

### Mouse inset

`content_inset` is a fixed rect (`ii_content_inset` / `shr_content_inset` in `display.cpp`). `render_frame` scales width and height from the adjusted source rect and still applies those fixed offsets, so a non-zero calibration misaligns the GS/OS pointer. Shift the inset by the same stored fields the crop uses. Width and height of the inset stay put:

```
inset.x += hsize - hpos;
inset.y += vsize - vpos;
```

### Persistence

These are host monitor preferences. Store them in `SystemSettings` (`system_settings.toml`) with scaling and phosphor persistence, not in the machine `.gs2`. Load at startup. Write when adjust mode closes, and if the app quits while it is open. The four geometry fields remain on `display_state_t` and keep feeding the crop.
