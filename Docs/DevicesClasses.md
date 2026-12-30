# Device classes and machine composition

**Status** — Design proposal based on the SoftCard integration branch (`pr-290`). The interfaces and `[[card_settings.*]]` syntax below are proposed. The [current configuration format](SystemConfigTOML.md) remains in effect until the corresponding changes land.

A device should describe its hardware once, own the state of each installed instance, and supply the debugger and UI features that make sense for that hardware. Adding a card that uses existing facilities should require changes in its device directory, the list of supported devices, the build and its tests.

Two Super Serial Cards (SSCs) are a useful test of the design. The configuration editor must know what an SSC supports before a machine exists. Once the machine boots, each SSC needs its own ACIA, switches, serial attachment, timer events and debugger output. Closing the machine must disconnect both cards without leaving any callbacks into freed objects.

## Current organization

| Responsibility | Current implementation |
|---|---|
| Device identity and capabilities | [Device_ID.hpp](../src/Device_ID.hpp) and the positional `DeviceInfos` array in [device_info.cpp](../src/device_info.cpp) |
| Initialization functions | [devices.cpp](../src/devices.cpp) copies metadata into a second array and looks up `Devices[id - 1]` |
| Configuration names and placement | [SystemConfig.cpp](../src/util/SystemConfig.cpp), [SettingsConfig.cpp](../src/util/SettingsConfig.cpp) and [ConfigDraft.cpp](../src/util/ConfigDraft.cpp) |
| Machine assembly | [gs2.cpp](../src/gs2.cpp) walks platform motherboard devices, then configured slots |
| Installed hardware | [SlotManager_t](../src/slots.hpp) holds a pointer to a type entry. Device state also lives in `module_store`, callbacks and device-specific objects |
| Lifecycle and extensions | [computer_t](../src/computer.hpp) maintains reset, shutdown, menu and debugger registrations. Other services maintain their own handlers |

The two arrays depend on enum order. The same card name can occur in several parser and display tables. The slot manager can tell us the type in a slot, but it cannot return the particular running SSC.

The debugger illustrates why instance identity matters. [register_device_debug](../src/computer.cpp) assigns a single handler per device ID. A second registration replaces the first. Named debug displays have the opposite problem. Lookup returns the first matching name. Both SSCs currently register `ssc`.

There is an earlier, incomplete [Device class](../src/devices/Device.hpp) and [factory](../src/devices/Device.cpp) outside the active build. Reconcile or retire those files when introducing the new interface.

## Three responsibilities

| Object | Lifetime | Questions it answers |
|---|---|---|
| `DeviceDefinition` | Immutable, available before parsing a file | What hardware is this? Where can it go? Which settings does it accept? |
| `DeviceRegistry` | Built explicitly at startup | Which definitions exist? How can this build construct each type? |
| `MachineDevices` | Owned by one `computer_t` | Which instances are running? Who owns them? Which services do they provide? |

Keep `device_id` as a compact internal type identifier. Keep the canonical TOML name stable across builds. Use the pair of type and location to identify an installed instance within a machine. Motherboard devices use `SLOT_NONE` and their type ID. Slot zero is a real location on supported platforms.

## Definitions and factories

Use static data for the common description. A lightweight definition header in each device directory supplies a C++17 `inline constexpr` descriptor. A runtime class can refer to that descriptor. The parser only includes definition headers.

```cpp
// Illustrative interface. SettingSchema owns no runtime device state.
struct DeviceDefinition {
    device_id id;
    std::string_view config_name;
    std::string_view display_name;
    PlatformFlags_t platforms;
    uint8_t allowed_slots;
    bool multiple_instances;
    device_id model_of;
    const SettingSchema *settings;
};

inline constexpr DeviceDefinition softcard_definition {
    DEVICE_ID_SOFTCARD, "softcard", "Z-80 SoftCard",
    PLATFLAG_ALL, 0b11111110, false, DEVICE_ID_NONE, &softcard_settings
};
```

A zero slot mask denotes motherboard hardware. Preserve the existing model grouping when enforcing multiplicity. The SoftCard allows one instance in slots 1–7. The SSC allows several. Preserve existing TOML aliases on input and write the canonical name. Keep legacy file-format translations in the importer.

