# Video system as compositor (proposal)

Status: **partially implemented (native).** Track progress in the checklist below. Written against `ss-prs` after reviewing GitHub PR #239 (`card_monitor`), which this is meant to replace rather than extend.

## Completion checklist

Checked items match the tree as of the compositor work in `src/videosystem.hpp` / `src/videosystem.cpp`. Unchecked lines are still open or intentionally deferred (see §9).

| | Task |
|:---:|:---|
| [x] | **§10.1** Video loop owned by videosystem: `run_one_frame()` calls `video_system->frame()`; no `frame_video_update()` |
| [ ] | **§10.1** Step-into video scanner catch-up lives in the Mega II layer only (not the `gs2.cpp` `video_cycle()` pump) |
| [x] | **§10.2** Output registry: primary output 0 plus `add_output()` / `remove_output()` |
| [x] | **§10.2** Per-output 4:3 aspect pin, letterbox (`calculate_target_rect`), resize routed by window ID |
| [x] | **§10.2** Focus, pause-when-minimized, screensaver: any video output counts (`any_video_output_focused`) |
| [x] | **§10.2** Relative mouse capture applied to every video output |
| [x] | **§10.3** Compose layers per output; Shadow Mask (`present_output`) on each presented window |
| [x] | **§10.3** OSD / menu on primary only, after guest present and CRT pass |
| [x] | **§10.4** Copy Screen / Save Screenshot use focused output capture (not global primary `last_texture`) |
| [x] | **§10.4** Per-output source geometry: `last_srcrect`, `last_dstrect`, `double_scanlines` |
| [x] | **§10.5** **Case B (Videx / VOC):** second window with Apple on primary (`register_card_picture`, Display → Card Monitor → Separate) |
| [ ] | **§10.5** **Case B (Second Sight):** separate monitor output with Mega II on primary |
| [ ] | **§10.5** Cards own extra outputs via `add_output()` + `add_layer()` directly (today: centralized `register_card_picture` + user setting) |
| [x] | **§10.6** **Case C:** primary `base` + `overlay` layers (VOC camera base, Mega II overlay) |
| [x] | **§10.6** VOC chroma-key / dissolve in the compositor path (`overlay_chroma_blit`, `voc` GPU pass) |
| [ ] | **§10.6** VOC camera base on web (`__EMSCRIPTEN__`) |
| [x] | **Case A:** exclusive layers on primary (weight / z; first active exclusive wins) |
| [x] | **Case D:** capture follows focused video window |
| [x] | **Case E:** same Shadow Mask user toggle when any video output is presented |
| [x] | **§3** Secondary window close → owner `on_close` / unregister; primary close stays quit |
| [x] | **§7** Mouse on a card's output remapped to primary `content` (`map_card_mouse`) |
| [x] | **§3 / web** Second video output on web: a `beside` output on the primary's canvas, not a second SDL window |
| [x] | **§9** Web: the guest pictures side-by-side on one canvas (`beside` layout) |
| [x] | **§9** Debugger remains a separate window (not a video output) |
| [ ] | **§8** `register_frame_processor(weight)` kept as migration API (removed; layers only) |
| [x] | **§8** Retire PR #239 `card_monitor` draw / CRT bypass / `card_picture_shown` |

`video_system_t` today is a thin wrapper around **one** SDL window and renderer, plus a first-true-wins frame-processor list. That list is the right tool for “one picture in the Apple window.” It is the wrong tool for a second monitor, for VOC-style overlay, for Copy Screen of the focused picture, and for applying Shadow Mask to every guest video window.

The **video loop** — “emit a guest frame, composite, present” — also lives in the wrong place. `run_one_frame()` in `gs2.cpp` calls `frame_video_update()`, which special-cases the Apple II video scanner, then `update_display()` / `present_scene()`. Mega II is registered as the weight-0 processor, so the Apple II display module is effectively the default owner of that loop. Cards that want a second picture have to fight that default.

Videosystem should own the video loop. Mega II is one producer among others.

