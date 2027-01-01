# Debugger redraws and device frame timing

**Design decision.** In step mode, an idle debugger window does no drawing, clearing or presenting. When something changes, redraw the entire window once. Device callbacks declare which clock drives them so that waiting at a breakpoint cannot advance emulated hardware.

This is a proposed change. It can be implemented independently of [DisassemblyRefactor.md](DisassemblyRefactor.md). The main emulator window and other video outputs have separate presentation policies.

## Current behavior

[run_one_frame()](../src/gs2.cpp) services `EXEC_STEP_INTO` at roughly 60 Hz. With zero instructions left, the CPU loop does no work and the emulated clock stays still. The host loop still dispatches device frame handlers, calls `video_system->frame(true)` and calls `debug_window->render()`.

That couples two independent operations to the host refresh rate.

- [DeviceFrameDispatcher](../src/util/DeviceFrameDispatcher.cpp) calls every registered handler. The [computer](../src/computer.cpp) and [Disk II](../src/devices/diskii/ndiskii_woz.cpp) decrement power-up reset counters even when no emulated time passes. Conversely, a single step request can cross many emulated frames before the dispatcher runs once.
- [debug_window_t::render()](../src/debugger/debugwindow.cpp) synchronizes controls, clears the renderer, draws all visible panes and presents. That includes disassembly, memory reads, device debug handlers and video thumbnail generation on every idle tick.

## Two clocks for device handlers

Make the choice mandatory at registration. A device with work in both domains registers separate callbacks.

```cpp
enum class FrameClock { RealTime, EmulatedTime };

size_t registerHandler(FrameClock clock, EventHandler handler);
void unregisterHandler(size_t id);
void dispatch(FrameClock clock);
```

Preserve existing registration IDs and removal semantics across both groups. Keep registration order within each group. The dispatcher selects handlers by clock. Individual handlers need no knowledge of debugger mode to decide whether time has passed.

- **RealTime** runs once per host loop servicing the machine, including idle step mode. Use it for host housekeeping. The cadence can vary. Use a monotonic host clock for actual wall-time deadlines.
- **EmulatedTime** runs exactly once per completed emulated video frame. Use it for frame-based guest behavior. Keep cycle-sensitive timers and interrupts on the existing emulated clock scheduler.

| Situation | RealTime callbacks | EmulatedTime callbacks |
|---|---|---|
| Waiting in step mode | Once per host tick | None |
| Step within a frame | Once per host tick | None |
| Step across one frame boundary | Once per host tick | Once |
| One step request crossing N frames | Once per host tick | N times, interleaved with execution |
| Breakpoint partway through a frame | Once per host tick | No callback for the partial frame |
| Normal or accelerated execution | Once per host tick | Once per completed guest frame |

### Frame boundaries

Centralize emulated frame completion across the step loop, normal execution and both calibration probe paths in [gs2.cpp](../src/gs2.cpp). Replace the current unconditional device dispatches with host servicing and move emulated dispatch to the sites that advance the frame. Never dispatch the same guest frame in both places.

At each completed boundary, finish any required scanner work for the outgoing frame, dispatch its emulated callbacks, then call `clock->next_frame()` and maintain the existing frame bookkeeping. Preserve the step loop's scanner drain without presenting intermediate frames. Process every crossed boundary before executing instructions from the next frame. A stop exactly on a boundary completes that frame once, even if the execution mode has already changed.

A breakpoint can also land between boundaries. Devices that need to reflect the exact stop cycle should synchronize to the current emulated timestamp. Such synchronization must be safe to repeat at the same timestamp. It must never count a partial frame as a whole one.

### Classify the work inside each handler

| Work | Clock | Migration notes |
|---|---|---|
| Computer and Disk II power-up reset | EmulatedTime | Count completed guest frames. Rename frame counters currently called `powerup_reset_cycles` to make their units clear. |
| ADB repeat and reset countdowns | EmulatedTime | Separate host mouse sampling from guest input delivery and IRQ updates. |
| Disk II and IWM controller state | EmulatedTime | Keep motor timing tied to guest time. Separate sound playback policy. |
| Mockingboard, Phasor, speaker and Ensoniq | EmulatedTime | Advance synthesis to the guest timestamp. Preserve muted stepping and handle host audio delivery separately. |
| SCC and SSC modem signals, queues and interrupts | EmulatedTime | Apply buffered host input to the guest according to device timing. |
| Host FST hook installation | EmulatedTime | Changes guest-visible memory and must respect a stopped machine. |
| Serial port, clipboard, file and network printer worker status | RealTime | Continue servicing host queues and messages while stopped. |