Use one explicit list of supported devices to produce two registration passes. For example, a small include file can pair a descriptor symbol with a factory symbol. The metadata pass expands only the descriptor field. The runtime pass binds factories by ID. Keep factory declarations lightweight so the registry need not include every implementation header. Avoid static constructors that register themselves across translation units.

| Build target | Contents |
|---|---|
| `gs2_device_info` | Definitions, schemas, validation and lookup by ID or canonical name |
| `gs2_systemconfig` | File parsing, writing and drafts using the metadata target |
| `gs2_device_registry` | Runtime factory bindings, device implementations and composition support |

The existing [CMake target split](../CMakeLists.txt) lets `systemconfigtest` link without the emulator's device implementations. Preserve it. In particular, a descriptor linked by the parser must not contain a pointer to a runtime factory that pulls in the card implementation.

The registry should provide these operations.

- `find(id)` and `find(config_name)` return a definition or report an unknown type. Check bounds before indexing.
- `available(platform, slot, occupied)` supplies legal choices to the editor using the same placement rules as file validation.
- `create(id, context)` constructs one instance or returns a diagnostic identifying the type and location. The context supplies the machine, location and validated settings.
- Reject duplicate IDs, conflicting names and missing factories for installable types during registry verification. Explicitly classify legacy placeholders that cannot be instantiated.

An array indexed by ID is fine inside the registry. Registration populates it by key, so source order carries no meaning.

## Configuration before power-on

Keep three kinds of state separate.

| Owner | Examples |
|---|---|
| Application preferences in `system_settings.toml` | Scanlines, host folder, display scaling and game controller preferences shared across machines |
| Machine configuration in a `.gs2` file | Installed hardware, initial per-card options, storage mounts and serial attachments |
| Live device and eventual snapshots | Registers, RAM, active transfers, interrupt levels and pending events |

### Optional card settings in .gs2 files

**Keep `[[cards]]` unchanged and authoritative.** A generator such as arqyv.net can continue emitting only the existing hardware entries. No extra name, index, UUID or settings block is required. A settings entry never installs a device.

```toml
[[cards]]
slot = 1
card = "super_serial"

[[cards]]
slot = 2
card = "super_serial"

[[cards]]
slot = 4
card = "softcard"

[[cards]]
slot = 6
card = "disk_ii"

[[card_settings.super_serial]]
slot = 1
baud = 9600
mode = "printer"

[[card_settings.super_serial]]
slot = 2
baud = 19200
mode = "modem"

[[card_settings.softcard]]
slot = 4
speed = "4mhz"

[[connections]]
slot = 2
device = "modem"
```

The SSC fields illustrate a possible schema. Today's SSC derives some switch settings from the selected attachment. Define how explicit switch settings interact with that behavior before enabling those fields. An emulated switch setting and the peripheral plugged into a port are distinct. Keep attachments in `[[connections]]` and disk images in `[[storage]]`.

Group settings by canonical card type. Within each array, match by `slot`, never by array order. For the first implementation, require a slot on every settings row, including single-instance cards. This keeps one matching rule and prevents an SSC's options from being applied to a different type later installed in its slot. Requiring a slot on a settings row does not require a settings row for every card.

A move operation in the editor can move the matching settings row with the card. A hand edit that changes only `[[cards]]` leaves the old row unmatched. There is no persistent identity across arbitrary slot changes. Keep that distinction visible in the editor. Decide separately whether a move carries attached cables and media.

### Proposed load and save rules

1. Parse TOML and validate hardware using the existing platform, slot and multiplicity rules.
2. Resolve each settings table through the definition registry. Validate the location and reject duplicate rows for the same type and slot.
3. Validate known properties using the schema. Support booleans, integers with ranges, enumerated strings and fixed-length arrays with element constraints. Phasor pan arrays are an existing example. Allow a pure validator for combinations of fields.
4. Start with device defaults and apply explicit overrides. A missing table or property is valid. The editor and runtime use the same resolved values.
5. Accept existing inline Phasor and SoftCard properties. During migration, let a new settings row override the same inline key with a warning. Write each override once in the new section when the file is explicitly saved. Older emulator releases may ignore the new section.
6. Report invalid known values with the card name, slot and key. For unknown settings or unmatched rows, prefer a warning and preserve the original TOML values on round trip. The writer needs explicit support for preserving these values before automatic rewrites are safe.

