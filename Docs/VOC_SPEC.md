# Apple II Video Overlay Card (VOC) — Cleanroom Specification

This document describes the Apple IIgs Video Overlay Card (VOC) as inferred from
the KEGS emulator implementation and related public material. It is intended as
a cleanroom hardware specification for implementers.

**Sources:** [`src/voc.c`](../src/voc.c), [`src/moremem.c`](../src/moremem.c),
[`src/video.c`](../src/video.c), [`doc/README.kegs.txt`](README.kegs.txt).
Register bit names and overlay/genlock semantics come from inline comments in
`voc.c` (attributed in KEGS to VOC development headers and public material).

**Legend:**

| Label | Meaning |
|-------|---------|
| **Implemented in KEGS** | Behavior observable in KEGS source |
| **Register-defined** | Register exists and is stored; pixel/video effect not emulated |
| **Inferred** | Derived from architecture or comments; not verified in KEGS |

---

## 1. Overview

The VOC is a slot-3 expansion card with its own **complete Mega II/VGC graphics
subsystem**. On real hardware it can render **any Apple II/IIgs graphics mode**
(lores, hires, double-hires, text, SHR) to the VOC monitor output, with
genlock/overlay compositing over external video.

**Implemented in KEGS:** VOC display changes apply to **SHR only** — 640×400
interlace mode and main-memory SHR source. VOC registers are stored but do not
affect lores/hires/text rendering paths.

A VOC-specific extension exploited by software is **640×400 SHR** using dual
shadow banks `$E0` and `$E1`. The hardware register name for this mode is
**interlace mode**; the KEGS implementation target is **progressive 60 Hz**
(see §5.4).

KEGS enables the card via config flag `g_voc_enable` rather than hardware
auto-detection (see §6).

### 1.1 Real Hardware vs KEGS Scope

| Capability | Real VOC | KEGS |
|------------|----------|------|
| Lores, hires, DHR, text on VOC output | Yes (independent Mega II/VGC) | No VOC-specific path |
| SHR on VOC output | Yes | Yes (standard aux source) |
| SHR main-memory source (`$C0B1` 5:4=`01`) | Yes | Yes (`ALL_STAT_VOC_MAIN`) |
| SHR 640×400 interlace mode | Yes (30 Hz fields) | Yes, progressive 60 Hz (`ALL_STAT_VOC_INTERLACE`) |
| Video overlay / genlock compositing | Yes | Stub (registers only) |
| Independent VOC vs GS video mode | Partial (see §1.2) | No — fully mirrored |

KEGS gates VOC display flags inside `video_all_stat_to_filt_stat` — they apply
**only when `ALL_STAT_SUPER_HIRES` is set** (`video.c` lines 722–724). The
`voc.c` header states: *"The only currently supported VOC feature is the SHR
interlaced display."*

### 1.2 Mode Coupling: VOC vs IIgs

**Inferred:** The VOC is **not a simple mirror** of GS video mode at all times.
Mode coupling is **partial**, through the GG bus, with VOC-specific overrides.

**Separate outputs:** The IIgs host VGC drives the GS monitor; the VOC's own
Mega II/VGC drives the VOC monitor. Apple IIgs Technical Note #70 states that
host `$C02E`/`$C02F` counters are **not synchronous** with VOC video output —
separate scan domains.

**Shared base mode (GG Bus Enable = 1, `$C0B1` bit 0):** **Inferred:** VOC
observes host video soft-switch writes — at minimum `$C023` (KEGS comment:
"ignores writes to `$C023`, etc." when bit 0 = 0). This implies the VOC VGC
snoops host `$C029` / `$C050`–`$C057` class registers for base mode selection
(text, lores, hires, SHR). Init sequences set `$C029` for SHR alongside VOC
registers.

**VOC-only overrides (independent of host display formatting):**

| Control | Register | Effect on VOC output only |
|---------|----------|---------------------------|
| SHR memory source | `$C0B1` 5:4 | Aux vs main vs interlaced bank selection |
| VOC linearization | `$C0B1` bit 3 (MainPageLin) | Separate from host `$C029` bit 6 |
| Interlace 640×400 | `$C0B1` 5:4=`11` + `$C0B5` bit 7 | VOC output path only |
| Overlay/genlock | `$C0B3`–`$C0B5` | VOC compositor only |

