# Video Overlay Card (VOC)

The Apple IIgs Video Overlay Card sits in **slot 3** and can display **640×400 SHR** by interlacing the two 32K Super Hi-Res buffers in banks `$E0` and `$E1`.

GSSquared implements that interlace mode as a **progressive 60 Hz** composite (both fields every frame), matching KEGS. Overlay (case C) composites the host camera under Mega II video with guest chroma-key. The card has **no slot ROM** — `$C300`–`$C3FF` stays the built-in IIgs 80-column firmware. Control is only via device-select `$C0B0`–`$C0BF`.

Second Sight also uses slot 3; pick one or the other in the config.

## How to enable it

### In the config editor

1. At System Select, open **+** or **Edit…**.
2. Choose an **Apple IIgs** platform (ROM 01 or ROM 03).
3. Click **slot 3** and pick **Video Overlay Card**.
4. **Save** the `.gs2` config, then launch it.

### In a `.gs2` file

```toml
[[cards]]
slot = 3
card = "voc"
```

## Enable 640×400 interlace

From the monitor (`CALL -151`) or guest software:

```
C029:C1       ; SHR + host linearization
C0B1:39       ; SHRSource=11, GG Bus enabled
C0B5:80       ; InterlaceEnable
```

Even lines come from `$E12000` (aux); odd lines from `$E02000` (main). Each bank has its own scan-line control bytes and palettes. Disable interlace (clear `$C0B5` bit 7, or leave `$C0B1` 5:4 other than `11`) to return to normal IIgs video.

640×400 remains **exclusive** on the VOC picture: it does not mix camera overlay.

**Display → Card Monitor** (same menu as Videx):

- **Off:** the Apple window stays the regular IIgs picture, and the VOC picture does not show.
- **Primary:** VOC picture is the Apple window. 640×400 replaces Mega II; camera overlay keys Mega II over the camera in that window.
- **Separate:** extra window is the VOC monitor (640×400, or camera + keyed GS video, or pass-through graphics). The Apple window stays the regular IIgs picture. See [Two monitors](Displays.md#two-monitors) to copy either picture.

Detection reads at `$C0B7`, `$C0B8`, and `$C0BD` return `$00` so Uthernet / Second Sight probes do not see those cards.

## Overlay (camera + Mega II key)

On desktop, open **F4 → Connections → Video Overlay Card** and click the current input. Choose a camera or capture device to switch immediately. **Automatic** uses the first camera reported by SDL. **Off** closes the camera and leaves the card’s 640×400 mode available. Press Escape to cancel the picker.

Choosing a camera alone leaves the Apple picture unchanged. Run IIgs software such as Apple VideoMix and enable video mixing to see the camera behind the graphics.

GSSquared remembers this choice in the host settings. If a selected device is missing, the panel shows **Unavailable** and waits for it to return. Cameras with identical names are numbered in the order SDL reports them. Check the selection if that order changes. The panel also reports permission and open failures.

When the VOC is installed, genlock is enabled (`$C0B5` `GenLockDisable` = 0), 640×400 interlace is off, and a host camera is open and permitted, GSSquared uses compositor **case C** ([VOC_SPEC.md](VOC_SPEC.md) §5.5):

1. **Base:** selected SDL3 camera, native spec closest to **640×480** at 60 Hz or 59.94 Hz (`60000/1001`). Web/emscripten has no camera.
2. **Overlay:** Mega II (normal IIgs video) keyed over that picture.

`$C0B0` bit 3 (`VideoDetected`) means the camera is present and permitted; bit 4 (`GenLocked`) means a frame was received recently. The 14M clock is **not** slaved to the camera. The selected camera stays open while the VOC is installed. Frames are acquired only when genlock is on, 640×400 is off, and some dissolve would show video (key on with `KeyDissolve` > 0, or `NonKeyDissolve` > 0).

The mix is a GPU fragment shader: key at Apple texel size, then scale that RGBA with the normal FUZZ/PIXELART blit over the camera. There is no CPU readback path; without an SDL GPU renderer there is no per-pixel key — only opaque Apple or skip-Apple.

Chroma-key uses `$C0B3`–`$C0B5`:

- `$C0B5` bit 6 set turns keying on. KEGS labels this bit the other way; VideoMix and Tool 33 behavior show set = enabled ([VOC_SPEC.md](VOC_SPEC.md) `$C0B5` note).
- RGB444 from `$C0B4` (green/blue nibbles) and `$C0B5[3:0]` (red).
- Each Apple SHR pixel (RGB, before any composite monitor emulation) matches if each channel is within a small tolerance of the key nibble.
- Keyed pixels use `KeyDissolve`; others use `NonKeyDissolve` (`0` = 100% graphics, `7` = 100% video).
- Key off: every pixel uses `NonKeyDissolve`.

Hardware reset is `$C0B3=$07` (Key = video, Non-Key = graphics) with key on, i.e. punch-through black. GSSquared cold-starts `$C0B3` at `$00` so both dissolves are 100% graphics and camera frames are first acquired when guest software writes a non-zero dissolve. Enhanced dissolve, hue/sat, and analog YUV key are not implemented.

macOS asks for camera permission (`NSCameraUsageDescription`). Denied permission or an unplugged camera does not stall the emulator; overlay simply does not run.

Guest software that exercises overlay:

- `Apple II Video Overlay Card Test 1.0.po`
- `Apple Videomix 683-5102-C.po`

## Further reading

- Hardware/register spec: [VOC_SPEC.md](VOC_SPEC.md)
- Hand-editing configs: [Writing Config Files Manually](ConfigFiles.md)