Keep explicit overrides separate from resolved defaults so a simple file stays simple. Do not materialize every default on save. Preserve the difference between an omitted option and an explicitly selected default where it affects future behavior.

Runtime menu changes should use the same validation and update path as the editor. Apply a live change only when the device supports it. Identify settings that require a restart. Report save failures and keep unsaved changes visible. A machine without a writable configuration can still accept session changes. Never redirect these changes into application preferences.

## Runtime ownership and composition

Use a small virtual interface for common lifecycle operations. The following sketches show responsibilities and omit error plumbing.

```cpp
class Device {
public:
    virtual ~Device() = default;
    virtual void power_on() = 0;
    virtual void reset(bool cold) {}
    virtual void power_off() {}
};

class MachineDevices {
    std::vector<std::unique_ptr<Device>> owned;
    std::array<Device *, NUM_SLOTS> slots{};
public:
    Device *at_slot(SlotType_t slot) const;
    Device *find(device_id type, SlotType_t location) const;
    std::vector<Device *> find_all(device_id type) const;
};
```

The owning collection contains both motherboard and slot devices. Slot indexes and capability lists borrow pointers. Moving a `unique_ptr` in the collection leaves the device address stable. Never use a type-only lookup to silently select the first of several instances.

Extract composition from `transition_to_emulation()` in [gs2.cpp](../src/gs2.cpp).

1. Validate the complete configuration and factory availability before installing any hardware.
2. Establish machine services, including CPU, MMU, clock and interrupt controllers. On the IIgs retain the distinction between the CPU's FPI and the Mega II used for slot I/O.
3. Construct motherboard devices in platform order, then cards in slot order. Preserve existing ordering dependencies while moving each initializer. Register each instance before exposing its callbacks.
4. Power on, wire handlers and collect optional capabilities. Preserve the current CPU reset, mount and connection ordering. Apply saved attachments once all ports exist, then apply defaults.
5. On reset, deliver the existing warm or cold reset semantics at a safe instruction boundary. Preserve the ordering of legacy and converted reset callbacks during migration.
6. On failure or close, stop dispatch, close device UI, detach serial peripherals while their chips are alive, and cancel pending callbacks and clock events. Release bus and interrupt lines. Power off initialized devices in reverse dependency order, then destroy instances before their machine services.

Each registration needs an owner and a defined end of life. Prefer scoped registration handles where a service can outlive the device. Make partial initialization unwind safely. A converted device must never be deleted by both its old shutdown callback and `MachineDevices`.

## Optional capabilities

A device implements only the services it offers. Discover these once during composition, for example with C++17 `if constexpr` in a typed factory. A frame dispatcher visits only devices that requested frame service. Existing subscription APIs can remain where they already fit.

| Capability | Device supplies | Machine or host supplies |
|---|---|---|
| Debug display and protocol | Register descriptions, formatted output, supported queries | Instance selection, command parsing and wire format |
| Debug memory | Named spaces, side-effect-free reads, optional disassembly | Monitor, watches and breakpoint integration |
| Frame service | Per-frame work such as SSC modem polling | Dispatch order and lifetime |
| HUD | Drive activity, indicators and status values | Visibility preferences, layout, drawing and scaling |
| Settings menus | Labels, actions and live checkmarks | Platform menus and main-thread dispatch |
| Configuration editor | Static schema, labels, defaults and optional custom editor | Draft values, validation, undo and file save |
| Runtime widgets | Device-specific controls and bindings, such as a Phasor mixer | Window placement, input, rendering and closure |
| Storage and serial ports | Port definitions and attachment callbacks | Mounts, connections and host resources |
| Snapshot support | Versioned state and restore logic | Snapshot boundary, validation and ordering |

