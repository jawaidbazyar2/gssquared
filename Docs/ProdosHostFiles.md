# ProDOS 8 host files

**Phase 6B implemented on macOS.** Open **F4 → Connections → Host Folder** on an enhanced IIe or IIgs. Click the pathname to choose the shared directory. GS/OS and ProDOS 8 have independent access settings. Both default to **Read/Write**, so guest software can change or delete real files in the selected directory.

| Guest | Current requirements | Guest volume |
|---|---|---|
| ProDOS 8 | Enhanced IIe or IIgs (ROM 01 or 03), BazFast 3 in slot 7, visible slot ROM and a [recognized kernel](#kernel-recognition) | `/HOST` |
| GS/OS | IIgs with the guest [Host FST](HostFST.md) installed | `:Host` |

The panel shows both preferences on either machine. Selecting a mode does not add missing hardware or install guest software. With the IIgs default of 32 BazFast units, ProDOS 2.4.3 fills all 14 device entries on both stock IIgs configurations. Use `CATALOG /HOST` in BASIC.SYSTEM. The adapter leaves every native unit in place, so a slot/drive picker may omit the share. See [verification and rollout](#verification-and-rollout) for the tested combinations and remaining checks.

For a logical slot and drive, select **8** under [F4 → Connections → BazFast 3 → SmartPort units](ConfigFiles.md#bazfast-smartport-units) and reboot. This frees S3D1 for `/HOST` on the stock IIgs with ProDOS 2.4.3. Access remains file-level. Choose **32** to let GS/OS discover units beyond eight.

### Build and launch

The [build option](../CMakeLists.txt) `GS2_P8_HOST_TEST` defaults to ON on macOS. A build directory that cached OFF needs `-DGS2_P8_HOST_TEST=ON` to include the adapter. [CMake](../src/devices/hostfst/p8/CMakeLists.txt) builds it into `gs2_devices_hostfst`, assembling [wrapper.a65](../src/devices/hostfst/p8/wrapper.a65) with Merlin32 when available and using [wrapper_bytes.inc](../src/devices/hostfst/p8/wrapper_bytes.inc) otherwise. Keep the assembled copy synchronized when changing the wrapper. The shipped BazFast ROM is unchanged.

Normal launches need no environment variable. The `GS2_P8_HOST_TEST` environment variable overrides only the initial ProDOS 8 selection for tests. `1` selects Read Only, `rw` selects Read/Write on macOS and every other set value selects Off. A successful change to a different ProDOS 8 mode in F4 supersedes the override for the rest of the session and saves the new preference. Remove the variable to use the saved setting at the next launch.

## User contract

With the ProDOS 8 requirements above met and access enabled, boot an ordinary ProDOS disk and use the configured Host Folder as `/HOST`. No additional card, boot-disk changes or guest software installation are required. A write-protected boot disk works. In BASIC.SYSTEM, try this on a writable share with no existing `WORK` directory.

```basic
CATALOG /HOST
CREATE /HOST/WORK,TDIR
PREFIX /HOST/WORK
10 PRINT "HELLO FROM PRODOS"
SAVE HELLO
CATALOG
```

The host now contains `WORK/HELLO` with an Applesoft program in its data fork. After a cold boot, use `LOAD /HOST/WORK/HELLO` and `RUN`. The corresponding GS/OS pathname is `:Host:WORK:HELLO`. Finder may need a refreshed directory view.

The design follows AppleShare's file-level model. Intercept calls to the ProDOS Machine Language Interface (MLI), translate requests for the shared folder and leave native volumes under ProDOS control. An explicit `RENAME` becomes a host rename. A failed directory read can never imply a deletion.

### Scope and limits

- The enhanced IIe tests cover 1.1.1, 1.9, 2.0.3, 2.4.2 and 2.4.3. The IIgs tests cover standalone 2.4.3 on ROM 01 and ROM 03. Other standalone versions on the IIgs still need qualification.
- Provide one local volume. AppleTalk protocols, AppleShare login, network printing, Workstation Card firmware and network boot are outside scope. Leave network call `$42` alone.
- BazFast 3 provides the firmware and I/O registers. ProDOS can list `/HOST` under a logical slot and drive. The share consumes no BazFast block device or SmartPort unit. It has no boot blocks, allocation bitmap, disk image or background mirror. Disk copiers, formatters, direct driver calls and software requiring physical directory pointers cannot operate on the share. Existing disk devices retain their normal behavior.
- The IIgs GS/OS FST installation and WDM `$FF` contract remain unchanged. P8 operates independently of that installation. GS/OS host access remains independent of BazFast. Browser builds remain out of scope.

## Configuration and ownership

The [Connections panel](../src/ui/SerialPortsOSD.cpp) uses the OSD speed selector’s `FaceButton` widget. Each OS has one row of three connected segments with a green outline and underline on the selected mode. The entire pathname row highlights on hover. If the text is cropped, a heads-up message shows the full path. The cursor stays unchanged. Clicking anywhere on the row opens the native folder picker. Canceling leaves the selection unchanged.

[SystemSettings](../src/util/SystemSettings.cpp) stores one application-wide directory and two modes in `system_settings.toml`. The following values represent the defaults.

```toml
[host_fst]
dir = ""
gsos = "rw"
prodos8 = "rw"
```

An empty `dir` resolves to `~/Documents/GS2HostFiles` on macOS. Create that directory as needed and keep machine configurations in the separate `~/Documents/GSSquared` directory. If preparation fails, leave access unavailable. Never fall back to sharing all of Documents. Preserve explicit paths, including those from older installations. A missing mode defaults to `rw`. An unrecognized mode selects Off.

| Mode | Behavior for the selected OS |
|---|---|
| **Off** | Keep the folder selection. Leave P8 interception dormant or report the GS/OS volume offline, as appropriate. Deny file access even if a guest issues a direct FST request. |
| **Read only** | Allow catalogs, metadata queries and reads. Report write protection and reject mutations, including changes to resource forks and metadata. |
| **Read/write** | Allow changes within host permissions and guest file access rules. Explain that changes affect real files. |

### Live changes

[The OSD](../src/ui/OSD.cpp) sends picker results to the main thread. [The host service](../src/devices/hostfst/hostfst.cpp) checks open references between guest operations, after any synchronous GS/OS worker call has finished. Check the current state when the picker returns because the guest may have opened a file while the dialog was visible.

| Request | Busy condition | Effect on success |
|---|---|---|
| Select the same mode or equivalent folder | None | Leave the session untouched. |
| Off → Read Only or Read/Write | None | Validate the folder and enable the selected adapter. P8 waits for a safe installation point. |
| Read Only → Read/Write | None | Allow new writable opens. Existing readers keep their original rights. |
| Read/Write → Read Only | The selected OS has a writable host reference | Keep existing readers and directory snapshots open. Reject future mutations. |
| Either enabled mode → Off | The selected OS has an open host file or directory | Detach the P8 hook or take the GS/OS volume offline. Preserve the selected folder. |
| Select a different folder | Either OS has an open host file or directory | Validate the new directory, switch the shared root, clear the P8 host prefix and remount the enabled GS/OS service. Preserve both modes. |

A mode change checks only the affected OS. Native disk files and a host prefix alone never block a change. ProDOS `OPEN` has no requested access field. A regular file opened writable counts as a writer even before the first `WRITE`. A latched P8 stack pointer awaiting dispatch or a pending native continuation also blocks detachment or a folder switch until the call finishes.

On refusal, show a heads-up message identifying the conflict, preserve the current selection and references, and leave the saved settings unchanged. The user can retry after closing the affected files. Never queue a refused change or force-close those files. Successful changes require no guest reboot. The guest may need to reopen a directory to see its new contents.

**GS/OS enforcement.** The [shared dispatch guard](../src/devices/hostfst/host_common.c) returns `networkError` (`$88`) for ordinary requests while offline. In Read Only it rejects create, destroy, rename, metadata and backup-bit changes, write, set EOF, format and erase with `drvrWrtProt` (`$2B`). Explicit write opens return `invalidAccess` (`$4E`). An open that permits read-only fallback receives a reader. File information masks write, rename and destroy access. GS/OS access rules are independent of the pinned P8 root and P8 file references.

### Code boundaries

| Component | Responsibility |
|---|---|
| [BazFast 3](../src/devices/pdblock3/pdblock3.cpp) | Initialize the optional adapter after installing the controller ROM. Continue to handle native disk commands. |
| [Host device](../src/devices/hostfst/hostfst.cpp) | Resolve the configured folder for both operating systems. Own the GS/OS worker and remount logic. |
| [Engine adapter](../src/devices/hostfst/hostfst_engine.cpp) | Bind the GS/OS engine to CPU and memory state. |
| [Common helpers](../src/devices/hostfst/host_common.h) | Share type inference, FinderInfo encoding and decoding, ProDOS date conversion and text translation. |
| [P8 adapter](../src/devices/hostfst/p8/p8host.cpp) and [wrapper](../src/devices/hostfst/p8/wrapper.a65) | Install the MLI hook, handle the slot registers, validate guest buffers, route calls and manage prefixes and open references. |
| [P8 unit](../src/devices/hostfst/p8/p8unit.hpp) | Allocate and maintain the PFI-style logical device in ProDOS. |
| [P8 files](../src/devices/hostfst/p8/p8files.hpp) and [writes](../src/devices/hostfst/p8/p8write.hpp) | Resolve paths relative to open directory descriptors, encode directory streams and apply native filesystem changes. |
| [GS/OS handler](../src/devices/hostfst/host_fst.c) and [Windows handler](../src/devices/hostfst/win32_host_fst.c) | Keep GS/OS call classes, parameter blocks, forks and open-file state private to the FST. |

P8 I/O runs synchronously on the emulator thread. The adapter owns its root descriptor and open files. The GS/OS worker depends on the GS/OS engine bindings. P8 uses the shared date decoder on MLI values directly, leaving memory reads to each adapter. A TXT file with auxiliary type zero now uses the same `TEXTpdos` FinderInfo signature as GS/OS.

### Future worker integration

The current GS/OS backend has global `host_root`, configuration, engine bindings and a temporary allocation pool. Serialize both adapters through the same service. Give the service sole responsibility for startup and teardown, or use explicit per-session contexts. A GS/OS shutdown during the switch to P8 must not invalidate a live P8 root. Enforce the requesting adapter’s access mode at dispatch and in shared host operations. A single global read-only flag cannot represent both modes. Never retain temporary pool pointers across calls.

Capture guest input on the emulator thread. Submit bounded requests to the worker, wait synchronously as the existing FST does, then commit results on the emulator thread. The worker must not run guest code or wait for a native MLI continuation. Release all temporary storage on success, error and pass-through.

## BazFast 3 firmware and I/O

Redirect the ProDOS jump at `$BF00` to a 65C02 wrapper in BazFast 3's existing slot ROM. The wrapper communicates through ordinary slot I/O. BazFast reads the guest stack, inline command and parameter list through the MMU. This retains the before/after structure of [Sherlock’s ATINIT](https://github.com/ksherlock/host-fst/blob/HEAD/atinit.aii) while replacing its WDM calls and disk-based installer.

[The CPU batch loop](../src/cpus/base_6502.cpp) keeps registers local while executing instructions. The controller must never read or modify live PC, SP, A or flags through `cpu_state`. Firmware supplies the stack pointer and native result explicitly and handles all control flow. No CPU changes, instruction-fetch traps, return breakpoints, forced single-stepping or 65C02 WDM extensions are required. A synchronous I/O write completes its work before the wrapper reads the answer, even within one batch.

### Register allocation

For slot s (1–7), the I/O base is `$C080 + s × $10`. The [existing controller map](../src/devices/pdblock3/pdblock3.hpp) uses offsets `$0–$5` for command reset, byte submission, execution, error and two status bytes. Preserve `$6–$7` for the defined SmartPort command addresses. The current adapter uses offsets `$8–$F` in slot 7. Slot 5 addresses illustrate future relocation. Supporting other slots requires deriving both register addresses and firmware operands from the actual slot.

| Offset | Slot 5 / Slot 7 | Register | Direction and meaning |
|---|---|---|---|
| `$8` | `$C0D8 / $C0F8` | `HOST_SP` | Write the 8-bit stack pointer at wrapper entry, before any wrapper pushes. |
| `$9` | `$C0D9 / $C0F9` | `HOST_HEAD` | Write to dispatch one validated MLI frame using the latched SP. |
| `$A` | `$C0DA / $C0FA` | `HOST_TAIL` | Write native A on return from a combined call. Merge only the matching pending request. |
| `$B` | `$C0DB / $C0FB` | `HOST_RESULT` | Read the final P8 result byte for a handled or completed call. |
| `$C` | `$C0DC / $C0FC` | `HOST_ACTION` | Read `$00` for native pass-through, `$01` for handled or `$02` for native call with completion. |
| `$D` | `$C0DD / $C0FD` | `HOST_MLI_LO` | Read the saved native dispatcher address, low byte. |
| `$E` | `$C0DE / $C0FE` | `HOST_MLI_HI` | Read the saved native dispatcher address, high byte. |
| `$F` | `$C0DF / $C0FF` | `HOST_CONFIG` | Read interface version in bits 7–4 (initially 1), installed flag in bit 2 and P8 mode in bits 1–0 (0 off, 1 read only, 2 read/write). Reserve bit 3. |

Reads have no side effects. Only writes to command registers can initiate work. Require a fresh SP for each head, consume it once and reject stale or out-of-order commands. An unmatched tail cannot trigger an operation. Reset clears pending state. Enforce activation, memory checks, root containment and permissions even for direct register writes. Keep state separate from BazFast's block command buffer, error and status bytes. Native ProDOS can issue disk commands between head and tail.

### Slot ROM layout and native calls

BazFast calls `init_p8_host` with its slot and ROM. The adapter copies the 256-byte slot page, overlays the 58-byte wrapper at `$C774` and maps that private page. The native `JMP` and `JSR` operands are patched to the kernel’s original entry at installation. For a combined call, the adapter places the command and parameter pointer at `$C79C–$C79E` immediately after the `JSR`. ProDOS reads those bytes as inline parameters and returns to the wrapper’s tail. No resident guest RAM is allocated.

| Path | Firmware sequence |
|---|---|
| Entry | Save caller state, derive the original SP accounting for all pushes, write `HOST_SP`, trigger `HOST_HEAD` and read `HOST_ACTION`. Protect the handoff against interrupts without leaving interrupts masked across a native call. |
| Native | Restore entry state and jump directly to the saved dispatcher with the caller's original frame. |
| Handled | Advance the caller's stacked return address by three, retrieve `HOST_RESULT`, restore registers, set result flags and execute `RTS`. |
| Combined | Advance the caller's return address by three once. Restore native entry state and issue the slot-page `JSR` with the three inline bytes. Preserve native status and registers on return, write native A to `HOST_TAIL`, then return the merged result via `RTS`. |

Verify that native A and carry agree for every combined call before relying on A alone. Protect the pending inline bytes and completion state from nested calls. If a second call cannot be safely accommodated, return the appropriate busy error without overwriting the outer frame. Never dispatch through the patched `$BF00` recursively.

## Kernel recognition

The installer checks the running global page. The values below came from booting each kernel with its own BASIC.SYSTEM on the enhanced IIe. The byte at `$BFFF` alone cannot identify a release.

| ProDOS | `$BFFF` | Original `$BF00` jump | Final `$BF03` jump |
|---|---|---|---|
| 1.1.1 | `$01` | `$BFB7` | `$FCE5` |
| 1.9 | `$08` | `$BF4B` | `$FCEC` |
| 2.0.3 | `$23` | `$BF4B` | `$FCC8` |
| 2.4.2 | `$24` | `$BFB7` | `$FC9E` |
| 2.4.3 | `$24` | `$BFB7` | `$FC9C` |

The [installer](../src/devices/hostfst/p8/p8host.cpp) checks both jumps and the dispatcher instructions at `$BFB7`. On 1.9 and 2.0.3 it also verifies `PHP / SEI / JMP $BFB7` at `$BF4B`. Both the pass-through JMP and the combined-call JSR in the private ROM use the saved native entry. Reset restores that target only while the wrapper owns the vector.

The frame callback and slot visibility handler wait for a populated device table, visible slot ROM and the observed idle value `$55` at `$BF9B`. BASIC.SYSTEM can clear the prefix, so a zero at `$BF9A` is valid. Unknown signatures, including third-party MLI replacements, leave the native vector alone. Other 2.4 releases remain unverified.

### BazFast device count

BazFast defaults to 32 units on the IIgs and 8 on other machines. Changing the selector saves a single override across machines. BazFast returns the same unit count for standard and extended SmartPort STATUS calls to unit zero. GS/OS queries the standard interface during discovery before issuing extended status calls. The setting is independent of host access and the running OS. It changes the next count response without rewriting a running guest’s device table or ejecting media. Direct I/O still uses the controller’s full capacity.

## Automatic installation

1. **Observe the guest.** With an open P8 root, check the global page at frame boundaries. Retry when writes to `$C006` or the IIgs state register `$C068` expose external slot ROM. This handles applications waiting inside internal ROM between frames. The boot device can be a floppy. Installation requires no SmartPort discovery transaction.
2. **Check readiness.** Require main RAM at `$BF00`, the adapter’s visible page at `$C700`, a valid nonempty native device list, idle MLI and a [recognized dispatcher](#kernel-recognition). Leave unknown vectors untouched and retry at later opportunities. Enabling access at the BASIC prompt can leave the native vector in place until the guest next exposes the slot ROM.
3. **Install once.** Save the original entry, specialize both native call operands, attempt to register a logical unit and replace the operand at `$BF01–$BF02` with `$C774`. A full device list still permits pathname access. The first all-unit `ON_LINE` can reveal a conflicting native `/HOST`.
4. **Track ownership.** While `$BF00` still jumps to the wrapper, leave the installation in place. If another loader takes over, discard stale handles and saved state without writing the old vector, prefix or device list into its global page. Resume detection for the new kernel.
5. **Retire safely.** On reset or an accepted Off request, restore the saved target and remove the owned unit only if the wrapper still owns the vector. Reset clears pending state and retires handles. Switching Off releases the root. Switching back on opens the root and resumes detection.

### IIgs memory mapping

The IIgs FPI controls which fast RAM the CPU sees. Use physical bank zero for the ProDOS global page, stack, parameter lists and data. Require main memory for both reads and writes on every page touched by a request and require I/O and language card shadowing. The Mega II supplies the slot ROM and controller registers. Its internal ROM switch follows the FPI.

When the adapter writes guest data directly, mirror the changed bytes into Mega II RAM wherever the current shadow register enables it. Check each 1 KiB region separately. This includes directory reads, file buffer preloads, transfer counts and other output parameters. Leave unrelated display bytes intact. The wrapper continues to use 8-bit instructions in the ProDOS 8 environment. Host-only calls preserve the hidden accumulator byte. A combined call retains native MLI behavior.

### Future firmware integration

The external BazFast source is `pdblock3/pd_block3_firmware.a65` in the firmware checkout. Its first page assembles at `$C800` and also maps at `$Cn00`. The current listing leaves 135 bytes at `$Cn74–$CnFA` between `driver_end` and `BYTES_ADDR`. Preserve the `sp_entry = pd_entry + 3` relationship, identification bytes at `$CnFB–$CnFF` and driver origin at `$C900`.

For arbitrary slots, relocate all slot-dependent operands, choose one eligible controller when several are present and verify operation when another card selects its expansion ROM. Compare the assembled [2 KiB ROM](../assets/roms/cards/pdblock3/pdblock3.rom) in a scratch directory before changing the shipped asset. The Phase 6B build requires no external firmware installation.

## MLI dispatch

A conventional call is `JSR $BF00` followed by one command byte and a little-endian parameter-list pointer. The list begins with a parameter count. For a stacked JSR return address R, the command is at R+1, the pointer at R+2 and the continuation at R+4.

| Decision | Action |
|---|---|
| Native | Execute the original entry with its original stack, inline parameters, registers and flags. Do not advance the PC or preempt native error handling. |
| Host | Validate the full call, perform the operation, write permitted outputs, consume the two-byte return address exactly once and resume at R+4. |
| Combined | Save a continuation, let ProDOS execute the original call once, then merge results before the caller executes its next instruction. |

- Use mapped guest memory access with no speculative I/O reads. Validate the command, list, Pascal strings, return frame, buffer lengths, writable ranges, page protection and address wrapping before host side effects. Snapshot aliased inputs. Validate only what is needed to decide ownership before pass-through.
- On host success return A = 0, carry clear, zero set. On error return the P8 error byte in A, carry set, zero clear. Preserve X, Y, the caller's interrupt state and unrelated CPU state, including the IIgs accumulator high byte. Match native traces for remaining flags, stack wrap and visible MLI globals. Update last-device information only for appropriate successful calls.
- The adapter keeps one pending continuation per instance. Nested dispatch while it is occupied returns `$50`. A tail without a pending request has no effect. Further qualification should cover interrupts, stack wrap and changes to memory mapping during a native call.
- Unrecognized calls, interrupts, time requests and ordinary disk activity pass through. Calls bypassing the MLI entry are outside the guarantee.

### Phase 5A — volume identity and enumeration

Follow the ProDOS Filing Interface (PFI) in Apple's GS/OS 6.0.1 source, under `GS.OS/Drivers/ATRam/PFI`. The relevant routines are `PUN_ROM` in `PFI_cmdsubs5.aii`, `hooks4` in `PFI_cmds2.aii`, `MOUNT5` in `PFI_cmds.aii`, `PDOS_DEVICE` in `PFI_cmdsubs3.aii`, and `L_DSP11A` and `OL_ALL` in `PFI_cmdsubs1.aii`. The adapter implements the normal ProDOS device-list mode for one share. AppleTalk session calls remain outside scope.

- Read `DEVCNT` at `$BF31` as the last index, with `$FF` indicating no devices. The 14 entries at `$BF32–$BF3F` are `DEVLST`. Compare only the high nibble to determine occupancy. An empty drive still owns its unit. Try `$70 $F0 $60 $E0 $50 $D0 $40 $C0 $30 $20 $A0 $10 $90` in order. Reserve slot 3 drive 2 for /RAM and skip slot zero.
- Append the first free unit ORed with `$04`. Increment `DEVCNT` and leave the vectors at `$BF10–$BF2F` unchanged. Store the unadorned assigned unit in `DEVNUM` at `$BF30` on successful host calls. If every unit is occupied, retain file access by pathname and omit the device entry and ON_LINE record. Recheck the assignment if an application changes the device list. Only remove the owned entry on teardown.
- A specific `ON_LINE` masks off the low nibble and returns a zero-padded 16-byte record containing the unit ORed with the name length, followed by `HOST`. The length and the device-list characteristic both happen to be four. Other specific units pass through.
- Before all-unit `ON_LINE`, remove the host entry so native ProDOS cannot probe an unassigned vector. Run native enumeration once and restore registration on return, including error returns. On success put the network record first, preserving the native records in their original order, including error responses and the terminator. Never write beyond 256 bytes.
- If all-unit enumeration discovers a native `/HOST`, leave the native volume in control of the name and omit host registration until a later enumeration clears the conflict. Existing open references retain their original ownership. The adapter relies on application enumeration to discover name collisions. Automatic detection at boot and media change remains a qualification item.
- `READ_BLOCK` and `WRITE_BLOCK` against the assigned unit return `$88` (network error), without touching the buffer or host files. Unit zero returns `$28`. Other units pass through. Reading a directory as a stream remains supported. Utilities that require physical directory blocks cannot catalog or copy this way.

### Paths and prefixes

Compare the entire first component case-insensitively. `/HOST` and `/host/` select the root. `/HOST2` is unrelated. Route relative names to the share only while a host prefix is active. Always honor an explicit native volume. Preserve the distinction between no prefix and a root prefix.

- Validate P8 Pascal paths against the target release's limits, including the expanded prefix. Use a 64-byte pathname limit and reserve room for a trailing slash on prefixes. Components are 1–15 ASCII characters starting with a letter, followed by letters, digits or periods. Reject empty interior components, traversal, embedded NULs and host separators. Normalize case for lookup and preserve representable case for display.
- `SET_PREFIX` on a host directory validates it before committing. `GET_PREFIX` returns the canonical absolute prefix with trailing slash. A native or empty prefix change runs through ProDOS. Discard the host prefix only on success. Failed changes leave the previous prefix usable.
- Keep native prefix storage intact. Verify the active indicator at `$BF9A` and alternate prefix handling at `$BF97` against each release. Never put a fabricated pointer into native prefix storage. Restore only state still owned by the adapter. Test native absolute paths while a host prefix is active.
- Resolve both operands of `RENAME` independently. Pass two native names through, reject mixed volumes, and enforce P8 rename restrictions within the share. No implicit copy/delete. Protect the root, active prefix and open objects from destructive changes.

## File operations

Counts below exclude the count byte. Use P8 layouts, little-endian fields and 24-bit marks and EOF. Compare layout and error behavior with native P8 for each supported version.

| Call | Count | Required behavior |
|---|---:|---|
| `$C0 CREATE` | 7 | Create a new ordinary file or subdirectory exclusively. Apply requested supported metadata. Never truncate an existing name. |
| `$C1 DESTROY` | 1 | Remove exactly the requested file or empty directory after access and busy checks. Never recursively delete. |
| `$C2 RENAME` | 2 | Rename within the allowed directory without replacing an existing target. Handle case-only changes safely or reject them. |
| `$C3 SET_FILE_INFO` | 7 | Update supported access, type, auxiliary type and modification fields. Respect backup-bit rules. Preserve unrelated metadata. |
| `$C4 GET_FILE_INFO` | 10 | Return access, type, auxiliary type, storage type, blocks used, modification and creation dates/times consistent with directory entries. |
| `$C5 ON_LINE` | 2 | Enumerate as described above. |
| `$C6 SET_PREFIX`, `$C7 GET_PREFIX` | 1 | Maintain the active host or native prefix. |
| `$C8 OPEN` | 3 | Validate the supplied 1 KiB I/O buffer, access and sharing. Allocate a reference only after opening the file or constructing a directory snapshot. Start at mark zero. |
| `$C9 NEWLINE` | 3 | Store mask and match byte per reference. A zero mask disables matching. |
| `$CA READ` | 4 | Copy at most the requested count. Include the matching newline byte. Return the actual count and advance by that amount only. A nonzero read starting at EOF returns `$4C` with zero transferred. A short final read with data succeeds. |
| `$CB WRITE` | 4 | Write at the current mark, retaining untouched bytes. Extend EOF as needed. Report actual progress even on partial failure. Never silently wrap a 24-bit offset. |
| `$CC CLOSE`, `$CD FLUSH` | 1 | Close or flush one reference. Reference zero applies file-level rules to both host and native files. Report delayed errors. |
| `$CE SET_MARK`, `$CF GET_MARK` | 2 | Seek within zero through EOF inclusive or report the current position. A failed seek leaves the mark unchanged. |
| `$D0 SET_EOF`, `$D1 GET_EOF` | 2 | Resize or report length. Zero-fill growth and clamp a mark beyond a shortened EOF. Reject directory mutation. |
| `$D2 SET_BUF`, `$D3 GET_BUF` | 2 | Validate and change or return the guest I/O buffer address. Do not expose a host pointer. |
| `$80 READ_BLOCK`, `$81 WRITE_BLOCK` | 3 | Return `$88` for the host unit. |
| `$65 QUIT` | Native | Flush and retire P8 resources on a valid exit before transferring control. Let ProDOS handle the exit. The call may never return. |

### References and file levels

The adapter reserves eight host references in `$40–$47`, following the GSPlus convention. Qualify the range against native and installed network providers before claiming it. A closed reference in the reserved range returns `$43`. A native reference always goes to ProDOS, regardless of prefix. Reject a second incompatible open of the same host object, including aliases.

Each entry holds host identity and handle or directory snapshot, effective permissions, guest I/O buffer address, file level, mark, translation mode, newline mask and match byte. Check alignment, protected pages and overlap with other allocated buffers for `OPEN` and `SET_BUF`. Verify interactions with native buffer allocation in both open orders. Do not overwrite native file control blocks.

Capture LEVEL at open. For `CLOSE 0` and `FLUSH 0`, process entries whose opening level is greater than or equal to the current level. Run the native call once as well. Attempt all eligible host entries even after an error. Preserve a native error first, otherwise return the first host error. Do not drop a pending flush error on close.

**Porting detail.** The GSPlus source inspected uses `$BFD8` for LEVEL. The [P8 global layout](https://github.com/markpmlim/ProDOS8/blob/master/MLI.SRC/GLOBALS.S) and [ProDOS Inside and Out](https://mirrors.apple2.org.za/ftp.apple.asimov.net/unsorted/Prodos%20Inside%20And%20Out-2745%20--%20Dennis%20Doms%20and%20Tom%20Weishaar%20--%20%28%20WeLib.org%20%29.pdf#page=197) place it at `$BF94`. Test with deliberately different values in the two locations.

### Directory files

P8 applications commonly use `OPEN` and `READ` to catalog a directory. Build a read-only byte stream at open. Keep it stable through partial reads and seeks. Reopening takes a fresh snapshot. No changes to that stream can propagate back to the host.

1. Use the same component and collision rules for enumeration and path lookup. The POSIX adapter scans open directory descriptors with `fdopendir` so each path component stays anchored to the selected root. Omit hidden metadata, unsupported host objects and unrepresentable names. Never truncate or invent aliases. If names collide under P8 case folding, omit the ambiguous group, reject direct access and report the collision in diagnostics.
2. Sort by folded name and collect metadata for visible entries. Surface enumeration failures as errors. Never present a failed scan as an empty directory. Bound both entry count and encoded size before allocation.
3. Encode zero-initialized 512-byte blocks. Each starts with four bytes for links followed by thirteen 39-byte entries. The first entry of block zero is a volume header (storage nibble `$F`) or subdirectory header (`$E`). Use the final path component for a subdirectory name. Set entry length `$27`, entries per block `$0D`, and the visible child count. Encode one block even for an empty directory. For N children the stream length is `512 × ceil((N + 1) / 13)`.
4. Encode names, case bits where supported, access, file and auxiliary types, storage type, block count, 24-bit EOF and dates. Use directory type `$0F` and subdirectory entry storage nibble `$D`. For ordinary files derive seedling, sapling or tree presentation from logical length. Count logical data and index blocks consistently. Do not expose host inode numbers or disk geometry.
5. Begin with zero physical pointers and links as in Sherlock's directory stream. Verify multi-block listings with actual clients. Directory EOF, mark and reads are byte-based. Reject writes and resizing. Never enable raw reads to satisfy a utility that follows physical pointers.

### Space reported by CATALOG

For the root, `GET_FILE_INFO` returns total blocks in the auxiliary field and used blocks in the blocks-used field. BASIC.SYSTEM displays the difference as free space. These are logical 512-byte counts.

- Normally, used space includes the root directory stream and its immediate visible entries. The adapter counts at least one block per file and adds index blocks for sapling and tree files. It does not walk every descendant on a catalog request.
- Read Only reports total equal to used. A display of 12 used and 0 free can therefore indicate read-only access.
- Read/Write adds the space available to the host user from `fstatvfs`, converted to 512-byte blocks. Total is capped at 65,535. If usage already fills that counter and host space remains, the adapter reduces the displayed usage to leave up to 32,768 blocks free. The display limit does not constrain the folder’s actual size.
- When the native device table is full, BASIC.SYSTEM can query the last native unit for space after listing the host directory. The stock IIgs 2.4.3 test showed the 280-block boot floppy’s figures. Treat that footer as unreliable in this configuration. The values returned by a direct `GET_FILE_INFO` on `/HOST` still use the host calculation.
- The [test quota](../src/devices/hostfst/p8/p8faults.hpp) replaces normal accounting with a recursive count of visible entries and a fixed total. This lets tests exercise disk-full recovery without filling the host disk.

### Host data and metadata

- P8 accesses the data fork only. Preserve existing resource forks, Finder information and metadata streams on data writes, EOF changes and rename. An explicit permitted file deletion removes its associated metadata. Follow [Host FST metadata conventions](HostFST_AD.md) on each platform. Reject an unsupported metadata update instead of promising persistence.
- Use the same type inference, date conversion and eligible text modes as Host FST. Binary data passes unchanged. Keep transformations byte-for-byte so marks, EOF and transfer counts remain meaningful. Apply newline matching to translated guest bytes. Write from a copy and never mutate guest source buffers. Test CR/LF and Merlin conversions separately.
- The maximum representable file length is `$FFFFFF` bytes. Exclude larger data forks from catalogs, reject direct access with a range error and never truncate them for display. Validate arithmetic before seeks, allocation or I/O. The volume has no artificial 32 MiB image limit.
- Host changes appear on a new lookup or directory open. An existing open handle remains bound to its original object. Detect replacement, disappearance or conflicting modification before further destructive operations. Refuse stale writes and require reopen. Concurrent editing is unsupported. Identity checks reduce conflicts but cannot guarantee atomic exclusion from other host programs.

## Host safety and failures

The selected folder is the access boundary. Resolve from an anchored root using platform operations that prevent link traversal and path substitution. Reject symlinks, junctions, reparse points, device names, alternate-stream syntax and special files in guest paths. Reject mutation of multiply linked regular files when isolation cannot be guaranteed. Never concatenate unchecked guest input with a host path. Check containment and access for both sides of a rename. Backend-owned metadata streams are private.

Read-only mode blocks every mutation, including metadata updates, truncation and creation. Enforce host permissions and P8 access bits independently. Never elevate privileges or change permissions to make a failed operation succeed.

Open existing files without truncation. Only an explicit permitted operation may shorten or remove a file. Use exclusive creation and no-replace rename. If creation fails during metadata initialization, clean up only the object created by that request after verifying identity. Never erase an existing object as error recovery. Flush pending data on request and surface write, flush and close errors. A partial write may change the accepted range. Do not promise rollback or atomic multi-call saves.

| Condition | P8 result |
|---|---|
| Invalid parameter count or buffer | `$04` or `$56` |
| Host I/O failure without a more specific mapping | `$27` |
| Malformed path | `$40` |
| No free reference or invalid reference | `$42` or `$43` |
| Missing parent, volume or leaf | `$44`, `$45` or `$46` |
| Existing target or ambiguous name | `$47` |
| Disk full or quota exhausted | `$48` |
| Unsupported storage type | `$4B` |
| EOF or position outside range | `$4C` or `$4D` |
| Access denied or busy file | `$4E` or `$50` |
| Block I/O on the host network unit | `$88` |

Use host error helpers as a starting point. Translate to P8 codes explicitly and verify operation-specific distinctions against native traces, including write protection and cross-volume rename. Never discard the high byte of a GS/OS error and assume the remainder is valid. Initialize transfer counts on error when the output field is valid. Never report a failed mutation as success.

## Verification and rollout

### Results through Phase 6B

| Area | Verified on macOS |
|---|---|
| Build | Release builds with P8 included and omitted both passed. The assembled wrapper matched the checked-in byte sequence. |
| Five [kernel profiles](#kernel-recognition) | Each passed BASIC.SYSTEM catalog and nested reads, save and run after cold boot, read-only and writable MLI tests, mixed native and host calls, PFI enumeration, and rejection of busy or altered global pages. The original 1.1.1 User’s Disk also reached its startup menu with the share available. |
| [BazFast selector](../testdev/p8host/README.md#bazfast-selector) | On the enhanced IIe and both IIgs ROMs, standard and extended STATUS followed the F4 selection. At 8 units, ProDOS 2.4.3 returned `/HOST` at S3D1 through `ON_LINE` and showed host space in BASIC.SYSTEM. Restoring the default and rebooting restored the original device list. With ten mounted BazFast volumes, ORCA `SHOW UNITS` listed eight at the smaller setting and all ten at the default. |
| IIgs standalone | ROM 01 and ROM 03 passed the stock 2.4.3 Bitsy Bye launch, BASIC.SYSTEM catalog and nested reads, hidden accumulator and shadow RAM checks. Both saved, cold booted, loaded and ran a program on a 2.4.3 BASIC boot volume. ROM 01 also passed the P8 F4 permission checks and standalone 2.0.3 BASIC reads. |
| [GS/OS round trip](../testdev/p8host/README.md#gsos-round-trip) | On ROM 01 and ROM 03, a test System:Start launched System:P8 2.0.3 and BASIC.SYSTEM 1.5. After a fresh prompt, both cataloged /HOST, loaded a text file and saved an Applesoft program. BYE returned to GS/OS with the wrapper gone. Host FST found both files. This test bypasses Finder. |
| Applications | FILER 1.0.1 from the 1.1.1 User’s Disk copied files both ways under the 2.4.3 kernel. AppleWorks 4.3 saved a document. Copy II Plus 8.4 listed the logical device but could not catalog or copy through physical directory blocks. |
| Failure cases | The [failure suite](../testdev/p8host/README.md#phase-5-failure-tests) exercised quotas, unexpected disk-full errors, short writes, flush and close errors, root replacement, case collisions, reset and invalid guest inputs. |
| Live access | [F4 tests](../testdev/p8host/live.py) exercised independent mode changes, refusals, preserved references, write protection and reactivation on the IIe and IIgs. The IIgs test invoked the WDM handler directly. Finder caching remains unverified. |
| Shared folder | Tests simulated the native picker returning a different directory on each machine. An open reference blocked the switch. Closing it allowed the change. P8 then read the new directory’s contents. The native picker interaction itself remains a manual check. |
| Defaults and persistence | Verified creation of `Documents/GS2HostFiles` separately from the machine directory, startup with saved GS/OS Read Only and P8 Off, and enabling P8 from BASIC without rebooting. |

### Reproducing the checks

Use the [smoke harness](../testdev/p8host/README.md) with disposable host folders and temporary disk copies. The `--kernel` option copies the input before CiderPress2 builds a BASIC boot volume from its `PRODOS` and `BASIC.SYSTEM`. Run these commands from the repository root with `disk` pointing to a 2.4.3 source image.

```sh
python3 -B testdev/p8host/smoke.py "$disk" --platform 5
python3 -B testdev/p8host/smoke.py "$disk" --platform 6
python3 -B testdev/p8host/smoke.py "$disk" --kernel 2.4.3 --live p8
python3 -B testdev/p8host/smoke.py "$disk" --kernel 2.4.3 --live gsos
```

Use `--kernel` with the matching version for each source disk. Run the default MLI suite and repeat with `--writable`, `--basic` and `--basic --writable` separately. End scripted [debug sessions](gs2debug.md) with `c.quit()`. Keep originals unchanged.

### Manual checks for live changes

1. Open a host file for writing. Select Read Only, then Off for that OS. Each request should produce a message and leave the previous selection intact. Confirm that the open reference still works and the other OS’s mode can change.
2. Close the file and switch to Read Only. Open a reader, switch to Read/Write and confirm that the existing reference still rejects writes. Switch back to Read Only with the reader open. Close and reopen the file to obtain new permissions.
3. With a file or directory open, choose a different folder. Verify that the old path and reference survive. Close the reference and select the new folder again. Reopen the catalog to confirm the new contents. Check both settings and the shared path after restarting.
4. Start with ProDOS 8 Off. Enable it at the BASIC prompt and issue `CATALOG /HOST`. Check the catalog after slot ROM becomes visible. Repeat on GS/OS with Finder and record whether it refreshes automatically.

### Acceptance plan

The following matrix includes future qualification work. The results above identify the checks completed for this milestone.

| Stage | Acceptance tests |
|---|---|
| 1. Trace and pass-through | Boot write-protected media, trace activation and exit, compare PC, stack, flags, globals and native results with the feature off. Exercise non-P8 code at the same address, existing ATINIT, interrupts, resets and native MLI errors. Verify no boot-image changes. |
| 2. Read-only volume | Test specific and all-unit enumeration, full lists, error records, media insertion, duplicate HOST, prefix switching and failed prefix changes. Catalog directories with 0, 12, 13, 25 and 26 children. Read across block boundaries, seek, match newlines and load a program. Confirm every mutation fails without host changes. |
| 3. Writable volume | Run the BASIC.SYSTEM example, copy in both directions, compare binary bytes and metadata after reboot, test random writes, EOF growth and shrink, rename, busy and nonempty directory deletion. Verify that editing one file never changes siblings. |
| 4. Mixed ownership | Interleave native and host opens, exhaust references, reuse closed numbers, vary LEVEL, issue close/flush-all and check protected buffers. Change the prefix with both kinds of file open. Confirm host block calls fail and disk block calls still work. |
| 5. Failure injection | Simulate short writes, disk full, permission loss, failed flush/close, root removal, external replacement and interrupted remount. Check carry, A, transfer count, mark, surviving host bytes and handles. Exercise malformed guest pointers, case collisions and links using disposable sentinel files outside the share. |
| 6. Platform qualification | Select folder A once on the IIgs and verify both OSes see its contents. Select folder B on the enhanced IIe, restart and verify both OSes now see B. Exercise all nine mode combinations across OS transitions and restarts. Verify independent access, denied GS/OS fork writes, downgrades with open handles, unchanged folder selection and migration from legacy settings. Repeat on macOS, Linux and Windows NTFS. Test enhanced IIe and both IIgs ROMs, standalone P8 and GS/OS → P8 → GS/OS. Verify fork preservation and FST remounts. Measure disabled and enabled CPU overhead. Publish only tested combinations. |

### BazFast regression tests

- Exercise slots 5 and 7, multiple controllers, absent hardware, hidden slot firmware and access off. Check computed register addresses and verify exactly one owner. Confirm the GS/OS FST still works without BazFast.
- Compare single-instruction and normal batched execution for all three paths. Include stack wrap, interrupts, unexpected register writes, nested entry, stale tails and a changed vector. Check that only the intended request can modify host data.
- Verify boot and SmartPort signatures, disk status, reads and writes before and after activation. Exercise native disk I/O between head and tail, including a call that selects another card's expansion ROM. Confirm command buffers and results remain independent.
- Test mode changes, reset and removal while a completion is pending. Verify vector restoration, no repeated installation and no changes to boot media.

Keep call tracing optional. Log activation decisions, command, routing, unit or reference, result and transfer count. Omit file contents and absolute host paths by default. Provide a visible reason when a configured share cannot activate.

### Remaining compatibility questions

- How does Finder refresh a volume after Off, reactivation or a folder change?
- Which reference ranges work with BASIC.SYSTEM, launchers and existing network extensions? Can any third-party MLI patch be supported without double dispatch?
- Which prefix indicators, native buffer reservations and directory header fields do real clients inspect directly? Capture fixtures before finalizing the compatibility rules.
- Which platform-specific metadata writes can round-trip reliably? Document unsupported combinations alongside the existing Host FST limitations.

### Implementation references

- Kelvin Sherlock's [host-fst](https://github.com/ksherlock/host-fst) and [GSPlus host_mli.c](https://github.com/ksherlock/gsplus/blob/master/src/host_mli.c) supply the guest stub, routing patterns and directory encoder. Preserve attribution and license notices for adapted code.
- The [ProDOS 8 v2.03 disassembly](https://github.com/markpmlim/ProDOS8/tree/master/MLI.SRC) provides loader, device search, prefix, close and global-page behavior for that release.
- [Host FST](HostFST.md), [metadata design](HostFST_AD.md) and [WDM usage](WDM.md) describe the existing GSSquared integration.
