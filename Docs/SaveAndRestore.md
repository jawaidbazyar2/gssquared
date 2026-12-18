# Save and restore machine state

**Proposed design for [issue #49](https://github.com/jawaidbazyar2/gssquared/issues/49).** Today a [GS2 Pack](Gs2Pack.md) boots a configured machine with its disk images. The proposal adds an optional suspended machine state to the same `.gs2pack` format.

Saving creates an independent copy of the running machine. The original VM continues using its original media. Opening the snapshot resumes execution using only the captured disks. Moving, modifying, or deleting the original disk files must have no effect on the snapshot, and writes from the restored VM must never reach those files.

Copy-on-write disk storage is a separate project. Snapshots can work with complete disk copies from the start.

## Pack contents

Keep the existing uncompressed ustar container and [machine.gs2 configuration](SystemConfigTOML.md). One possible layout is shown below. The member names and state encoding are provisional.

```text
MyMachine.gs2pack
├── machine.gs2
├── disks/
│   ├── System.hdv
│   └── Games.woz
└── state/
    ├── manifest.toml
    ├── cpu.bin
    ├── clock.bin
    ├── memory.bin
    ├── motherboard/
    │   ├── mmu.bin
    │   ├── video.bin
    │   ├── ensoniq.bin
    │   └── iwm.bin
    └── slots/
        └── 4.mockingboard.bin
```

An ordinary pack cold boots. A snapshot manifest requests resume. Record the snapshot format version, originating GSSquared version, ROM identities, required device instances and their record versions, and hashes of the captured configuration and media. Validate these before resuming. An older emulator or external tool could have changed a disk while leaving the suspended state intact. If validation fails, explain why and offer an explicit cold boot where safe.

## Capture a running machine

1. Pause at a safe point between completed instructions, preferably at a frame boundary. Finish any running callbacks and synchronize asynchronous writers. A drive can still be spinning or a timer counting down.
2. Build `machine.gs2` from the live platform, CPU, memory, installed cards, configuration and current IIgs BRAM. Enumerate actual mounts, including disk swaps and empty drives since startup.
3. Capture each mounted medium under a unique pack-relative path in `disks/`. Rewrite the storage entries to use those paths. Leave the original VM's paths, file handles and dirty flags alone.
4. Capture CPU, physical memory, clocks, motherboard devices and slot cards at the same emulated instant as the disks. Keep the VM paused until every mutable input has been copied.
5. Build the manifest and write a temporary archive beside the destination. Validate it before replacing the destination atomically. On failure, keep the previous snapshot intact and resume the original VM.

**Floppies.** Export the current in-memory image, including unsaved track changes. Copying the original file can lose writes. Prefer WOZ when the source format cannot represent the current tracks faithfully. Preserve write protection. Save drive mechanics separately from the medium so the drive can also be restored with no disk inserted.

**Block devices.** Flush host-side buffered writes and capture the complete image, including any newer blocks held by the emulator. Check flush and copy errors. Leave guest filesystem caches alone. A dirty GS/OS buffer belongs in the RAM snapshot alongside the exact disk contents GS/OS saw at that instant.

**Later mounts.** Ordinary packs currently allow **Open from this computer…** to mount an external file directly. For a restored snapshot, import the image into the pack's working directory before mounting and include it in subsequent writeback. Reject a failed import instead of falling back to a writable external path.

## Who owns the state?

Save a value if changing it could change what the guest observes after resume and it cannot be derived from other saved values. Each component owns that decision. The snapshot manager coordinates capture, validation and restore.

| Owner | Preserve | Rebuild or discard |
|---|---|---|
| CPU | Registers, execution mode bits, halt and wait state, pending reset, IRQ levels and sampling timestamps | CPU core pointers, dispatch tables, read caches |
| Physical memory | Main, auxiliary, slow and expansion RAM, including card-owned memory | Host allocations and pointers |
| Clock and timers | CPU and 14 MHz counters, synchronization phase, pending event deadlines and ordering | Host pacing deadlines and callback addresses |
| MMU | Soft switches, bank selection, language card latches, shadow registers | Page tables and direct memory mappings |
| Video | Scanner position, flash phase, mode switches and delayed mode changes | SDL textures and GPU resources |
| Sound | DOC RAM, oscillator and envelope phases, timers, noise generators, filter history and IRQ state | Host audio streams and queued output |
| Disk controllers and drives | Sequencer, shift registers, latches, head and angular position, motor and pending mechanical operations | Track pointers and host file handles |
| Other devices and cards | Registers, FIFOs, pending transactions, interrupt sources and private RAM | Host input bindings, sockets and serial handles |

Give each persistent value one owner. For example, a memory expansion card can own both its address registers and its RAM payload. The MMU reconstructs access to that RAM after the card has loaded it.

### Device participation

Follow the handler registration pattern in [computer_t](../src/computer.hpp). A proposed snapshot handler has a stable instance ID, a record version and three operations.

| Operation | Responsibility |
|---|---|
| `save(writer)` | Write the device's persistent fields and any bulk data. |
| `load(reader)` | Restore local fields without triggering I/O side effects or assuming another device has loaded. |
| `post_load()` | Rebuild links, mappings and scheduled work once all persistent state is available. |

Use IDs such as `motherboard.iwm` and `slot.4.mockingboard` so two instances of the same card remain distinct. Devices can start with explicit field serializers and gradually group persistent fields into dedicated state structures. Use portable, versioned fields throughout. Raw C++ object layouts contain pointers, padding and host-dependent types. Replaying guest register writes can trigger side effects or miss internal latches.

[EventTimer](../src/util/EventTimer.hpp) holds function and context pointers. Preserve the logical event, its owner, clock domain, emulated deadline and ordering among simultaneous events. For example, a coasting 3.5-inch drive needs its current mechanical state and pending motor-off deadline. Rebind the callback to the new drive instance and schedule it exactly once against the restored clock.

## Restore into a fresh VM

1. Extract the pack using the existing [pack session](../src/util/Gs2Pack.hpp). Validate the manifest, configuration, ROMs, media, payload sizes and device support before replacing a running machine.
2. Construct the configured machine and attach its captured media using normal initialization. Keep guest execution stopped. Clear any startup events that the snapshot supersedes.
3. Restore clocks, physical memory, CPU and all device records. Avoid reset or boot actions that would overwrite restored values.
4. Run the post-load pass. Rebuild memory mappings, invalidate CPU read caches, resolve track pointers and restore event ordering. Reconcile interrupt sources without synthesizing new IRQ edges or losing CPU sampling history.
5. Reinitialize host presentation and pacing, then resume at the next instruction.

Live network peers, physical serial devices and host filesystem contents cannot be rolled back with the VM. Define disconnected behavior per device or reject unsupported configurations explicitly. A missing state handler for a stateful card must be reported before saving an incomplete snapshot.

## What happens when the user closes the machine?

**Never write newer disks back alongside older suspended RAM and CPU state.** For example, after restoring a Finder session and installing an application, the old GS/OS cache may describe blocks that have since been reallocated.

The existing pack session extracts a working directory and rewrites the archive on close. The proposed choices below keep each archive internally consistent.

| Action | What gets committed | Next open |
|---|---|---|
| Suspend | Current execution state, configuration and disks together | Resume the latest session |
| Power off | Current configuration and disks, removing the suspended state | Cold boot |
| Revert | Discard the working copy and leave the archive unchanged | Resume the previous snapshot |

The default action for quit or switching machines remains open. **Save Machine State As…** always creates a separate snapshot and leaves the active session attached to its existing media.

## Implementation and verification

1. Implement **Save Machine As Pack…** independently. Exercise live configuration capture and media isolation before adding execution state. Review the current 200 MiB pack limit and memory use for large hard drives. Consider streaming archive creation.
2. Start with a minimal Apple II Plus, CPU, clock, RAM, MMU and motherboard devices. Add Disk II and WOZ, then IIe auxiliary memory and cards, then IIgs devices and block storage. Report unsupported configurations as coverage grows.
3. Use the [debug protocol](gs2debug.md) to capture a machine at a known instruction boundary, run N instructions, restore, then run the same N instructions with identical inputs and controlled time. Compare CPU state, RAM hashes, device registers, interrupts, timer deadlines and disk contents.
4. Test dirty floppies, a coasting spindle, pending IRQs, duplicate image filenames and guest-cached block writes. Move the original images away before restore. Verify writes stay in the pack, and exercise suspend, power off, revert, failed saves and mismatched media.