**Register-defined:** Clearing `$C0B1` bit 3 (e.g. write `$30`) stops VOC-side
memory linearization; the SHR buffer appears scrambled until re-enabled, even if
host `$C029` bit 6 remains set.

**GG Bus disabled (`$C0B1` bit 0 = 0):** **Inferred:** VOC ignores host video
I/O writes. Exact latched-mode behavior is not documented in KEGS.

**Practical model:**

- **Memory:** Always shared via `$E0`/`$E1` shadow — both subsystems read the
  same framebuffer data.
- **Base mode:** Coupled when GG bus enabled; typical software keeps host and
  VOC in the same base mode.
- **Output format:** VOC can extend SHR with interlace, alternate bank source,
  and overlay. The GS monitor may show 320×200 SHR while the VOC monitor shows
  640×400 interlaced SHR of the same shadow memory.
- **Full independence** (GS text + VOC hires simultaneously): architecturally
  plausible (separate VGC chips) but **not confirmed** in KEGS.

**Implemented in KEGS:** Single display, single `g_cur_a2_stat`. VOC register
changes patch host display state directly (`voc_update_interlace` →
`change_display_mode`). Fully mirrored — no independent VOC video mode.

### 1.3 Decoupled Mode Programming

**Inferred technique** — not implemented or tested in KEGS.

Software *may* achieve **VOC in SHR while the GS shows text** by toggling
**GG Bus Enable** (`$C0B1` bit 0).

**Terminology:**

| Term | Register | Purpose |
|------|----------|---------|
| **GG Bus Enable** | `$C0B1` bit 0 | VOC snoops (or ignores) host video soft-switch writes |
| **Memory shadow** | `$C035` + `$E0`/`$E1` banks | CPU writes to shadowed pages land in VOC framebuffer RAM — **independent of GG bus** |

Do not conflate GG bus with `$C035` shadowing. SHR framebuffer updates via bank
`$E0`/`$E1` (or aux/main shadow pages) work **regardless of GG bus state**.

**Proposed decoupling sequence:**

```
1. $C0B1 bit 0 ← 1          ; GG bus ON — VOC follows host video I/O
2. $C029 ← SHR              ; Both GS and VOC enter SHR
3. $C0B1/$C0B5 ← VOC opts   ; Interlace, MainPageLin, etc.
4. $C0B1 bit 0 ← 0          ; GG bus OFF — VOC freezes latched mode
5. soft switches ← text     ; GS monitor → text; VOC stays SHR (inferred)
6. Write SHR data to $E0/$E1 ; No GG bus needed for memory updates
```

**Important:** Re-enabling GG bus while the host is in text mode may re-sync
VOC to text, undoing decoupling. Keep GG bus **disabled** during normal
operation when modes must differ.

**Unverified caveats:**

- Whether VOC **latches** base mode on GG bus falling edge vs simply stops
  receiving updates.