This document splits those jobs.

## 1. Use cases

Three guest-video cases, plus capture and Shadow Mask, which are not “who draws”:

| # | Case | Today | Desired |
|---|---|---|---|
| A | One window, a card sometimes **takes it over** (Videx AN0 + text, VOC 640×400, Second Sight “card only”) | Frame processor weight 1, `return true` | Unchanged: exclusive layer on the **primary** output |
| B | **Two windows**: Apple stays in the main window; the card has its own monitor | Not supported. Videx auto-switches in the same window. PR #239 adds a parallel `draw` hook and layout enum | Card **requests** a second output. It draws that picture. It `return false` so Mega II still runs on the primary. The card does **not** `SDL_RenderPresent` |
| C | **Overlay** in one window: external / card video as the base, Apple text (or Mega II) composited on top with alpha or chroma-key (VOC genlock/overlay) | No primitive. `return true` skips Apple | Base + overlay **layers** on the same output; both run |
| D | Copy Screen / screenshot | `last_texture` from whoever last called `render_frame` on the primary renderer | The **focused output**’s capture callback |
| E | Shadow Mask (CRT) | One `scene_target` + `present_scene()` on the primary renderer. PR #239 turns the GPU pass **off** when a card picture replaces Apple | Same user toggle, applied when **any video output is presented** |

The debugger window is **not** a video output. It stays a separate SDL window, as today.

## 2. Ownership

**Guest picture** (pixels, “is this monitor even on,” how to turn guest memory into a texture) belongs to the producer: Mega II / display module, Videx, VOC, Second Sight. The Apple II **video scanner** (VBL, cycle-accurate samples) stays with Mega II / `NClock`; it is not a present detail.

**The video loop, windows, renderers, letterbox, Shadow Mask, present** belong to `video_system_t`.

`run_one_frame()` keeps owning the **emulation** frame: CPU, clock, device 60 Hz ticks, then one call into videosystem. It does not know about scanners, claiming, or CRT.

```
run_one_frame
  execute CPU / clock to end of 14M frame
  device_frame_dispatcher
  video_system->frame()          // the video loop
    for each video output:
      composite layers into scene_target or swapchain
      present (Shadow Mask if on)
    OSD / menu on the primary only
```

Mega II no longer *is* the video loop. It registers a layer (today’s weight-0 handler). Videx, VOC, Second Sight register layers and/or extra outputs. Videosystem decides who draws, in what order, on which window, and it always presents.

Step-into’s “pump the Apple scanner so VBL still fires when Mega II did not blit” is **Mega II producer work**, not `frame_video_update` in `gs2.cpp`. If the Apple layer is skipped this frame (exclusive card on the primary) or the CPU did not run a full scanner frame, the Mega II module still advances its scanner. Videosystem may pass `force_full_frame` into layer `draw()`; it does not `#include` display internals.

A card does not call `SDL_CreateWindow` / `SDL_CreateRenderer` / `SDL_RenderPresent` for a guest monitor. It asks videosystem for an extra **output**, draws into that output’s target (or submits a texture), and lets videosystem present. The card still **owns the output’s lifetime**: it creates the need, it unregisters on shutdown, it decides title and default size, it handles “user closed the monitor window” as a card/view choice (e.g. go back to Apple-only).

That is the push-back on PR #239: the side window is not a `std::function` the card fills in on a public struct, and it is not a second ad-hoc SDL stack the card presents itself. Videosystem encapsulates video windows; the card encapsulates the **card**.

Web (one canvas, no real second window) does not get a second output. A later view setting may place two **layers** on the primary output. That is layout, not a fake SDL window.

## 3. Outputs

An **output** is one guest video window videosystem knows how to present.

The primary output always exists (today’s `window` / `renderer` / `target` / `content`). Additional outputs are registered by cards.

Each output has:

- `SDL_Window *` and `SDL_Renderer *` created by videosystem (GPU renderer when possible, same policy as the primary)
- Its own **aspect ratio** (see §3.1), letterbox `target` / `content`, and resize handling — the same pipeline the primary window already uses
- An optional offscreen `scene_target` used when Shadow Mask is on
- Layer list (see §4)
- Its own `content`: where the card's active display is in the window. Mouse events on this window use it (see §7)
- Optional capture callback (see §6)
- Source geometry for the last submitted guest frame (width/height in texture pixels, and whether rows are already 1:1 or Apple “one row per two”). Present uses this for CRT uniforms. Capture uses it for scanline doubling.

### 3.1 Aspect ratio per output

Videosystem keeps and **enforces** an aspect-ratio constraint on every open video window, the same way it does for the primary today:

1. Store `aspect_ratio` on the output. For every retro CRT in this project that is **4:3** (Apple II composite, Videx VideoTerm, VGA, AppleColor RGB). That is the **monitor**, not the framebuffer. Videx’s 640×216 pixels and VGA 720×400 are non-square dots on a 4:3 tube; they do not make the window 640:216 or 9:5.
2. Native builds: `SDL_SetWindowAspectRatio(window, aspect, aspect)` so the user cannot drag the window into a different proportion. Not on the web: the canvas size is owned by the page stylesheet, as today.
3. On resize (and at create): `calculate_target_rect` from the **renderer’s pixel output**, letterboxing if the drawable is off-ratio (fullscreen, or a platform that ignored the constraint). That writes this output’s `target` (and then `content` when a layer blits). The 4:3 hole is where the guest picture is scaled; pixel aspect is a blit/CRT-uniform problem, not a window-shape problem.
4. Fullscreen on an output clears the SDL constraint (`0, 0`) while fullscreen, then reapplies that output’s `aspect_ratio` on return to windowed — same as `set_window_fullscreen` on the primary.

The **primary** output already aims at that 4:3 family (today’s nominal size with bezels and 2×4 scale). Secondary video windows use the same **4:3** pin. Videosystem does not derive the window ratio from source width/height.

A card still tells videosystem the **source pixel size** (Videx 640×216, 640×480, 720×400, …) for scaling into the 4:3 `target` and for Shadow Mask uniforms. Changing mode updates source geometry and may change `content` / CRT uniforms. It does **not** change `aspect_ratio`. 720×400 on a VGA CRT is still 4:3.

The card does not call `SDL_SetWindowAspectRatio` or implement its own `calculate_target_rect`.

A non-4:3 output would be an explicit exception (none of the guest monitors here). Do not add 16:9 pins for “HD” framebuffer modes.

Minimum window size is per output (today: half the nominal size on the primary). Same idea on extras.

Resize events are dispatched by window ID to **that** output only. The primary handler must not ignore foreign IDs by returning after a mismatch without letting other outputs see the event — each output’s resize updates its own `target` and `scene_target`.

Videosystem walks outputs for:

- App focus (busy-wait vs sleep, screensaver inhibit) — same rule as today’s debugger: a focused video window counts as “in the app”
- Pause-when-minimized: do not pause if **any** video output (or the debugger) has focus
- Mouse-capture: relative mode applied to every video output, not only the primary
- Event dispatch: a mouse event on another output is remapped and goes to the Apple path; all other events take the usual sys / OSD / Apple path on the primary
- Present (see §5)

Closing the **primary** window runs the normal quit flow even when the debugger, on-screen keyboard or another display is open. `SDL_AppEvent` routes the primary window ID explicitly. SDL’s automatic last-window quit is disabled to avoid duplicate prompts. Closing a **secondary** video output notifies the card that registered it and removes only that output. The debugger and on-screen keyboard handle their own close requests.

## 4. Layers (compositor, per output)

Weight today means exclusive ownership of the one window. Keep that as a **mode**, not as the only axis.

Each output has an ordered list of layers. A layer:

| Field | Meaning |
|---|---|
| `z` | Back to front |
| `mode` | `exclusive` \| `base` \| `overlay` |
| `blend` | Opaque, alpha, or chroma-key (VOC). Ignored for `exclusive` |
| `active()` | Whether this layer wants to draw this frame |
| `draw(target)` | Produce pixels into the current render target (the output’s `scene_target` if Shadow Mask is on, else the swapchain) |

**Exclusive** (case A): among active exclusive layers, highest priority wins; other layers on that output do not run. This **is** today’s weight-1 `return true` on the primary output. Mega II is the default exclusive layer at the bottom of that priority.

**Base + overlay** (case C): no exclusive layer is active. Draw all `base` layers back to front, then all `overlay` layers with their blend. VOC external/genlock is a base; Mega II text/graphics is an overlay. Both `active()` and both `draw()`.

**Second window** (case B): the card’s output has a single exclusive (or single base) layer — the card picture. The primary output is unchanged: Mega II exclusive, as if the card’s frame processor returned `false`.

A layer’s `draw` is the same work today’s `videx_frame` / `voc_frame` / `update_display_apple2` does: produce a texture and blit it into the target videosystem has already selected. Producers do not call `update_display`, `present_scene`, `clear` on the primary, or `SDL_RenderPresent`.

`register_frame_processor(weight)` remains the migration API for exclusive layers on the primary. What goes away is treating `return true/false` as the whole compositor, and treating Mega II as the loop that those returns interrupt.

### 4.1 Case B (second window) from the card’s side

1. Register (or lazy-open) an extra output with videosystem.
2. Register a layer on **that** output whose `draw` uploads this frame’s card picture.
3. Do not register an exclusive claim on the primary (or register one that is inactive). Mega II stays the primary exclusive layer.
4. Do not present.

On `video_system->frame()`, videosystem runs Mega II on the primary and the card layer on the second output, then presents both.

## 5. Present and Shadow Mask

Shadow Mask is a **user display setting** (Display → Shadow Mask / F7 / `-g`). It is not a property of a card, and it is not “the Apple CRT pass” vs “the card rolls its own scan.” When it is on and the GPU pass exists, it applies to **every video output** videosystem presents.

`video_system_t::frame()` is the body of the video loop. Per output, each frame:

1. If Shadow Mask is on and that output’s renderer has a working CRT pass: set render target to that output’s `scene_target`.
2. Clear.
3. Run that output’s layers (§4) into the current target.
4. Present:
   - Shadow Mask on: blit `scene_target` to the swapchain through the CRT pass, with uniforms from **this output’s** source geometry (not a global `last_texture` / `last_srcrect`).
   - Shadow Mask off: layers already drew to the swapchain.
5. Host UI (OSD, ImGui menu) is drawn only on the **primary** output, after guest present, as today.

`crt_shader_available()` stays “the GPU CRT pass exists,” independent of whether any card is installed. Enabling it does not require a card to advertise a fake pass.

If a secondary output’s renderer could not get a GPU device, that output presents without Shadow Mask; the primary is unaffected. Videosystem should try to create secondary renderers the same way as the primary so this is rare.

OSD / menu are not Shadow-Masked (they are drawn after the CRT blit on the primary, as today).

### 5.1 Why present lives in videosystem

The CRT pass is bound to a renderer and a `scene_target`. Cards must not each clone `present_scene()` and guess uniforms. The only code that sets GPU render state for Shadow Mask is videosystem’s present-output path.

