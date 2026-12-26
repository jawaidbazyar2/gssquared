# IIgs on-screen keyboard

**Status** — Phases 1–5 are implemented. On a running IIgs, choose **Settings → Keyboard → Show IIgs Keyboard**. The separate window follows the guest language and shows active modifiers. Click a key to type, or hold it for guest-controlled repeat. Click a modifier once to latch it and again to cancel. Physical typing highlights the corresponding original IIgs keys.

## Purpose

Give users a clickable original IIgs keyboard for the language selected in the guest. A user with a US keyboard can explore other layouts. A user whose modern keyboard lacks a necessary symbol can enter it directly. The highlights show how a physical keystroke translates to the original keyboard.

In text mode with the IIgs keyboard and display set to Spanish, the user can click Shift and see **¿** appear on the 2 key. Clicking that key types ¿. On a modern Spain ISO keyboard, pressing Shift+Equals types the same character. The OSK highlights the original Shift+2 combination. Neither operation changes the other input method's mapping.

## Modern host mappings already implemented

The IIgs Control Panel selects the keyboard language. KeyGLU uses the low nibble of configuration byte 1. GSSquared assumes a modern keyboard of that language even with a US host input source. It consults SDL only to distinguish variants within that language. The guest's text display character set is separately selected by `LANGSEL` at `$C02B`. A character can therefore look different on screen if the user selects a different display language.

[ADB_ASCII.hpp](../src/devices/adb/ADB_ASCII.hpp) holds two sets of translations. Both operate on ADB positions and return seven-bit IIgs character bytes. The names of physical positions below follow US SDL scancodes.

| ID | IIgs keyboard | Host typing today | Original layout used for OSK |
| --- | --- | --- | --- |
| 0 | US | US QWERTY | US |
| 1 | UK | UK PC, or Mac British when Shift+3 is £ and Shift+2 is @ | UK, with £ in the # display slot |
| 2 | French | Existing manually tested AZERTY on all hosts | French AZERTY, with the original key beside Space |
| 3 | Danish | Modern Danish, including æ, ø and å | Danish decoder |
| 4 | Spanish | Spain ISO, Latin American if Equals gives ¿, Mac Spanish if Shift+1 gives ¡ | Shift+1 gives ¡, Shift+2 gives ¿ |
| 5 | Italian | QWERTY, or QZERTY if the host Q and W positions give Q and Z | QZERTY with M beside L |
| 6 | German | QWERTZ with ü, ö and ä | German |
| 7 | Swedish | Modern Swedish with å, ö and ä | Swedish |
| 8 | Dvorak | US Dvorak | Dvorak decoder |
| 9 | French Canadian | Canadian French PC, or CSA when Backslash gives à | Canadian, with the French display set |