Keep device-specific widgets in companion files in the device directory. A configuration editor widget operates on a draft without a running card. A live mixer binds to a particular instance and closes before that instance is destroyed. Build UI bindings separately so hardware tests can run without a renderer.

Use [DeviceMenu.hpp](../src/util/DeviceMenu.hpp) as a starting point. A card already supplies a tree of labels, actions and checked predicates. The host builds native or ImGui menus. Include slot labels for repeated types and use instance-specific UI identifiers. Native menu actions must not retain stale pointers after machine teardown.

For debugger commands, preserve existing unambiguous names. When several instances match, accept a slot qualifier such as `ssc 2` and report available slots on ambiguity. Extend the debug protocol with an explicit instance selector before exposing multiple targets to clients. Preserve the existing single-target behavior where unambiguous.

The IIgs built-in SCC and SSCs in slots 1 or 2 currently share connection keys. Define distinct internal port owners for motherboard and slot devices. Resolve the compatibility policy for ambiguous legacy `[[connections]]` rows before changing their on-disk addressing.

### Timing and performance

Keep direct MMU handlers, NClock events, audio callbacks and interrupt signaling. Registration can bind these handlers directly to instance state. No registry lookup, string parsing, capability discovery or additional virtual dispatch belongs in a CPU or audio sample loop.

The SoftCard remains synchronous. The MMU arbitrates slot ownership and pushes the shared /DMA level into the CPU. The active card advances guest time through bus cycles. Installing a device class must not implicitly install a bus observer. On the IIe, an observer disables direct read ranges.

## Save and restore

A snapshot captures execution at a particular instant. A `.gs2` file describes what to boot. Keep their formats and lifetimes independent.

- Stop at an instruction or DMA-turn boundary. Quiesce other state producers before capturing the clock, CPU, MMU and device sections.
- Key each section by canonical type, location and state version. Require each device to declare snapshot support, explicitly declare itself stateless, or report that snapshots are unsupported. Fail clearly if a required section cannot be saved.
- Store logical state, including registers, RAM, latches, transfer progress and event deadlines in the appropriate clock domain. Choose one owner for each scheduled event so it is restored exactly once. Never serialize callback addresses, UI objects or host handles.
- Validate machine compatibility and section versions before mutating a running machine. Restore backing state before reconnecting events and reconciling IRQ, reset and DMA levels. Resume only after the complete machine is consistent.
- Define policies for external resources such as sockets and writable media before claiming full restore support. A debugger register dump alone is insufficient.

## Incremental migration and verification

| Step | Change | Verification |
|---|---|---|
| 1 | Introduce the definition registry behind existing lookup functions. Consolidate names and placement metadata. | Enumerate every supported ID, round-trip names and aliases, compare editor choices, reject duplicate registrations. Build `systemconfigtest` without runtime devices. |
| 2 | Add optional typed settings and draft support. | Load existing generator output unchanged. Round-trip inline Phasor and SoftCard options, missing defaults, reordered SSC rows, invalid ranges, unknown fields and duplicate rows. |
| 3 | Extract machine composition and wrap existing `init_*` functions. | Compare startup, reset and shutdown ordering. Test failed initialization, repeated machine changes and exactly one cleanup per instance. |
| 4 | Convert SoftCard first, then SSC. | Exercise `softcardtest` and `slotbustest`. Install two SSCs and verify independent settings, attachments, timers, debugger targets and menu actions. |
| 5 | Move debugger, HUD and widget responsibilities a device at a time. Retire redundant tables and `module_store` entries as their last users disappear. | Run headless tests and inspect native menus, the control panel and machine switching. Check that old callbacks cannot fire after close. |
| 6 | Add versioned snapshot support separately. | Save during DMA and pending timers, restore and compare subsequent bus activity, interrupt transitions and memory with uninterrupted execution. Reject unsupported devices and versions. |

Run the full CTest suite at each migration boundary. Compare matching Release builds on IIe and IIgs with no card, an idle card and active DMA. Measure normal execution and bus observation separately. Record guest instruction counts and event timing alongside host time so a speedup cannot conceal dropped work.

The first deliverable can stop after the registry and compatibility wrappers. Converting all devices, changing the connection format and implementing snapshots are independent follow-on projects.