- Host `$C023` scan interrupts may not align with VOC beam when GG bus is off;
  use `$C0B0` for VOC timing (per TN #70).

```mermaid
sequenceDiagram
  participant SW as Software
  participant GS as HostVGC
  participant VOC as VOC_VGC
  SW->>VOC: C0B1 bit0=1 GG bus on
  SW->>GS: C029 SHR
  SW->>VOC: snooped SHR
  SW->>VOC: C0B1/C0B5 VOC format
  SW->>VOC: C0B1 bit0=0 GG bus off
  SW->>GS: soft switches text
  Note over GS: GS monitor text
  Note over VOC: VOC frozen SHR
  SW->>SW: write E0/E1 shadow RAM
  Note over VOC: reads updated SHR data
```

### 1.4 Architecture

```mermaid
flowchart LR
  subgraph host [IIgs Host]
    CPU[65816 CPU]
    MainMem[Main/Aux RAM banks 0/1]
    ShadowE0[Bank E0 shadow RAM]
    ShadowE1[Bank E1 shadow RAM]
  end
  subgraph voc [VOC Slot 3]
    DevSel["DevSel C0B0-C0BF"]
    VOCVGC[VOC VGC/MegaII]
    GenLock["GenLock + Key/Dissolve stub"]
  end
  Slot3ROM["Slot3 built-in ROM C300-C3FF"]
  CPU -->|writes shadow pages| ShadowE0
  CPU -->|writes shadow pages| ShadowE1
  CPU --> DevSel
  ShadowE0 --> VOCVGC
  ShadowE1 --> VOCVGC
  DevSel --> VOCVGC
  ExternalVideo[External NTSC/RGB] --> GenLock
  VOCVGC --> GenLock
  GenLock --> VOCMonitor[VOC Monitor Output]
  host --> GSMonitor[IIgs Monitor Output]
```

---

## 2. Slot and I/O Map

**No VOC-specific `$CNxx` ROM.** The VOC occupies slot 3 but does not provide
card firmware in the `$C300`–`$C3FF` I/O-select range. That range remains the
**IIgs built-in slot 3 ROM** (80-column firmware), served by `c3xx_read` in
`moremem.c` from `g_rom_fc_ff_ptr[0x3c300+]`. VOC control is exclusively via
**device-select** registers at `$C0B0`–`$C0BF`.

| Region | Address Range | Owner | Function | KEGS |
|--------|---------------|-------|----------|------|
| Device Select (slot 3) | `$C0B0`–`$C0BF` | VOC | Control/status registers | Implemented |
| I/O Select (slot 3) | `$C300`–`$C3FF` | IIgs firmware | Built-in slot 3 ROM (80-col) | Standard ROM path |

**Related host registers (not VOC-owned, required for SHR):**

| Register | Address | Role |
|----------|---------|------|
| New Video | `$C029` | Bit 7 = SHR enable; bit 6 = host-side memory linearization |
| Shadow | `$C035` | Controls which host pages shadow into `$E0`/`$E1` |
| Scan/video IRQ | `$C023` | VGC scan-line and 1-second interrupts; gated by `$C0B1` bit 0 |

Per Apple TN #70: host Mega II counters at `$C02E`/`$C02F` synchronize to
IIgs video, **not** VOC video output. Use VOC status register `$C0B0` for
VOC-output beam timing.

---

## 3. Device-Select Registers (`$C0B0`–`$C0BF`)

All registers below are accessed via slot 3 device select. Unlisted offsets
within `$C0B0`–`$C0BF` are undocumented in KEGS.

### `$C0B0` — Status / VBL Acknowledge

**Read (R/O when VOC enabled):**

| Bit | Name | Meaning |
|-----|------|---------|
| 2 | InVBL | 1 = in vertical blanking |
| 3 | VideoDetected | 1 = external video detected |
| 4 | GenLocked | 1 = video genlocked |
| 5 | Field | 0 = field 0, 1 = field 1 |
| 6 | VBLIntPending | VBL interrupt request pending |
| 7 | LineIntPending | Line interrupt request pending |

**Implemented in KEGS:** Bits 2 and 5 computed from host VBL state
(`voc_read_reg0`). Bits 3–4, 6–7 not fully modeled.

**Write:** Write `$00` to clear VBL interrupt. Other write values are invalid.

### `$C0B1` — Mode Control

| Bit | Name | R/W | Function |
|-----|------|-----|----------|
| 0 | GGBusEnable | R/W | 1 = VOC observes host `$C023` etc.; 0 = ignores |
| 2 | OutChromaFilter | R/W | 0 = chroma filter enabled; 1 = disabled; also TextMonoOver when bit 5 set |
| 3 | MainPageLin | R/W | 1 = VOC-side SHR memory linearization (like `$C029` bit 6) |
| 5:4 | SHRSource | R/W | `00` = Aux (`$E1`); `01` = Main; `11` = Interlaced dual-bank |
| 6 | VBLIntEnable | R/W | Enable VBL interrupts |
| 7 | LineIntEnable | R/W | Enable line interrupts |

**Reset value:** `$0D` (GG Bus + MainPageLin enabled).

**Mode decode** (`voc_update_interlace`):

| Condition | Mode |
|-----------|------|
| `(reg1 & $30) == $30` AND `(reg5 & $80)` | Interlace mode (640×400) |
| `(reg1 & $30) == $10` | Main-memory SHR source |
| `(reg1 & $30) == $00` | Standard aux SHR (`$E1`) |

### `$C0B3` — Dissolve Control

| Field | Bits | Function |
|-------|------|----------|
| KeyDissolve | 2:0 | 0 = 100% graphics, 7 = 100% video |
| EnhancedDissolve | 3 | 1 = enhanced dissolve enabled |
| NonKeyDissolve | 6:4 | 0 = 100% graphics, 7 = 100% video |
| OutputSetupDisabled | 7 | 0 = output setup enabled |

**Reset (hardware / KEGS):** `$07`. **GSSquared:** `$00` (both dissolves 100% graphics) so the host camera stays idle until guest software writes a non-zero dissolve. VideoMix / Tool 33 still program `$07` when they want punch-through.

### `$C0B4` — Key Color (Green / Blue)

| Field | Bits |
|-------|------|
| KeyColor Blue | 3:0 |
| KeyColor Green | 7:4 |

**Reset:** `$00`.

### `$C0B5` — Key Color (Red) and Output Control

| Bit | Name | Function |
|-----|------|----------|
| 3:0 | KeyColorRed | Key color red component |
| 4 | OutExtBlank | 0 = graphics blanking; 1 = external blanking |
| 5 | GenLockDisable | 0 = genlock enabled; 1 = disabled |
| 6 | KeyColorEnable | 1 = key color enabled (see note) |
| 7 | InterlaceEnable | 1 = interlace mode (requires `$C0B1` 5:4 = `11`) |

**Reset:** `$40`.

**Bit 6 polarity (observed, contradicts KEGS):** KEGS comments call bit 6
`KeyColorDisable` with 0 = enabled. Apple's software says otherwise. Tool 33
writes `$4F` to `$C0B5` at GS/OS startup, and the VideoMix NDA never calls
`VDKeyControl`, yet VideoMix's Key slider works on hardware. VideoMix's white
pick leaves `$C0B3=$07 $C0B4=$FF $C0B5=$4F`. The reset trio `$C0B3=$07`,
`$C0B4=$00`, `$C0B5=$40` is the owner's-guide default: key black, Key = video,
Non-Key = graphics. GSSquared treats bit 6 set as key enabled.

### `$C0B6` — Hue / Saturation Adjust

**Register-defined** — write sequences trigger adjustment:

| Sequence | Action |
|----------|--------|
| `$08`, `$09`, `$08` | Hue increment |
| `$0A`, `$0B`, `$0A` | Hue decrement |
| `$04`, `$05`, `$04` | Saturation increment |
| `$06`, `$07`, `$06` | Saturation decrement |
| `$00` | AdjSave |

Bit 3 = hue; bit 2 = saturation.

### Detection Reads

These offsets return `$00` on VOC (used by detection code for other cards):

| Address | Probed by |
|---------|-----------|
| `$C0B7` | Uthernet 2 detection |
| `$C0B8` | Second Sight detection (Second Sight returns `$01`) |
| `$C0BD` | A2OSX Uthernet 1 detection |

---

## 4. Memory Architecture

### 4.1 Shadow Banks

**Implemented in KEGS:** VOC maintains **128 KB** of slow-side RAM as IIgs banks
**`$E0`** (first 64 KB) and **`$E1`** (second 64 KB). Host CPU reads/writes to
`$E0xxxx` / `$E1xxxx` are redirected through the IIgs shadow mechanism
(`setup_pageinfo`, `fixup_ramwrt`, `fixup_shadow_shr` in `moremem.c`).

- Pages `$0400`–`$07FF` and `$2000`–`$9FFF` in banks `$E0`/`$E1` mirror host
  aux/main depending on `$C035` shadow bits and RAMRD/RAMWRT.
- KEGS: `g_slow_memory_ptr[0..0x1FFFF]` — offset `0x00000` = bank `$E0`,
  `0x10000` = bank `$E1`.

Memory shadowing via `$C035` is **independent of GG Bus Enable** (`$C0B1`
bit 0).

### 4.2 SHR Framebuffer Layout

Standard Apple IIgs SHR layout within `$2000`–`$9FFF` in each bank:

| Range | Content |
|-------|---------|
| `$2000`–`$9CFF` | Pixel data (160 bytes/line × 200 lines) |
| `$9D00`–`$9DFF` | Scan-line control bytes (one per line) |
| `$9E00`–`$9FFF` | Color palettes (16 palettes × 32 bytes) |

In interlace mode, each bank carries **independent** scan bytes and palettes.

---

## 5. Functional Modes

### 5.1 Standard Graphics Modes (Real Hardware)

**Inferred:** The VOC's independent Mega II/VGC renders all standard Apple
II/IIgs modes to the VOC monitor, controlled by host soft switches (`$C029`,
`$C050`–`$C057`, etc.) when GG bus is enabled. Genlock/overlay (`$C0B3`–
`$C0B5`) composites whichever mode is active over external video.

**Implemented in KEGS:** No VOC-specific path for non-SHR modes. Host display
handles lores/hires/text normally; VOC registers have no effect.

### 5.2 Standard SHR (Aux Source)

- `$C029` bit 7 = 1 (SHR enabled)
- `$C0B1` bits 5:4 = `00`
- Display source: bank `$E1` (`g_slow_memory_ptr + 0x10000`)
- Resolution: 320×200 or 640×200 per scan-byte bit 7

### 5.3 Page-Switch Mode (SHR Source Select)

- `$C0B1` bits 5:4 = `01` — main memory as SHR display source
- **Implemented in KEGS:** SHR fetched from bank 0 (`$E0` shadow) via
  `ALL_STAT_VOC_MAIN` (`video.c` line 1721)
- `$C0B1` bit 3 (MainPageLin) must be 1 for linear `$2000`–`$9FFF` addressing
- Selects which shadow bank feeds VOC output (`$E1`/aux vs `$E0`/main); not a
  runtime page flip

**Naming:** KEGS `CHANGES.txt` calls this unreleased mode **"Fat Screen"** —
Kent Dickey's informal label, not register or Apple terminology. Prefer
**"main-memory SHR source"** or **"page-switch mode"**.

### 5.4 Interlace Mode (640×400 SHR)

Hardware register name: **interlace mode**. Implementation target: **progressive
60 Hz** (both fields composited every frame).

**Enable sequence** (from `README.kegs.txt`):

```
$C029 ← $C1    ; SHR + host linearization
$C0B1 ← $39    ; GG Bus, SHRSource=11 (bits 5:4)
$C0B5 ← $80    ; InterlaceEnable (bit 7)
```

**Field mapping** (`redraw_changed_super_hires` in `video.c`):

| Line parity | Source bank | Base address | Palette |
|-------------|-------------|--------------|---------|
| Even (0, 2, …) | `$E1` (aux) | `$E12000` | `$E19E00` |
| Odd (1, 3, …) | `$E0` (main) | `$E02000` | `$E09E00` |

**Timing:**

| Aspect | Real VOC hardware | Implementation target |
|--------|-------------------|----------------------|
| Refresh | True interlace: one field per ~16 ms, 30 Hz effective | Progressive 60 Hz: both fields every frame |
| Field offset | Odd field shifted down one scan line | Fixed line parity (even=`$E1`, odd=`$E0`) |
| Register name | `$C0B1` 5:4=`11` + `$C0B5` bit 7 | Same — retain "interlace mode" name |

30 Hz field alternation is **not implemented by design**.

Resolution: 640×400 (2 bits/pixel) or 320×400 (4 bits/pixel) per standard SHR
scan-byte format.

### 5.5 Video Input Mixing

**KEGS:** Register-defined — registers stored; compositing not rendered.

**GSSquared:** compositor case C — host camera as **base**, Mega II as
**overlay**, guest chroma-key + dissolve in a GPU fragment shader. 640×400
interlace remains exclusive case A and does not use this path.

Hardware overlay pipeline (real VOC):

1. External NTSC/RGB input digitized; `$C0B0` bits 3–4 report VideoDetected /
   GenLocked.
2. Genlock (`$C0B5` bit 5, `GenLockDisable`) **slaves the VOC output’s H/V**
   to the incoming signal. Overlay then punches Apple graphics through that
   picture.
3. Key color (`$C0B4`/`$C0B5`) marks transparent pixels.
4. KeyDissolve / NonKeyDissolve (`$C0B3`) blend graphics and live video.
5. `$C0B5` bit 4 (OutExtBlank) selects graphics vs external blanking.
6. **Optional loopback** (**Inferred**): VOC output fed back as input to build
   a sprite/overlay layer.

Typical education use: live camera / tape / laserdisc as the picture, Apple
text or graphics on top.

#### GSSquared: camera (not hardware genlock)

Do **not** slave the 14M clock to the camera. GSSquared stays at Apple NTSC
frame rate (~59.9227 Hz, `16688154` ns/frame). The camera is sampled once per
Apple frame.

**Host capture** is SDL3 camera (`SDL_OpenCamera` / `SDL_AcquireCameraFrame` /
`SDL_ReleaseCameraFrame`). HDMI grabbers show up as cameras. A `.mp4` is a
decoder, not this API. First device, native spec closest to **640×480** at
60 Hz or 59.94 Hz (`60000/1001`). No picker. Web/emscripten has no camera.

`SDL_CameraSpec` lets software **request** a rate as
`framerate_numerator` / `framerate_denominator`. `SDL_OpenCamera` picks the
**closest hardware mode**. SDL will not drop or duplicate frames to hit the
request; `SDL_GetCameraFormat` is the actual rate. `SDL_AcquireCameraFrame` is
non-blocking. Common menus: 30/1, 60/1, 60000/1001 (59.94). Almost nothing
offers 59.9226. HDMI capture follows the *source*, not the spec.

**59.9227 vs source rate is a queue, not a clock:**

| Source | vs Apple frame | Policy |
|--------|----------------|--------|
| 60.00 | ~0.13% fast (one extra frame ~every 13 s) | Drain to latest; drop extras |
| 59.94 | ~0.03% fast | Same, rarer |
| 30 | half rate | Hold last frame for two Apple frames |

Each `compose_output`, acquire until empty, keep the newest surface, blit as
base. If nothing new, reuse last. Do not stall the emu waiting for the camera.
`$C0B0` VideoDetected / GenLocked mean “device open and permitted” / “got a
frame recently,” not true H/V lock.

The camera stays open while the VOC is installed. Frames are acquired only
when genlock is on, 640×400 is off, and some dissolve would show video (key
on with `KeyDissolve` > 0, or `NonKeyDissolve` > 0). Cold-start `$C0B3=$00`
so both dissolves are 100% graphics until guest software writes a mix.
macOS camera permission applies (`NSCameraUsageDescription`); denied
permission or unplug does not stall — overlay simply does not run.

**Compositor:** Mega II exclusive yields unless 640×400 is on. Camera `base`
into the bordered content hole; Mega II `overlay`. Overlay-active forces the
RGB color engine so the key sees VGC DAC palette values, not NTSC/GS-composite
decode.

#### GSSquared: chroma-key shader

Keying is **shader-only**. No CPU `RenderReadPixels` path, no classic-renderer
fallback. Without an SDL GPU renderer (Metal / D3D12 / Vulkan) the overlay
does not mix: opaque Apple or skip-Apple only. A second CPU implementation
would be unused on every shippable host and doubles the mix logic.

**Pass:** not a CRT-style post. Camera is already the opaque dest (possibly
into `scene_target` if the CRT shader is on). Bind a VOC `GpuFragmentPass`
for the Mega II overlay blit, then unbind. One sampler: the Apple texture
being drawn. Camera is not sampled. CRT still runs later on the whole scene.

**Fragment job:** RGB unchanged; rewrite alpha; `SDL_BLENDMODE_BLEND`
(`src * a + dest * (1 - a)`).

| Condition | Dissolve |
|-----------|----------|
| `$C0B5` bit 6 set and pixel matches key | `KeyDissolve` (`$C0B3[2:0]`) |
| else | `NonKeyDissolve` (`$C0B3[6:4]`) |

Match is RGB444 from `$C0B4` (green/blue nibbles) and `$C0B5[3:0]` (red).
Palette RGB is `n << 4 | n` (`n * 17`). A pixel matches if each 8-bit
channel is within **20** of that reconstructed key. Alpha is
`a = ((7 - d) * 255) / 7` (`0` = opaque graphics, `7` = full video).

**Sampling:** key at Apple texel size (1:1 TARGET, nearest). Then blit that
RGBA with the normal dest scale (`LINEAR` / FUZZ or `PIXELART`). Linear on
the keyed pass itself would filter 640 dither into mid-grays that miss the
key. Scaling after the compare keeps punch-through and the FUZZ look.

**Uniforms** (16-byte padded cbuffer, same SDL GPU layout as CRT/NTSC):

| Field | Meaning |
|-------|---------|
| `key_rgb` | `(nibble * 17) / 255` |
| `slop` | `20 / 255` |
| `key_alpha` / `nonkey_alpha` | precomputed `((7-d)*255/7)/255` |
| `key_on` | 0 or 1 |

**C++ shortcuts (no shader):** key off and NonKey = 0 → ordinary opaque blit;
key off and NonKey = 7 → skip Apple (100% video); key on and both dissolves
0 → opaque blit.

**Assets:** `assets/shaders/voc.frag.hlsl` (TEXCOORD0/TEXCOORD1, cbuffer
space3, texture space2). Commit `voc.frag.metal` from
`scripts/compile_shaders_macos.sh voc`; `voc.frag.dxil` / `.spv` from
Windows `scripts/compile_crt_shader.sh all voc`.

**Out of scope:** enhanced dissolve, analog YUV key, hue/sat, two-texture
mix (camera is already dest).

### 5.6 Dual-Monitor Mode

**Inferred:**

- **IIgs monitor:** normal host Mega II/VGC output.
- **VOC monitor:** VOC composite/RGB output after genlock/overlay processing.
- Full VideoMix-style overlay operation requires two monitors.

**Implemented in KEGS:** Single emulator window; no dual physical monitor
support.

**GSSquared:** Display → Card Monitor. **Primary** is the KEGS-style single
window (VOC exclusive/overlay on the Apple window). **Separate** opens an extra
window as the VOC monitor: 640×400 exclusive, or camera base + Mega II overlay,
or opaque Mega II pass-through. The Apple window keeps Mega II (`overlay_active`
is cleared while composing primary). Extra outputs cannot sample another
window's SDL textures; `render_frame` copies into that output's upload texture
and runs its own VOC chroma-key shader.

---

## 6. Initialization and Detection

### 6.1 Interlace Mode Init

Minimal sequence (§5.4). In KEGS, also set `Enable VOC = Enabled` in the
configuration panel (`g_voc_enable = 1`).

Monitor debugger example (from `README.kegs.txt`):

```
CALL -151
c029:c1       ; Turn on SHR
c0b1:39       ; SHRSource=11, GG Bus enabled
c0b5:80       ; InterlaceEnable
```

### 6.2 Register Reset Values

From `voc_reset()`:

| Register | Value | Notes |
|----------|-------|-------|
| `$C0B1` | `$0D` | GG Bus + MainPageLin |
| `$C0B3` | `$07` hardware / `$00` GSSquared | Hardware punch-through; GSSquared idle until guest mixes |
| `$C0B4` | `$00` | |
| `$C0B5` | `$40` | |
| `$C0B6` | `$00` | |

### 6.3 Presence Detection

Software probes `$C0B0`–`$C0BF` via slot 3 device-select addressing. Common
detection code also tests `$C0B7`, `$C0B8`, `$C0BD` for absence of Uthernet
or Second Sight signatures.

**Implemented in KEGS:** No auto-detection; explicit config enable required.

---

## 7. Mode Selection Truth Table

| `$C0B1` 5:4 | `$C0B5` 7 | Result |
|-------------|-----------|--------|
| `00` | x | Aux SHR (`$E1`) |
| `01` | x | Main-memory SHR source (`$E0`) |
| `11` | 0 | Undefined; KEGS treats as aux |
| `11` | 1 | 640×400 interlace mode (progressive 60 Hz) |

---

## 8. KEGS Implementation Matrix

| Feature | Status |
|---------|--------|
| `$C0B0`–`$C0B6` read/write storage | Yes |
| Interlace mode 640×400 (progressive 60 Hz) | Yes |
| Main-memory SHR source (`SHRSource`=01) | Yes |
| Video input mixing / genlock / dissolve | Stub (registers stored, no compositing) |
| VOC firmware at `$C300`–`$C3FF` | No (built-in IIgs slot 3 ROM only) |
| Non-SHR modes on VOC output path | No |
| True hardware 30 Hz field interlace | No (by design) |
| Independent VOC vs GS video mode | No (fully mirrored) |
| Dual physical monitors | N/A (single window) |
| VBL/line IRQ delivery | Partial (status bits incomplete) |

---

## 9. Source Code Cross-References

| File | Relevant content |
|------|------------------|
| `src/voc.c` | Register I/O, mode decode, reset |
| `src/video.c` | SHR rendering, interlace field mapping (lines 1713–1726) |
| `src/moremem.c` | Shadow bank setup (lines 901–915), device-select routing (1395–1400) |
| `src/defcomm.h` | `ALL_STAT_VOC_INTERLACE`, `ALL_STAT_VOC_MAIN` flags |
| `doc/README.kegs.txt` | User-facing VOC init instructions |

---

## 10. References

- KEGS source: `src/voc.c`, `src/video.c`, `src/moremem.c`
- Apple IIgs Technical Note #70 (Fast Graphics Hints) — VOC video timing independence
- Apple II Video Overlay Card product description (discontinued Apple hardware)
- KEGS `doc/README.kegs.txt`, `doc/CHANGES.txt`

## 11. Todo List

- Build the shader on windows and linux
- Need UI for selecting the video source to overlay/mix