- **Host typing.** [ADB_Keyboard.hpp](../src/devices/adb/ADB_Keyboard.hpp) converts physical SDL positions to ADB transitions. During auto-poll, [KeyGloo](../src/devices/adb/ADB_Micro.hpp) uses `adb_ascii::typing_layout` to select the layout used for `$C000`. Software reading ADB directly sees physical transitions.
- **Original translation.** Guest SendInfo `$11` uses `adb_ascii::map_key(lang, code, mods)`. Use this original translation for OSK auto-poll, legends and reverse lookup with the [French position adjustment](#geometry). Preserve the separate timing and semantics of SendInfo.
- **French compatibility.** Keep language 2 independent of host variant detection. Preserve its manually verified number row, punctuation, ISO handling, Control combinations and shifted keypad behavior. French Canadian is a separate selection.
- **Limits.** The IIgs character sets cannot represent every modern legend. The host tables cover plain and Shift positions, with substitutions for unsupported symbols. Accent keys do not compose. Some original characters are missing from modern positions. In the current Mac Spanish mapping, for example, the original tilde is unreachable. The OSK must make it accessible on the original key to the right of Space.

See [Keyboard Shortcuts](KeyboardShortcuts.md#apple-iigs-adb) for typing examples, sources and test commands. The [interactive comparison](InternationalKeyboards.html) compares modern host legends with current GSSquared typing output across 30 profiles. It is a snapshot, separate from the original keyboard geometry.

### Verification already performed

| Check | Result and scope |
| --- | --- |
| Original decoder | ROM 01 and ROM 03 each matched 47 main typing positions × 2 states × 10 layouts, 1,880 comparisons total. |
| French regression | All 128 ADB codes × 8 Shift, Control and Caps combinations matched the translator from commit `47cfdbb8`. French PNGs matched the earlier captures byte for byte on both ROMs. |
| Live modern typing | The [debug client test](../clients/python/examples/test_iigs_layouts.py) injected 12 physical positions plain and shifted for each layout on both ROMs. All 480 echoed latch bytes and corresponding rendered glyphs passed across 20 captures. |
| Synthetic input | [adb_layouts](../tests/harnesses/adbtest/layouts.cpp) checks scancode translation, modifiers, representative modern keys and variant selection. |

These baseline tests predate the OSK harness. The live test writes the guest configuration registers directly and uses synthetic SDL input. Physical international keyboards, all OS input variants and Control Panel navigation still need user testing.

## Implementation plan

Start **each phase** in the same standalone [osktest harness](../tests/harnesses/osktest/main.cpp). Build and exercise the phase there before wiring it into GSSquared. Keep automated checks from earlier phases running as the harness grows. Follow with the [acceptance tests](#acceptance-tests) that require a running machine.

### Source and test boundaries

- Keep reusable UI code in [src/ui/osk/](../src/ui/osk/) and link it through `gs2_osk`. Native ADB codes and translation stay in [src/devices/adb/](../src/devices/adb/). Share the same compiled code between the harness and the emulator.
- Keep the harness entry point, fixtures, test assertions and inspection controls in `tests/harnesses/osktest/`. Supply simulated state and record outputs at the integration boundaries. Do not duplicate layouts, hit testing, translation, rendering, repeat logic or ADB device behavior in the harness.
- Keep `--self-test` headless and registered with CTest. Interactive checks start in phase 3. The existing `adb_layouts` test owns the optional independent ROM decoder comparison. Neither headless test requires a running guest.

From the repository root, with a configured desktop build, run the following commands.

```sh
cmake --build build --target osktest adb_layouts --parallel
ctest --test-dir build -R '^(osktest|osk_window|adb_layouts)$' --output-on-failure
./build/osktest --layout 4
./build/osktest --window
```

`--layout` takes the numeric ID in the [mapping table](#modern-host-mappings-already-implemented). It prints the original keyboard rows in plain, Shift and Caps Lock states. Use 2 for French or 4 for Spanish. The text output shows key order and legends. In `--window`, use F1–F10 for layouts 0–9 (F5 for Spanish) and hold Shift, Control, Command or Option to inspect the legends. Move over a key to see its legend in the title bar. Click keys to see native ADB transitions and latch bytes in the terminal. The harness uses the bundled Open Sans font.

`--self-test` runs the geometry and legend checks plus [SDL input tests](../tests/harnesses/osktest/input.cpp) with the real EventDispatcher, ADB keyboard, KeyGloo and message bus. These tests skip loading controller ROM data. The separate `osk_window` CTest uses SDL dummy video and software rendering. Run `./build/osktest --window-test build/keyboard.bmp` for an automated native-window run with a Spanish Shift capture.

### Verification through phase 5

- The event tests cover the Spanish `$DD` pair, mixed-source reports, overlapping ownership, cancellation, repeat timing, Caps Lock, Control–Power, service requests, raw Talk and non-consuming snapshot reads. The French original key left of Space produces `<` while the host grave key retains `@`.
- The [window harness](../tests/harnesses/osktest/window.cpp) renders all ten layouts in four modifier states, resizes the window, checks every key region including both Return rectangles, tests pointer routing, then closes and reopens the window. The macOS native run used 1× output. The harness also checks the transform with simulated 2× coordinates.
- Temporary startup instrumentation invoked the menu command in the macOS emulator. On ROM 03, all ten layouts passed guest latch and screen pixel comparisons with the keyboard open. On ROM 01, the guest echoed `$DD` for synthetic native Shift+2 and again for physical-path Shift+Equals after the OSK closed. The instrumentation has been removed. These runs used synthetic SDL input. Native menu interaction, physical international keyboards, actual high-DPI output, Windows and Linux remain manual checks.

- The [pointer harness](../tests/harnesses/osktest/pointer.cpp) injects SDL mouse events at key centers and outside the window. It exercises both controller configurations, sticky modifier order, overlap with physical input, Caps Lock, repeat timing and suppression, interrupts, focus loss, application deactivation, a rejected release event and closing with Power held.
- On macOS, temporary instrumentation sent SDL mouse events through the running ROM 01 and ROM 03 emulators. Clicking Shift then holding 2 produced `$DD` on the initial press and repeat. Both screen glyphs matched ¿ in the Spanish character ROM. The keyboard IRQ cleared after the guest acknowledged the strobe. Clicking Control, Open Apple and Escape delivered the desktop manager bit (`$20`) at `$C026`. Control–Power held reset until mouse-up. Both ROMs followed a test warm-start vector with Control–Power and cleared it with Control–Open Apple–Power. They sampled Open Apple at roughly 198 and 362 ms after release at 2.8 MHz. ROM 03 also rebooted at 1 MHz, with its second read at about 405 ms. The test hooks have been removed. Manual pointer capture across desktop boundaries still needs verification.

- The physical-key tests cover letters, arrows, keypad identity, shared destinations, language and modifier changes during a press, raw bytes and unmatched input. On macOS, synthetic host events in ROM 01 and ROM 03 sessions verified independent Up Arrow and A releases, Spanish Shift+Equals, releasing Shift first, and modern Italian W. Temporary logging confirmed the highlights and zero OSK presses. The guest echoed the expected bytes.

### Phase dependencies

| Phase | Deliverable | Depends on |
| --- | --- | --- |
| 1 | Original keyboard geometry, glyphs and translation tests | Existing layout tables |
| 2 | Native key events and read-only keyboard state | 1 |
| 3 | Resizable window with live legends | 1 and the state snapshot from 2 |
| 4 | Clickable keyboard with repeat and sticky modifiers | 2 and 3 |
| 5 | Physical key highlighting | 1–4 |
| 6 | Desktop validation and release documentation | 1–5 |

**First interactive typing milestone.** A US keyboard user can select Spanish in the IIgs, open the OSK, click Shift and then 2, and type ¿. Phase 5 adds the ability to see which original keys correspond to modern host input.

### Phase 1 — Model the original keyboard

**Harness first.** Run `osktest --self-test` and inspect `--layout` output. Exercise every cap, both Return regions, the shared Shift code, gaps, key bounds and the printable repertoire for each keyboard. Use the same original-position lookup in the ROM tests.

- [x] Define [key geometry](#geometry) in keyboard units, including both Space neighbors, both Shift caps, the L-shaped Return, Power and the keypad. Give each cap a stable visual ID and native ADB position.
- [x] Extract data-only definitions as needed. Implement a shared lookup from language, native position and modifiers to the original IIgs byte and Unicode legend. Keep the French position adjustment separate from the raw ADB code.
- [x] Check the printable positions, both Shift states and Caps Lock in `osktest`. Compare the original plain and Shift bytes against the decoder ROMs in `tests/harnesses/adbtest/layouts.cpp`.

**Done when** the tests run without a window, both ADB ROM comparisons pass, and the French < and > key, Spanish tilde and Italian QZERTY positions are covered. See acceptance tests 1 and 7.

### Phase 2 — Connect SDL input and keyboard state

**Harness first.** Register the shared SDL event types in the harness. Push paired transitions through the real event adapter and record native codes, ownership and source metadata. Exercise mixed reports and snapshot reads with a test consumer. Then connect the emulator dispatcher and verify the real KeyGloo latch and direct Talk behavior.

- [x] Register the two [SDL user events](#input-through-sdl-user-events) in `OnScreenKeyboardController::initialize()` and their device handlers in `keygloo.cpp`. Exercise them with synthetic events before building the window.
- [x] Carry the source of each transition through the ADB queue and register 0. Select original or modern translation at auto-poll. Track overlapping physical and virtual ownership and provide cleanup for cancelled input.
- [x] Publish the [keyboard snapshot](#feedback-through-the-message-bus) with language, modifiers, held positions and physical press translations. Preserve existing IIe message consumers.

**Done when** an injected OSK Shift+2 and a physical Spain ISO Shift+Equals both deliver `$DD` at `$C000`. A mixed-source report preserves each translation, direct Talk returns native transitions, and reading the snapshot leaves the strobe untouched. See acceptance test 5.

### Phase 3 — Display a live keyboard

**Harness first.** Run the production window in `osktest` with a selectable language and modifier fixture. Cycle all layouts, resize and inspect hit regions without booting a guest. Then connect the emulator menu, live snapshot and window routing.

- [x] Add the menu command and a single `OnScreenKeyboard` window under `src/ui/osk/`. Route events by window ID and isolate pointer activity from the emulated mouse.
- [x] Draw the platinum case, key shapes, Apple symbols and modern font. Use one transform for rendering and hit testing. Restore valid window bounds.
- [x] Read the snapshot on open and refresh [legends](#live-legends) when the keyboard language, Shift or Caps Lock changes. Keep Control and Apple modifiers visible without changing printable labels.

**Done when** switching among all ten guest layouts updates the same open window, physical Shift changes the legends, and resizing or closing the window leaves the guest running. Check key hit regions at normal and high DPI. See acceptance tests 1 and 6.

### Phase 4 — Type with the mouse

**Harness first.** Record the transitions generated by real pointer events. Check ordering, one down and one up for a long hold, drag-out, modifier latching and cancellation. Use a synthetic physical owner for overlapping presses. Then verify guest-paced repeat, interrupts and reset on the running IIgs.

- [x] Connect pointer down, capture, release and cancellation to the native events. Leave repeat timing to KeyGloo.
- [x] Implement [one-shot modifiers](#mouse-and-modifier-behavior), Caps Lock synchronization and Power. Release the character before releasing latched modifiers.
- [x] Handle drag-out, capture loss, failed event delivery, window close, reset and machine replacement. Preserve physically held keys when releasing OSK ownership.

**Done when** the Spanish milestone works on ROM 01 and ROM 03, holding a key respects the guest repeat settings, and Control–Open Apple–Escape works with the mouse alone. Check Control–Power and every cancellation path for stuck keys. See acceptance tests 2–4 and 6.

### Phase 5 — Show the original equivalent of physical input

**Harness first.** Feed press and release snapshots through the real reverse lookup and renderer. Check Spanish Shift+Equals, Italian W, duplicate digits, modifier changes and overlapping presses. Verify highlighting produces no input events. Then repeat with a live physical input stream.

- [x] Build a reverse lookup from the phase 1 tables. Resolve duplicate characters by position, key group and geometry order. Invalidate it when the language changes.
- [x] Use the snapshot to [highlight physical presses](#highlighting-physical-input), distinguish suggested Shift from held Shift, and clear highlights by press identity.
- [x] Test duplicate keypad digits, overlapping presses, modifier changes mid-press, unmatched bytes and raw ADB input.

**Done when** modern Spanish Shift+Equals highlights original Shift+2, and modern Italian W highlights the original W at the US Z position. Neither indication sends a second keystroke or affects the next click. See acceptance tests 2 and 5.

### Phase 6 — Validate and publish

**Harness first.** Run all headless scenarios plus interactive window checks on each available desktop target. Save failures as reproducible harness cases. Then run the emulator-specific suite on both ROMs, including focus routing, guest timing, menu commands and switching machines.

- [ ] Run the [full acceptance suite](#acceptance-tests) on both IIgs ROMs. Keep the existing host-input tests and add OSK tests that start with pointer events and verify guest bytes. Check the rendered window separately from guest screenshots.
- [ ] Exercise the desktop menu, window geometry, focus, mouse isolation and teardown on macOS, Windows and Linux. Record which OS and keyboard combinations were tested physically and which used synthetic input.
- [ ] Update [Keyboard Shortcuts](KeyboardShortcuts.md#apple-iigs-adb) with the menu path, sticky modifier behavior, a Spanish walkthrough and [feedback instructions](#follow-up). Refresh the comparison if host mappings changed.

**Done when** results for all seven acceptance scenarios are recorded, remaining platform limitations are documented, and users can reproduce and report a mapping discrepancy using the OSK.

## Window and appearance

- Offer a checkable **Show IIgs Keyboard** command while a IIgs is running. The command is in the existing **Settings → Keyboard** submenu on macOS, Windows and Linux. Open one resizable SDL window per running machine. Closing it leaves emulation running. Reopening reads the current guest state.
- Keep the emulator running and accepting physical keyboard input while the OSK has focus. Do not recapture the mouse when the user is operating the OSK. Route OSK pointer events by SDL window ID before main-window shortcuts, overlays or emulated mouse handlers can consume them. Check mouse polling as well as event delivery.
- Use a platinum case and keycaps, modest bevels, a clear pressed appearance, and a legible modern font covering all supported glyphs. Use the Command symbol ⌘, recognizable Apple modifier symbols and the triangular Power marking. Provide drawn symbols if the font lacks them. No photographic textures are required.
- Render one active legend per printable key. Keep key shapes and positions fixed when language or modifier state changes. Lock the window to the case aspect ratio (20.8 × 7.05 key units) during resize. Scale the entire board uniformly and use the same transform for hit testing at every window size and pixel density.
- Remember window bounds in `keyboard-window.txt` under the host preferences directory, clamped to an available display on reopening. Keep transient key state and window visibility out of saved machine state. A future photo atlas should be able to reuse the same geometry and input logic.

### Geometry

Use [Apple IIgs Hardware Reference, Appendix B](https://gsosconsortium.org/reader/IIgs_HW_Ref_2nd/chapter/B#international-keyboards) for the physical layout. Check the printed captions and key legends in each scan because the HTML captions can be offset. Danish and Dvorak are decoder choices without separate diagrams in this appendix.

Use one geometry description in key-width units. Each key has a visual ID, native ADB code, hit region, shape and legend role. Both halves of an L-shaped Return belong to one key. Both Shift caps operate the same emulated Shift modifier.

| Area | Physical order, using US key names |
| --- | --- |
| Above the main block | Power |
| Top row | Escape, 1 through 0, minus, equals, Delete |
| Second row | Tab, Q through P, brackets, upper part of Return |
| Home row | Control, A through L, semicolon, quote, lower part of Return |
| Lower row | Shift, Z through M, comma, period, slash, Shift |
| Bottom row | Caps Lock, Option, Command, grave position, Space, backslash position, Left, Right, Down, Up |
| Numeric keypad | Clear, equals, divide, multiply, digits, plus, minus, wide zero, decimal and tall Enter |

On the original keypad, Shift leaves digits and operators including minus unchanged. The decimal key switches between period and comma. Both KeyGLU ROMs use a direct keypad table with a special decimal entry (`$AE`). With default decimal settings, French through Swedish (IDs 2–7) start with comma, and the remaining layouts start with period. The OSK follows this behavior for both legends and input. Existing US and French host keypad shortcuts remain separate.

The original keys flanking Space require special care. The French diagram shows < and > on the left key. Send the original `ADB_GRAVE` position for that key on the bus. For French OSK auto-poll, legend generation and reverse lookup only, translate that position through `ADB_ISO_102`, following the ROM comparison. Keep the extra French host grave @/# mapping out of the original geometry. Do not add a second modern ISO key to the drawing.

## Live legends

Use the original layout and the matching IIgs character set to decode seven-bit bytes into Unicode for the modern font. Use US for Dvorak and French for French Canadian. Share a single byte-to-glyph mapping between rendering and diagnostics. A raw ASCII cast would label Spanish ¿ as ] and German § as @.

| State | Display |
| --- | --- |
| No modifiers | Lowercase letters and unshifted symbols |
| Shift held or latched | Shifted legends, including digits and punctuation |
| Caps Lock | Uppercase letters according to the original translator. Keep non-letter keys unshifted unless Shift is also active. |
| Control | Highlight Control. Keep readable legends using the current Shift and Caps state. |
| Command / Open Apple or Option / Closed Apple | Highlight the modifier without changing legends. |
| Nonprinting keys | Stable names or symbols, including Return, Delete, Tab, Escape and arrows |

Refresh on the next UI frame after a guest layout change, physical modifier transition or OSK action. Follow the keyboard language even when the actual display character set differs. Switching display language alone must not rearrange or relabel the keyboard.

## Mouse and modifier behavior

1. On primary mouse-down inside a key, capture the pointer, remember the pressed key and enqueue its native down transition immediately. Clicking a gap does nothing.
2. While held, leave the key down. KeyGloo owns repeat delay, rate and repeat suppression. The UI must never synthesize repeated presses.
3. On mouse-up, release the original key exactly once, even if the pointer has moved to another cap or outside the window. Dragging never types intervening keys. Release pointer capture.
4. Shift, Control, Command and Option support one-shot latching for single-pointer use. The first click sends down and keeps the modifier logically down after mouse-up. A second click releases it. Multiple modifiers can be latched together.
5. Release latched modifiers after the next OSK non-modifier **key-up**, in reverse order. Keep them active through auto-repeat. This ordering matters because Control–Open Apple–Escape is recognized on Escape release. Physical keyboard activity does not consume a pending OSK latch.
6. Caps Lock sends a normal down/up pair. Reflect the emulator's actual lock state, which currently toggles on release. Never toggle it a second time in the UI.
7. Power uses the normal ADB Power sequence. Control–Power must assert and release reset through the existing reset controller. Release Power immediately on mouse-up. For Control–Power with either Apple key, keep the latched modifiers down for another 500 ms of guest time. The ROM checks the Apple switches at `$C061` and `$C062` independently of the ADB modifier latch at `$C025`. Both switches include OSK input. Plain Control–Power releases Control immediately. Do not call reset directly from the window.

Allow physical and virtual inputs together, including physical Shift with a clicked character. Track ownership for overlapping presses of the same key or modifier. Send a logical down for the first owner and a logical up after the last owner releases. Closing the OSK must never release a key still held physically.

On lost capture, window close, application deactivation or machine teardown, release OSK-owned ordinary keys before modifiers and clear pending latches. Moving focus between the emulator and its keyboard is internal to the same application. Do not lose a physically held modifier during that transfer. Reset and machine replacement discard stale UI state and prevent queued events from reaching a new guest. A reset triggered by OSK Control–Power keeps that chord held until release or cancellation.

## Component boundaries

| Proposed component | Responsibility |
| --- | --- |
| `src/ui/osk/OnScreenKeyboardController.hpp/.cpp` | Attach to the active computer, route SDL events, read keyboard state, time releases and reconcile input before teardown. Only the emulator links this controller. |
| `src/ui/osk/OnScreenKeyboard.hpp/.cpp` | SDL window and renderer, pointer capture, sticky modifiers, redraw and cleanup |
| [KeyboardGeometry.hpp](../src/ui/osk/KeyboardGeometry.hpp) and [IIgsKeyboard.cpp](../src/ui/osk/IIgsKeyboard.cpp) | Cap geometry, hit testing, native key IDs and UTF-8 legends |
| IIgs layout helpers | Original and modern translation, original position aliases, Unicode legends and reverse lookup. Keep these usable in tests without a window. |
| Application event registration and routing | Allocate generic OSK event types, route window events and isolate machine lifetimes. |
| [keygloo.cpp](../src/devices/adb/keygloo.cpp) and ADB device code | Receive native transitions through the existing event dispatcher, preserve their source, update the keyboard device and publish read-only state. |

Keep window, font and pointer code out of ADB. The OSK must not retain a `KeyGloo*`, call an ADB injection API, write `$C000` or use the paste buffer. Separate data-only key definitions from SDL device implementations if needed to avoid pulling emulator dependencies into the UI.

### Input through SDL user events

Register two consecutive event types once during application initialization, alongside the menu event registration in [gs2.cpp](../src/gs2.cpp). Check the result of `SDL_RegisterEvents(2)` before assigning either ID. If registration fails, disable the command and report the error.

| SDL field | Contract |
| --- | --- |
| `event.type` | `keyboard_events::down` or `keyboard_events::up` |
| `event.user.windowID` | Originating OSK window ID, used for routing and ownership |
| `event.user.code` | Unmodified native keycode, 0–127 for IIgs. Direction is carried by the event type. |
| `event.user.data1`, `data2` | Null. Events carry no borrowed object pointers. |

The OSK zero-initializes the event and calls `SDL_PushEvent`. Register handlers on `computer->dispatch` alongside physical key handlers. Validate the source window and current session. On close, finish pending releases before retiring the source. Handle a failed push without leaving a stuck key. A device-side cancellation path can reconcile remaining owned keys during cleanup.

```text
Physical SDL key → host scancode conversion ─┐
                                             ├→ ADB keyboard queue → register 0
OSK SDL user event → native ADB position ────┘                        │
                                             ┌────────────────────────┴─────────────┐
                                       direct ADB Talk                         auto-poll
                                       raw transitions                              │
                                                                    choose translation by source
                                                                    host modern / OSK original
                                                                                    │
                                                                       KeyGloo latch and repeat
```

[KeyboardEvents.hpp](../src/util/KeyboardEvents.hpp) provides the same event adapter to the emulator and harness. Each queued transition records its source. Register 0 carries a separate `onscreen_mask` with one bit per transition. Direct Talk returns only the native bytes. Auto-poll processes the bytes in order, including modifier changes, and selects `adb_ascii::original_key` for OSK presses and `adb_ascii::typing_layout` for physical presses.

### Feedback through the message bus

Publish a read-only snapshot using the existing [message bus](../src/mbus/MessageBus.hpp). The existing [KeyboardMessage](../src/mbus/KeyboardMessage.hpp) carries only `last_key_val`. The IIgs publishes a separate [KeyboardStateMessage](../src/mbus/KeyboardState.hpp) at `MESSAGE_TYPE_KEYBOARD_STATE`, instance 0. The IIe message remains unchanged. The device owns the data and the UI reads a consistent copy while the machine exists.

Include the keyboard language, effective modifier and Caps state, held native positions, source ownership, and the translated byte plus modifier state for each active physical press. Track releases by the original physical press identity. The last character alone cannot describe overlapping presses. A read must never consume a key, clear the strobe or change repeat timing.

### Highlighting physical input

The OSK returns `false` for physical key events regardless of window focus. [PhysicalHighlights](../src/ui/osk/PhysicalHighlights.cpp) reads KeyGloo snapshots on refresh. The full held set determines the highlighted keys, so a release cannot clear another press on the same cap.

For a printable physical press, find the original key and Shift state that would produce its translated byte under the same keyboard language. Build this lookup from the original translation tables for both Shift states. Compare seven-bit bytes before display conversion. Rebuild when the keyboard language changes.

- Prefer the same physical position when it produces the right byte. Otherwise prefer the same key group (main block or keypad), then a stable geometry order. Preserve keypad identity for duplicate digits.
- Show the matching original key and indicate any required Shift visually. Distinguish a suggested Shift from a real held or latched modifier. Never inject a modifier to show a correspondence or change what a click will type.
- If the original Shift state differs from the live one, show the produced glyph on the highlighted key as a temporary annotation. Keep the rest of the keyboard tied to actual modifier state.
- For modifiers, nonprinting keys, Control chords or raw ADB reads without character translation, highlight the native position. If a byte has no original equivalent, use a distinct physical-position indication.
- Release the highlight associated with that press even if the language or modifiers change first. Multiple presses mapping to one cap must keep it highlighted until the last release.

## Acceptance tests

1. **Layout coverage.** Enumerate original printable positions in plain and Shift states for all ten languages. Compare the set of reachable OSK bytes with the ROM-backed original tables. Check the two Space neighbors, French < and >, Mac Spanish tilde, keypad decimal and Italian QZERTY explicitly. Test each printable hit region against its legend.
2. **Spanish end to end.** With Spanish keyboard and display, click Shift then 2. Verify ¿ on the key, byte `$5D` with strobe set (`$DD` at `$C000`), and ¿ on the text screen. Release 2 and verify Shift unlatches. With the modern Spain ISO mapping, physical Shift+Equals must highlight the same original combination.
3. **Repeat and release.** Hold a letter through the guest repeat delay. Observe guest-paced repeats and no further repeats after release. Repeat with repeat disabled, a latched Shift, release outside the window and close while held.
4. **Modifiers and reset.** Test Caps synchronization, both Shift caps, simultaneous physical and virtual Shift, cancelling a latch, Control–Open Apple–Escape and Control–Power. Verify Control–Power follows a valid warm-start vector and Control–Open Apple–Power clears it and reboots. Confirm no modifier or reset remains asserted after the delay or cancellation.
5. **ADB delivery.** Exercise auto-poll on and off, a mixed-source two-key report, direct Talk, SendInfo and power sequences. Verify no duplicate bytes, host shortcuts or spurious mouse motion or clicks.
6. **Window lifecycle.** Test resizing, high DPI, focus transfers, close/reopen, reset and switching machines. Verify no stale event reaches the next guest. Confirm menu availability and window behavior on macOS, Windows and Linux.
7. **Regression.** Keep `adb_layouts`, both decoder comparisons and the live host typing tests passing with the OSK open and closed. Test virtual clicks through window hit testing and SDL user event delivery, since the existing debug `KEYEVENT` command exercises the physical path.

## Follow-up

**Proposed Option legends.** When Option is held or latched, preview the extended characters available with [GS/OS Standard translation](KeyboardShortcuts.md#accented-characters-in-gsos). Mark accent keys that require a second keystroke. The current OSK only highlights Option. Any preview should leave composition to GS/OS and account for users running in text mode or with Translation set to None.

Collect reports with OS, host input source, physical keyboard geometry, IIgs keyboard and display choices, key combination, expected glyph and actual output. Ask which OSK key worked and include a screenshot when useful. Use this evidence to refine modern mappings independently of original keyboard coverage.

Future work may add IIe or II Plus geometry and native key handling, a Hebrew IIe profile with a verified decoder and character ROM, a photographic keycap atlas, or debug-protocol support for OSK automation. The initial release targets desktop IIgs emulation.

### Window management TODO

Plan this as a separate refactor after the OSK changes are committed.

- [ ] Register primary and secondary video windows, the debugger and the OSK with a `WindowManager` through a lightweight `WindowInterface`. Each window keeps its renderer and refresh schedule.
- [ ] Route SDL events by window ID before the existing `EventDispatcher`. Let the OSK observe physical key events without consuming them.
- [ ] Centralize focus checks for pause and throttling. Let mouse-driven devices ask whether the pointer is over a video output.
- [ ] Move window commands and refresh calls out of `gs2.cpp` behind the manager.
- [ ] Test that closing the primary window starts the normal quit flow, closing an auxiliary window leaves emulation running, and auxiliary windows close before computer teardown.