Real-time work may collect input and buffer data. It must not independently change guest memory, registers, interrupt lines or timers. For example, the [serial port worker's status poll](../src/serial_devices/serial/SerialPortDevice.hpp) can display a host message while stopped. The [SCC modem poll](../src/devices/scc8530/Z85C30.hpp) can update guest interrupts and belongs on the guest side.

Audit direct input handlers and video presentation callbacks as well. Changing the frame dispatcher alone cannot freeze state mutated elsewhere. Explicit operations such as reset or a debugger memory write remain available and invalidate the debugger.

## One dirty flag for the debugger window

Start dirty. Coalesce all invalidations before the next draw. Keep normal execution's current redraw behavior. In step mode, perform the early return before MMU access, control synchronization, layout, pane work or any renderer calls.

```cpp
void debug_window_t::invalidate() { dirty = true; }

void debug_window_t::render() {
    if (!renderer || !window_open) return;
    if (computer->execution_mode == EXEC_STEP_INTO && !dirty) return;

    dirty = false;
    // Existing control updates, clear and draw of all visible panes.
    if (!SDL_RenderPresent(renderer)) dirty = true;
}
```

Clearing the flag before drawing preserves any new invalidation raised during the draw. Retry a failed presentation on the next tick. A clean tick does no pane polling, memory comparison, device formatting, speculative disassembly or thumbnail rebuilding. No per-pane caches or backing textures are required.

### Invalidation sources

- **Execution.** Invalidate on entry to step mode, including breakpoint and manual stops, and after each nonempty batch of steps. The existing `had_work` flag covers completed batches. It misses a breakpoint reached in the normal execution path, so handle the transition separately.
- **DebugProtocol.** In [process_main_thread()](../src/debugger/DebugProtocolServer.cpp), invalidate once when a pending request passes the idle guard and a debugger window exists. Include read-only requests for simplicity. Calling the bridge with no request must leave the window clean. A queued step also invalidates after execution.
- **Debugger interaction.** Invalidate for editing, command output, selection, scrolling, hover or pressed state changes, pane toggles, watch and video configuration, and trace display options. Handle events consumed by child controls before the window's main event switch.
- **Window lifecycle.** Invalidate on open, show, exposure, restore, resize and renderer resource recreation. A window can require repainting even when the guest state is identical.
- **Caret.** [TextInput](../src/ui/TextInput.cpp) currently advances blink during rendering. Check blink phase outside the draw path for a visible, active caret. Invalidate only when its visible state changes. The current `needs_redraw()` stays true throughout editing and would defeat idle suppression.
- **Other explicit machine changes.** Invalidate on reset, target or MMU changes, and local operations that alter debugger-visible state.

Continue servicing host events, protocol requests, real-time callbacks and loop pacing on clean ticks. The early return belongs inside the debugger window. It must not skip the rest of the host loop.

## Verification

1. Count debugger clears, pane renders, thumbnail rebuilds and presents. After the first settled frame at a breakpoint with no blinking caret or protocol activity, all counts stay unchanged while idle, including with Watch and Video visible.
2. Exercise each invalidation source. Several changes in one host tick produce a single presentation. Verify caret transitions, window exposure and a failed presentation followed by a retry.
3. Send a protocol register or memory write while stopped. Verify the next redraw reflects it. A read-only command also requests a redraw. Empty bridge polls do not.
4. Stop with a power-up reset countdown pending. Wait through several host ticks. Verify the guest clock, reset counters and ADB repeat state stay fixed while host status messages still arrive. Advance enough guest frames to release reset.
5. Compare a long step request with repeated single steps over the same guest interval. Check boundary counts, device state, scanner draining and absence of intermediate presentation. Include stops just before and exactly on a boundary.
6. Exercise normal execution, accelerated execution and calibration. Verify one emulated dispatch per guest frame, independent host servicing and correct audio behavior on resume.
