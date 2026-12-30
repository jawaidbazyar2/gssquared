# System Config TOML (`.gs2`)

Implemented on-disk schema for user-created system configurations. Maps to `SystemConfig_t` in `src/systemconfig.hpp`, slot device IDs in `src/Device_ID.hpp` / `src/devices.cpp`, and initial disk mounts handled by `Mounts::mount_media()` in `src/util/mount.cpp`.

This is the **schema reference** for the live `.gs2` format. For a how-to, start with [Writing Config Files Manually](ConfigFiles.md) and [Creating Custom System Configs](ConfigEditor.md). The visual editor and File → Launch Config… load and save this format.

## File identity

| Item | Value |
|------|-------|
| Extension | `.gs2` |
| Format | TOML 1.0 |
| Default location | `Documents/GSSquared/` (user-visible; seeded and migrated here on startup) |
| Related formats | Project X files (arqyv-generated) are a separate, forward-compatible format |

Every file MUST begin with a format version so future loaders can migrate or reject old files:

```toml
gs2_version = 1
```

Unknown `gs2_version` values are a hard error. Loaders MAY accept a range of versions if they implement migration.

TODO: on the first invocation of GS2 copy some default extra configs into the local user systems folder.

---

## Top-level schema

Corresponds to `SystemConfig_t` plus per-card configuration and disk mounts:

```c
struct SystemConfig_t {
    const char *name;
    PlatformId_t platform_id;
    bool builtin;
    clock_set_t clock_set;
    video_scanner_t scanner_type;
    const char *description;
    const char *id;                 // machine identity (UUID)
    device_id slot_devices[NUM_SLOTS];  // slots 0–7, derived from [[cards]]
    clock_mode_t clock_mode;           // optional host speed; INVALID if omitted
    int display_monitor;               // optional monitor; DISPLAY_MONITOR_UNSET if omitted
    std::map<std::string, std::string> card_properties[NUM_SLOTS];  // extra keys on each [[cards]] entry
};

typedef struct {
    uint16_t slot;
    uint16_t drive;
    std::string filename;
} disk_mount_t;
```