Cards that currently apply their own scan filter when Shadow Mask is on (the direction PR #239 / later Second Sight work was heading) should **stop**. Submit the raw guest frame; videosystem’s present applies the mask.

## 6. Capture

`last_texture` on the primary renderer is not a capture API.

Each output may register `capture()` → `SDL_Surface *` (or videosystem readback of that output’s last presented guest target). Copy Screen and Save Screenshot:

1. Pick the focused video output (fall back to primary).
2. Call that output’s capture.
3. Scanline doubling is the producer’s contract: Apple Mega II still doubles; a 1:1 VGA or Videx 640×216 frame does not. That flag lives on the output’s source geometry, not a `card_picture_shown` boolean set by a post-Apple `draw`.

Clipboard BMP row padding (24 bpp, `width % 4` bytes) is a bugfix in the clipboard writer and is independent of this spec.

Growing screenshot/clipboard buffers for frames larger than 910×263 is plumbing for capture, not for compositing.

## 7. Events and mouse

Primary window events stay on the existing path (menu, sys, debugger, OSD, Apple dispatch).

Secondary video output events:

- Window close → card
- Resize → videosystem letterboxes that output from its stored `aspect_ratio` and recreates `scene_target` if the pixel size changed
- Mouse: `map_card_mouse()` remaps the pointer from the output’s `content` into **primary** `content` coordinates. The event then goes through the existing Apple mouse path, not the OSD
- Keys on a focused card window go to the Apple keyboard (same machine)

`content` on the primary remains the Apple guest hole for mouse mapping. A card whose picture has a border sets the `content` of its output to its active display; videosystem does not invent a second mouse coordinate space.

## 8. Mapping from today and from PR #239

| Mechanism | Keep? | Role |
|---|---|---|
| `frame_video_update()` in `gs2.cpp` | No | Becomes `video_system->frame()`. Scanner catch-up moves into the Mega II layer |
| Mega II as implicit owner of the video loop | No | Mega II is a layer on the primary output |
| `aspect_ratio` + `SDL_SetWindowAspectRatio` + `calculate_target_rect` | Yes, **per output** | Card supplies guest geometry; videosystem owns the constraint and letterbox |
| `register_frame_processor(weight)` | Yes, as exclusive layers on the **primary** | Case A |
| Card `return false` meaning “I am not claiming the primary” | Yes, as inactive exclusive / no primary layer | Case B |
| `card_monitor.place` (`separate` / `replace` / `beside`) | No | View policy belongs to the card or a user setting the card reads. `separate` is “I have another output.” `replace` is exclusive on primary. `beside` is two layers on primary (web / one-canvas), later |
| `card_monitor.draw` after the Apple frame loop | No | Layers + present replace “draw after Apple and maybe mutate `target`” |
| `card_monitor.event` / `.window` | Replace with output registry | Same needs, not a public struct of `std::function`s |
| `card_picture_shown` | No | Source geometry on the output |
| Skip CRT when card replaces Apple | No | Shadow Mask still runs on that output |
| `crt_shader_available() \|\| card_monitor.draw` | No | Availability is the GPU pass |

Videx auto-switch (AN0 + text claims the primary) remains case A until someone registers a second output and stops claiming.

VOC 640×400 exclusive remains case A until overlay/genlock is implemented as case C.

## 9. Out of scope (this proposal)

- Implementing VOC chroma-key / dissolve (the compositor must be able to express it; the filter can come later)
- Web side-by-side layout of two layers in one canvas
- Debugger hosted as a video output
- Videosystem as a general SDL window manager for non-video UI

## 10. Suggested implementation order

1. **Move the video loop into videosystem.** `run_one_frame()` only calls `video_system->frame()`. Fold `frame_video_update` + `update_display` + `present_scene` together. Mega II remains the weight-0 exclusive layer; scanner catch-up for step-into lives in that layer, not in `gs2.cpp`.
2. **Output registry:** primary is output 0; API to add/remove a secondary video output (window + renderer + scene_target + **per-output aspect constraint and letterbox**). Focus / minimize / screensaver use the list.
3. **Present per output**, including Shadow Mask on every video window. A dummy second window presenting a static texture is enough to prove CRT on both.
4. **Capture per output.** Move Copy Screen off global `last_texture`.
5. **Videx or Second Sight case B:** card registers an output and a layer there; Mega II keeps the primary. Apple window stays Apple.
6. **Layers on primary** (`base` / `overlay`) when VOC overlay is actually drawn.

PR #239 should not land as-is on this branch. Pieces that remain useful: clipboard buffer growth, BMP padding fix, screenshot buffer growth — those are capture plumbing (step 3), not `card_monitor`.