| TOML key | Type | Required | Maps to | Notes |
|----------|------|----------|---------|-------|
| `gs2_version` | integer | yes | — | Format version (currently `1`) |
| `id` | string | no* | `id` | Machine identity (UUID). See [Machine identity](#machine-identity) |
| `name` | string | yes | `name` | Display name on System Select tile |
| `description` | string | no | `description` | Short subtitle / tooltip text |
| `platform` | string | yes | `platform_id` | See [Platform](#platform) |
| `clock` | string | no | `clock_set` | Default from platform if omitted |
| `scanner` | string | no | `scanner_type` | Default from platform if omitted |
| `speed` | string | no | `clock_mode` | Host CPU speed; omit → platform default. See [Speed](#speed) |
| `display` | string | no | `display_monitor` | Monitor type; omit → composite, or RGB on IIgs. See [Display](#display) |
| `builtin` | boolean | no | `builtin` | Always `false` for user files; omit or set explicitly |
| `[[cards]]` | array of tables | no | `slot_devices[]` + per-card config | Hardware only; see [Cards](#cards) |
| `[[storage]]` | array of tables | no | `disk_mount_t[]` | All pre-mounted disks; see [Storage](#storage) |
| `[[connections]]` | array of tables | no | serial port attachments | Virtual devices on serial ports; see [Connections](#connections) |
| `bram` | string | no | IIgs battery RAM | 512 hex digits (256 bytes). Root key; must appear before any `[[cards]]` / `[[storage]]` / `[[connections]]`. Written on machine close. |

\*If `id` is missing on load, GSSquared mints a UUID and rewrites the file when writable. After load, every config has an `id`.

### Machine identity

`id` is a stable UUID that identifies the *machine*, not the filename. Apple IIgs battery RAM (Control Panel / NVRAM) is stored in the `.gs2` itself:

```toml
bram = "00010203...ff"   # 512 hex digits, 256 bytes; omitted until the machine has run
```

The emulator writes the `.gs2` (including `bram`) when the machine is closed.

| Behavior | Result |
|----------|--------|
| Copy / move the `.gs2` | BRAM travels with the file |
| Save As (different path in editor) | New `id`; BRAM bytes are copied into the new file |
| Reseed shipped default from assets | Existing user `.gs2` (and its `bram`) is left untouched |

On startup, GSSquared copies `PrefPath/SystemConfigs/*.gs2` into `Documents/GSSquared/` (without overwriting files already there) and rewrites disk/connection paths relative to the new location. Leftover `<stem>.bram` sidecars and `PrefPath/bram/<id>.bin` files are imported into `bram` when missing.

Shipped configs under `assets/gs2/` and builtin selector tiles have fixed UUIDs.

Motherboard-resident devices (keyboard, display, speaker, IIe memory, IIgs ADB/RTC/Ensoniq/SCC/IWM, etc.) are composed automatically from `platform` during `transition_to_emulation()`, matching current built-in behavior. Only slot cards appear in `[[cards]]`.

**Separation of concerns:**

- `[[cards]]` — what hardware is installed.
- `[[storage]]` — what disk images are mounted (`slot` + `drive`), matching `Mounts`.
- `[[connections]]` — what virtual device is attached to each serial port (`port` or `slot` + `port`), matching however serial ports register at runtime (same pattern as `Mounts` for disks).

There is no storage- or serial-attachment data on card entries (except legacy parallel `output`, which is parsed but unused; prefer `[[connections]]`).

---

## Platform

String enum → `PlatformId_t` (`src/PlatformIDs.hpp`):

| TOML value | C enum | Typical use |
|------------|--------|-------------|
| `"apple2"` | `PLATFORM_APPLE_II` | Original Apple ][ |
| `"apple2plus"` | `PLATFORM_APPLE_II_PLUS` | Apple ][+ |
| `"apple2e"` | `PLATFORM_APPLE_IIE` | Apple IIe |
| `"apple2e_enhanced"` | `PLATFORM_APPLE_IIE_ENHANCED` | Enhanced //e |
| `"apple2e_65816"` | `PLATFORM_APPLE_IIE_65816` | //e with 65816 accelerator |
| `"apple2gs"` | `PLATFORM_APPLE_IIGS` | Apple IIgs |

Loaders SHOULD reject `clock = "pal"` on `"apple2gs"` (PAL clock is not applicable to GS in current code).

---

## Clock

String enum → `clock_set_t` (`src/NClock.hpp`):

| TOML value | C enum |
|------------|--------|
| `"ntsc"` | `CLOCK_SET_US` |
| `"pal"` | `CLOCK_SET_PAL` |

If omitted, use `"ntsc"`.

---

## Video scanner

String enum → `video_scanner_t` (`src/devices/displaypp/VideoScanner.hpp`):

| TOML value | C enum | Typical platform |
|------------|--------|------------------|
| `"apple2"` | `Scanner_AppleII` | II, II+ |
| `"apple2e"` | `Scanner_AppleIIe` | IIe, Enhanced //e |
| `"apple2e_pal"` | `Scanner_AppleIIePAL` | PAL //e |
| `"apple2gs"` | `Scanner_AppleIIgs` | IIgs, 65816 //e |

If omitted, derive from `platform` and `clock` (e.g. PAL //e → `"apple2e_pal"`).

---

## Speed

String enum → `clock_mode_t` (`src/NClock.hpp`). This is **host** emulator speed (F9 / OSD / editor), not the IIgs guest `$C036` bit.

| TOML value | C enum |
|------------|--------|
| `"1.024mhz"` | `CLOCK_1_024MHZ` |
| `"2.8mhz"` | `CLOCK_2_8MHZ` |
| `"7.159mhz"` | `CLOCK_7_159MHZ` |
| `"14.3mhz"` | `CLOCK_14_3MHZ` |
| `"ludicrous"` | `CLOCK_FREE_RUN` |

If omitted, use `platform_info.default_clock_mode` (1.024 MHz on II/IIe, 2.8 MHz on IIgs). Runtime F9 / OSD / Insert changes are session-only and are not written back on quit.

Neil `machine.speed` (Hz, e.g. `2800000`) maps to the nearest of the four fixed rates; `0` maps to ludicrous.

---

## Display

String enum → `display_monitor_t` / `MenuMonitorID`. Same five choices as the config editor monitor row.

| TOML value | Monitor |
|------------|---------|
| `"composite"` | NTSC color (`DM_ENGINE_NTSC`) |
| `"rgb"` | RGB (`DM_ENGINE_RGB`) |
| `"green"` | Mono green |
| `"amber"` | Mono amber |
| `"white"` | Mono white |

Aliases accepted on load (including Settings `video.mode`): `color` / `ntsc` → composite; `mono` → green.

If omitted: NTSC composite, except IIgs still defaults to RGB.

---

## Card types

String enum → `device_id` (`src/Device_ID.hpp`). Slot/platform/multiplicity rules live only in `DeviceInfos[]` (`src/device_info.cpp`: `slots_allowed`, `platform_flags`, `multipleInstances`); `Devices[]` derives from that table. Load, editor save, and computer composition all validate against it. `slots_allowed == 0` means motherboard/non-slot (not assignable via `[[cards]]`).

The TOML key **`device`** is reserved for `[[connections]]` — the virtual peripheral attached to a serial port (`file`, `clipboard`, `modem`, `echo`, `serial`, `none`). It MUST NOT be used as the card-type field.

### Slot-assignable card types

| TOML value | C enum | Human name | Notes |
|------------|--------|------------|-------|
| `"language_card"` | `DEVICE_ID_LANGUAGE_CARD` | II/II+ Language Card | Slot 0 only |
| `"prodos_block"` | `DEVICE_ID_PRODOS_BLOCK` | Generic ProDOS Block | Multiple instances allowed |
| `"prodos_clock"` | `DEVICE_ID_PRODOS_CLOCK` | Generic ProDOS Clock | |
| `"disk_ii"` | `DEVICE_ID_DISK_II` | Disk II Controller | Multiple instances allowed |
| `"mem_expansion"` | `DEVICE_ID_MEM_EXPANSION` | Memory Expansion (Slinky) | |
| `"thunder_clock"` | `DEVICE_ID_THUNDER_CLOCK` | Thunder Clock Plus | |
| `"prodos_block2"` | `DEVICE_ID_PD_BLOCK2` | Generic ProDOS Block 2 | |
| `"parallel"` | `DEVICE_ID_PARALLEL` | Apple II Parallel Interface | |
| `"videx"` | `DEVICE_ID_VIDEX` | Videx VideoTerm | Slot 3 only; II / II+ only |
| `"mockingboard"` | `DEVICE_ID_MOCKINGBOARD` | Mockingboard | Multiple instances allowed |
| `"phasor"` | `DEVICE_ID_PHASOR` | [Phasor](Cards_Phasor.md) | Multiple instances allowed |
| `"mouse"` | `DEVICE_ID_MOUSE` | Apple Mouse III (PIA+6805 / Apple ROM). Alias: `"applemouseiii"`. | |
| `"vidhd"` | `DEVICE_ID_VIDHD` | VIDHD | 65816 //e only |
| `"bazfast3"` | `DEVICE_ID_PD_BLOCK3` | BazFast 3 (DMA Storage) | Multiple instances allowed |
| `"second_sight"` | `DEVICE_ID_SECOND_SIGHT` | Second Sight | IIgs only, slot 3 only |
| `"second_sight_z180"` | `DEVICE_ID_SECOND_SIGHT_Z180` | Second Sight (with Z180) | IIgs, IIe Enhanced or IIe Enh+65816; slots 1–6; one Second Sight device per machine |
| `"voc"` | `DEVICE_ID_VOC` | Video Overlay Card | IIgs only, slot 3 only; see [Cards_VOC.md](Cards_VOC.md) |
| `"softcard"` | `DEVICE_ID_SOFTCARD` | Z-80 SoftCard | Slots 1–7; see [Cards_SoftCard.md](Cards_SoftCard.md) |
| `"uthernet2"` | `DEVICE_ID_UTHERNET2` | Uthernet II | IIe + IIgs; slots 1–7; multiple instances allowed; see `Docs/Networking.md` |

Aliases (optional, loader MAY accept):

| Alias | Canonical |
|-------|-----------|
| `"pdblock3"`, `"smartport"` | `"bazfast3"` |
| `"pdblock2"` | `"prodos_block2"` |

### Phasor mixer

Each `[[cards]]` entry with `card = "phasor"` can set its own mix. All fields
are optional. The example shows the neutral defaults.

```toml
[[cards]]
slot = 4
card = "phasor"
ssi_volume_db = 0
ssi_pan = [0, 15]
ay_pan = [15, 15, 15, 0, 0, 0, 15, 15, 15, 0, 0, 0]
bass = 0
mid = 0
treble = 0
volume = 0
warmth = 0
soft_limiter = false
```

`ssi_volume_db` applies to both speech sockets and accepts integers from
−5 to +5 dB. `ssi_pan` lists SSI0 (secondary socket) and SSI1 (primary socket).
`ay_pan` lists channels A, B and C of AY0, then AY1, AY2 and AY3. Each pan
is an integer from 0 (left) through 8 (full level on both sides) to 15 (right).
`bass`, `mid`, `treble` and `volume` accept integer control steps from −8
to +8. `warmth` accepts 0 through 8 and boosts the low midrange while
reducing treble. `soft_limiter = true` compresses peaks above 0.625
full scale. These controls affect the combined AY and speech output.
At the defaults the mix bypasses the EQ and limiter. The AY path retains
an 8 Hz DC blocker. The card sends floating-point samples to SDL.

To try the Appletini pan pattern, warmth and limiting, set these fields
in the Phasor card entry. The AY voices retain GSSquared's gain, so this
can be louder than the earlier mix.

```toml
ay_pan = [11, 5, 11, 5, 11, 5, 11, 5, 11, 5, 11, 5]
warmth = 8
soft_limiter = true
```

### Motherboard devices (not in `[[cards]]`)

Present automatically per platform; listed for reference:

| TOML value | C enum | Platform(s) |
|------------|--------|-------------|
| `"keyboard_iiplus"` | `DEVICE_ID_KEYBOARD_IIPLUS` | II, II+ |
| `"keyboard_iie"` | `DEVICE_ID_KEYBOARD_IIE` | IIe family |
| `"speaker"` | `DEVICE_ID_SPEAKER` | All |
| `"display"` | `DEVICE_ID_DISPLAY` | All |
| `"game_controller"` | `DEVICE_ID_GAMECONTROLLER` | All |
| `"cassette"` | `DEVICE_ID_CASSETTE` | All |
| `"rtc_pram"` | `DEVICE_ID_RTC_PRAM` | IIgs |
| `"adb"` | `DEVICE_ID_KEYGLOO` | IIgs |
| `"ensoniq"` | `DEVICE_ID_ENSONIQ` | IIgs |
| `"scc8530"` | `DEVICE_ID_SCC8530` | IIgs |
| `"iwm"` | `DEVICE_ID_IWM` | IIgs |

---

## Cards

Expansion hardware is described as an array of card entries. Each entry occupies one slot and may carry type-specific properties (parallel output path, etc.). **Disk images and serial attachments are not specified here** — use `[[storage]]` and `[[connections]]`.

```toml
[[cards]]
slot = 6
card = "disk_ii"

[[cards]]
slot = 7
card = "bazfast3"
```

### Common properties

Every `[[cards]]` entry:

| Property | Type | Required | Description |
|----------|------|----------|-------------|
| `slot` | integer | yes | Expansion slot `0`–`7` |
| `card` | string | yes | Card type; see [Card types](#card-types) |

Validation (against `DeviceInfos[]` in `src/device_info.cpp`):

- Each `slot` appears at most once.
- Card type must be a slot card (`slots_allowed != 0`).
- Card type must be allowed on the chosen `platform` (`platform_flags`).
- Card type must be legal in that slot number (`slots_allowed` bitmask).
- At most one instance unless `multipleInstances` is true (e.g. two `"mockingboard"` cards in slots 4 and 7).

The loader builds `slot_devices[NUM_SLOTS]` from `[[cards]]`: unlisted slots are empty (`DEVICE_ID_NONE`).

---

## Per-card-type properties

Each card type defines which additional keys are valid on its `[[cards]]` entry. Unknown keys for a card type SHOULD produce a warning; loaders MAY reject them.

`DeviceInfos[]` lists the keys and values of a card type (`properties`), and `SystemConfig_t::card_properties` keeps the ones in the file. A value that is not in the list is an error. While the machine runs, the card can save a property. In the config editor, properties stay until you choose a card for the slot again.

Storage card types (`disk_ii`, `prodos_block`, `prodos_block2`, `bazfast3`) have **no** card-level storage properties. Mount disks via `[[storage]]` after the card is installed.

Serial-capable slot cards (e.g. Super Serial Card) have **no** connection properties on the card entry. Attach virtual devices via `[[connections]]`.

### `softcard`

[Z-80 SoftCard](Cards_SoftCard.md). While the machine runs, the Settings menu sets this.

| Property | Type | Default | Description |
|----------|------|---------|-------------|
| `speed` | string | `"2mhz"` | Clock of the Z80: `"2mhz"`, `"4mhz"` or `"7mhz"` |

### `parallel`

Parallel printer interface. Attach a file sink via `[[connections]]` (slot + `device = "file"`). Legacy:

| Property | Type | Default | Description |
|----------|------|---------|-------------|
| `output` | string | — | Legacy; parsed but not applied |

```toml
[[cards]]
slot = 1
card = "parallel"

[[connections]]
slot = 1
device = "file"
```

### `second_sight_z180`

[Second Sight (with Z180)](Cards_SecondSight.md). While the machine runs, the Settings and Display menus set these.

| Property | Type | Default | Description |
|----------|------|---------|-------------|
| `firmware` | string | `"1.4"` | `"1.4"`, `"1.5"` or `"2.0"`; read at power-on or Restart |
| `lattice_chip` | string | `"original"` | `"original"` or `"v2.0"`; read at power-on or Restart |
| `int0_pullup` | string | `"none"` | `"none"` (stock card) or `"added"`; read at power-on or Restart |
| `monitor` | string | `"rgb"` | `"rgb"`, `"vga_crt"` or `"vga_lcd"` |
| `eeprom` | string | erased | The card's EEPROM: 64 words, 256 hexadecimal digits; saved when a program writes it |

```toml
[[cards]]
slot = 3
card = "second_sight_z180"
firmware = "2.0"
lattice_chip = "v2.0"
monitor = "vga_crt"
```

### `mockingboard`, `mouse`, `videx`, `language_card`, clocks, storage cards, serial cards, etc.

No additional v1 properties beyond `slot` and `card`. Card presence and slot are sufficient.

---

## Connections

All serial and parallel port attachments use `[[connections]]`, whether the port is on a slot card, a parallel card, or the IIgs built-in SCC8530. Each port registers with a runtime `Connections` registry the same way storage devices register with `Mounts`; the config file only names the port and what is plugged into it.

| Property | Type | Required | Description |
|----------|------|----------|-------------|
| `device` | string | yes | Virtual peripheral: `file`, `printer`, `modem`, `echo`, `clipboard`, `serial`, `netprinter`, `none` |
| `slot` | integer | yes* | Firmware/expansion slot: IIgs SCC A=`1`, B=`2`; cards use their slot |
| `port` | string or integer | no | Channel `"a"` or `"b"` when a string (defaults to `"a"`; legacy bare `port` without `slot` still loads). Integer 1–65535 is the TCP port when `device = "netprinter"` (required for that device). Preferred configs always use `slot` for the jack. |
| `path` | string | no | Capture file when `device = "file"` (optional); host port name when `device = "serial"` (required; stored as-is, not relative to the config) |
| `host` | string | no | DNS name or IP when `device = "netprinter"` (required for that device; stored as typed) |
| `remote_url` | string | no | Remote URL when `device = "modem"` (future) e.g. telnet://1.2.3.4:5566 |

\* Preferred form always includes `slot`. Legacy IIgs entries may omit `slot` and use `port = "a"|"b"`; the loader normalizes those to slots 1 and 2.

### `device` values

Aligned with `src/serial_devices/`:

| Value | Description |
|-------|-------------|
| `"none"` | No attachment |
| `"file"` | Capture / file sink (`path` optional) |
| `"printer"` | IIgs SCC and Super Serial. Same capture as `"file"` (`GS2.A.*` / `GS2.B.*` on SCC, `GS2.SSCn.*` on SSC; idle close, toast). On native builds the printer worker also opens a gs2print ticket and copies the same bytes to that socket; the OS open is spawned from the worker and not waited on. If the printer app is missing, a toast says so and the dump continues. On SSC, DIPSW1 mode bits are SIC P8 (`$ED` at the 9600 default) so firmware does not send ETX or wait for ACK. Not valid on parallel. The web build writes the dump only. |
| `"clipboard"` | Capture to host clipboard (high-bit stripped; CR/LF/CRLF → one LF; idle-close like file) |
| `"echo"` | Loopback for testing (schema only; not offered in UI) |
| `"modem"` | Hayes-compatible virtual modem (native builds; serial ports only) |
| `"serial"` | Real host UART; `path` is the OS port name (macOS `/dev/cu.*`, Windows `COMn`, Linux `/dev/ttyS*` `/dev/ttyUSB*` `/dev/ttyACM*` `/dev/ttyAMA*`) |
| `"netprinter"` | Raw TCP client. `host` and integer `port` required. Opens on the first guest byte and closes after 60 seconds idle. Native builds only; a web row is left unattached. On SSC, DIPSW1 mode bits are SIC P8. Spec: [NetPrinter.md](NetPrinter.md). Not valid on parallel. |

**Allowed devices by port kind:** SCC and SSC serial → none / file / printer / clipboard / modem / serial / netprinter; parallel → none / file / clipboard. A `printer` or `netprinter` row on parallel is refused when the machine starts (the port keeps its default); the config editor rewrites it to `file`.

`gs2print` as its own `[[connections]]` device (parallel, and a serial port used as a printer) is not implemented. The `printer` attachment is what opens the ticket. The sidecar app is still a separate download. See [PrinterEmulation.md](PrinterEmulation.md).

### Port addressing

**IIgs built-in SCC** — firmware maps Port A to slot 1 and Port B to slot 2. Preferred TOML:

```toml
[[connections]]
slot = 1
device = "file"

[[connections]]
slot = 2
device = "modem"
```

Printer on either built-in port:

```toml
[[connections]]
slot = 1
device = "printer"
```

Legacy form (still accepted; normalized on load):

```toml
[[connections]]
port = "a"
device = "file"

[[connections]]
port = "b"
device = "modem"
```

**Slot serial card** (Super Serial Card) or **parallel card** — set `slot` to the card’s slot:

```toml
[[cards]]
slot = 2
card = "super_serial"

[[connections]]
slot = 2
device = "modem"

[[cards]]
slot = 1
card = "parallel"

[[connections]]
slot = 1
device = "file"
```

### Rules

- Each canonical `(slot, "a")` pair appears at most once.
- Omit `[[connections]]` entirely to use platform defaults (IIgs: slot 1 → file, slot 2 → modem on native builds; SSC → modem; parallel → file).
- After hardware is composed, unregistered connection rows are warned and skipped; remaining ports get defaults.
- Built-in slot 1/2 SCC entries are valid only when `platform` is Apple IIgs.

### Legacy card `output`

Parallel card `output = "..."` on `[[cards]]` is still parsed for backward compatibility but is **not applied**; use `[[connections]]` with `device = "file"` instead.
---

## Storage

All pre-mounted disk images use `[[storage]]`, regardless of whether the drive belongs to a slot card or to built-in IIgs IWM hardware. Every storage controller — Disk II, block devices, and IIgs IWM — registers drives with `Mounts` using the same `slot`/`drive` keys, so one format covers all of them.

| Property | Type | Required | Description |
|----------|------|----------|-------------|
| `slot` | integer | yes | Slot number of the storage controller |
| `drive` | integer | yes | Drive unit `1`–`6` (1-based, matching Control Panel / CLI convention) |
| `image` | string | yes | Path to disk image file |

Each entry maps directly to `Mounts::mount_media({ slot, drive - 1, image })`.

Rules:

- One `image` per `slot`/`drive` pair. Each `slot`/`drive` combination appears at most once.
- Omit `[[storage]]` entirely for configs with no pre-mounted disks.
- After hardware is composed, the loader SHOULD warn on or reject `[[storage]]` entries whose `slot`/`drive` has no registered storage device.

### Path resolution

- **Absolute paths** are used as-is.
- **Relative paths** are resolved relative to the directory containing the `.gs2` file (recommended for portable configs).

Supported image types are whatever `identify_media()` accepts (`.po`, `.dsk`, `.woz`, `.2mg`, `.hdv`, `.hda`, `.iso`, `.pmap` etc.). APM `.iso` / block images expand to multiple BazFast units the same way a `.pmap` does.

### Drive map (reference)

| Hardware | `slot` | `drive` values |
|----------|--------|----------------|
| Disk II controller | card slot (typically `6`) | `1`, `2` |
| ProDOS Block / Block 2 / BazFast 3 | card slot | `1`–`6` (BazFast registers six units) |
| IIgs built-in 5.25" (IWM) | `6` | `1`, `2` |
| IIgs built-in 3.5" (IWM) | `5` | `1`, `2` |

On Apple IIgs, slot `6` is the motherboard IWM 5.25" drives — not a Disk II card. On II/II+/IIe, slot `6` is typically a Disk II card. That difference is invisible to `[[storage]]`: IWM registers its drives with `Mounts` the same way slot cards do, and images mount with the same `{ slot, drive, image }` triple. Validation only needs to check that the composed system has a registered device at that address.

Multi-volume BazFast mounts are multiple rows on the same slot:

```toml
[[storage]]
slot = 7
drive = 1
image = "volumes/GSOS.po"

[[storage]]
slot = 7
drive = 2
image = "volumes/Games1.po"

[[storage]]
slot = 7
drive = 3
image = "volumes/Games2.po"
```

---

## Complete examples

### Apple ][+ — matches built-in "Apple ][+"

`Apple2Plus.gs2`:

```toml
gs2_version = 1
name = "Apple ][+"
description = "64K RAM (incl Lang Card); Disk II; Clock; Parallel Port; VIDEX 80-col; Mockingboard"
platform = "apple2plus"
clock = "ntsc"
scanner = "apple2"

[[cards]]
slot = 0
card = "language_card"

[[cards]]
slot = 1
card = "parallel"

[[cards]]
slot = 2
card = "prodos_clock"

[[cards]]
slot = 3
card = "videx"

[[cards]]
slot = 4
card = "mockingboard"

[[cards]]
slot = 5
card = "bazfast3"

[[cards]]
slot = 6
card = "disk_ii"

[[cards]]
slot = 7
card = "mem_expansion"

[[storage]]
slot = 5
drive = 1
image = "volumes/ProDOS_32MB.po"

[[storage]]
slot = 6
drive = 1
image = "disks/BASIC SYSTEM.woz"

[[storage]]
slot = 6
drive = 2
image = "disks/empty.woz"
```

### Enhanced //e with dual Mockingboard

`DualMock.gs2`:

```toml
gs2_version = 1
name = "Apple IIe Enhanced Dual Mockingboard"
description = "128K RAM; Disk II; Clock; DUAL Mockingboard"
platform = "apple2e_enhanced"
clock = "ntsc"
scanner = "apple2e"

[[cards]]
slot = 4
card = "mockingboard"

[[cards]]
slot = 5
card = "bazfast3"

[[cards]]
slot = 6
card = "disk_ii"

[[cards]]
slot = 7
card = "mockingboard"

[[storage]]
slot = 6
drive = 1
image = "disks/BASIC SYSTEM.woz"
```

### Apple IIgs with Second Sight and SmartPort volumes

`MyGS.gs2`:

```toml
gs2_version = 1
name = "My GS Workstation"
description = "Apple IIgs 8MB RAM; Second Sight; boot + games volumes"
platform = "apple2gs"
clock = "ntsc"
scanner = "apple2gs"

[[cards]]
slot = 3
card = "second_sight"

[[cards]]
slot = 7
card = "bazfast3"

[[storage]]
slot = 5
drive = 1
image = "images/SystemTools_800k.2mg"

[[storage]]
slot = 6
drive = 1
image = "disks/BASIC SYSTEM.woz"

[[storage]]
slot = 7
drive = 1
image = "volumes/GSOS.po"

[[storage]]
slot = 7
drive = 2
image = "volumes/Games1.po"

[[storage]]
slot = 7
drive = 3
image = "volumes/Games2.po"

[[connections]]
port = "a"
device = "file"
path = "captures/printer.bin"

[[connections]]
port = "b"
device = "modem"
```

### PAL Enhanced //e

`IIe_PAL.gs2`:

```toml
gs2_version = 1
name = "Apple IIe Enhanced / PAL"
description = "PAL Video; 128K RAM; Disk II; Clock; Mockingboard"
platform = "apple2e_enhanced"
clock = "pal"
scanner = "apple2e_pal"

[[cards]]
slot = 2
card = "mem_expansion"

[[cards]]
slot = 4
card = "mockingboard"

[[cards]]
slot = 5
card = "bazfast3"

[[cards]]
slot = 6
card = "disk_ii"

[[cards]]
slot = 7
card = "mouse"
```

---

## Load / save behavior (proposed)

1. **Parse** TOML → in-memory `SystemConfig_t` + per-card config + `[[storage]]` + `[[connections]]`.
2. **Validate** platform, cards, slot assignments, and device compatibility.
3. **Select** config on System Select screen or via File → Open System.
4. **Compose** system: platform motherboard devices + slot cards (existing `transition_to_emulation()` path).
5. **Apply** card-specific settings (parallel `output`, etc.) and `[[connections]]` during or after device init.
6. **Mount** disks from `[[storage]]` after storage devices register (same order as CLI `-dsXdY=` handling in `gs2.cpp`).

**Save System** / **Save As System** (from `Docs/UserInterface.md`):

- Writes `[[cards]]` and metadata from the current config.
- Writes one `[[storage]]` row per mounted drive (slot, drive, image path).
- Writes one `[[connections]]` row per configured serial port (port or slot+port, device, paths).
- Sets `builtin = false`.
- Omits `[[storage]]` rows for empty drives; omits `[[connections]]` rows that match platform defaults (optional).

---

## Minimal valid file

```toml
gs2_version = 1
name = "Blank IIe"
platform = "apple2e_enhanced"

[[cards]]
slot = 6
card = "disk_ii"
```

All other fields use platform defaults; no disks pre-mounted.

---

## Open questions

- **Serial port registry:** Implemented as `Connections` (`src/util/Connections.hpp`); SCC, SSC, and parallel register ports; loader/OSD/EditSystem share the model.
- **Super Serial Card:** `card = "super_serial"`; `[[connections]]` with `slot` is applied at runtime (same as IIgs SCC).
- **Built-in migration:** Ship current `BuiltinSystemConfigs[]` as `.gs2` files and load all configs through one code path?
- **Profile preferences:** `speed` and `display` are in v1 TOML (and Neil `machine.speed` / `video.mode` on import). Still open: `[input]`, `[audio]`, CRT / scanlines, and other `video.*` keys.

---

## Architecture: profiles, TOML, and arqyv

This section records design intent from ongoing work with **Profiles Specification v0.81** (Michael Neil, June 2026) and the arqyv curated-profile effort. It is not part of the v1 `.gs2` file format itself.

### One internal model, several entry points

**Profiles are a UI and packaging concept**, not a second machine-configuration system inside GS2. When the user launches a configuration — from any source — the loader fills the **same in-memory structures** this document describes, then `transition_to_emulation()` runs as today.

```
Profiles browser (arqyv) ──┐
Open .gs2 (folder icon)  ──┼──► Profile loader ──► Profile struct ──► compose + mount + apply prefs
Built-in select tiles    ──┘         ▲
Save System / editor     ──────────────┘ (TOML serialize / deserialize)
```

- **`.gs2` TOML** — native save/edit format for local user configs (Save System, Create Profile editor, shipped built-ins on disk).
- **Profiles browser** — System Select UI for discovering curated packs published via arqyv (catalog + assets); selecting a profile invokes the loader on the backing Settings bundle.
- **Mike’s Profiles `Settings.txt`** — interchange format arqyv (and hardware) may ship; GS2 parses it into the same struct shape as `.gs2`, not a parallel runtime path.

### Canonical `Profile` struct (planned)

The loader targets one aggregate type (names provisional):

| Section | Contents | This doc |
|---------|----------|----------|
| **Metadata** | `name`, `description`, tile image, help URL, source URL | top-level `name`, `description`; image not in v1 TOML yet |
| **Machine** | `platform`, `clock`, `scanner`, cards | `platform`, `clock`, `scanner`, `[[cards]]` |
| **Storage** | Pre-mounted disks | `[[storage]]` |
| **Connections** | Serial port attachments | `[[connections]]` |
| **Preferences** | Display, CPU speed, joystick mode, audio | `speed` and `display` in v1 TOML; other prefs still in `video_system_t`, `gamec_state_t`, `AudioSystem` |
| **Extensions** | Unmapped Neil / `gssquared.*` keys | round-trip for forward compatibility |

Built-in System Select tiles, user `.gs2` files, and arqyv profile packages all converge on this struct.

### Machine config vs preferences

**In the profile (hardware truth):** `platform`, `clock_set`, `scanner`, `[[cards]]`, `[[storage]]`, `[[connections]]` — what Mike’s `slotN`, `smartport.disk*`, and slot serial settings describe, plus GS2-specific platform/scanner fields.

**In preferences (how the user runs it):** monitor type (NTSC / RGB / mono), mono color, CRT shader, emulated CPU speed, game-controller mode, volume, etc. — Mike’s `machine.speed`, `video.*`, and similar. `speed` and `display` apply at boot with hardware compose; remaining prefs are still session / app-global.

**App-global (not per profile):** e.g. sleep/busy-wait, CRT-at-boot default, paths — Mike’s `Global Settings.txt` layer; lives in `gs2_app_t`, not in `.gs2`.

### arqyv collaboration

arqyv publishes **profile packages**: catalog (`Profiles.txt`), Settings file(s), disk images, and tile artwork. GS2’s Profiles button is the front door; **launch** parses the package into `Profile`, then boots. Curation and publishing stay in arqyv/Mike’s format; GS2 implements import mapping and the shared internal model.

Collaboration with Mike should define: card-type names, `smartport.diskN` / `floppy*.diskN` → `[[storage]] slot`/`drive` mapping, required keys for a minimal playable profile, and optional `gssquared.*` extensions.

### Implementation phasing (GS2)

1. **Load** — parse `.gs2` and Neil `Settings.txt` into `Profile`; folder icon + Profiles browser stub.
2. **Save** — Save System writes `.gs2` from current `Profile` (including mounted disks and connections).
3. **Editor + catalog** — Create Profile UI; arqyv sync, recent tiles, `profile.image` on System Select.

Phase 1 validates the loader and mapping with real arqyv packs before investing in the full editor.
