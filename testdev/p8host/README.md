# BazFast 3 ProDOS 8 host test

The [adapter and ROM wrapper](../../src/devices/hostfst/p8/) build as part of the Host FST library. This directory contains the regression harness and failure scenarios. The harness tests the [slot-ROM design](../../Docs/ProdosHostFiles.md) on the enhanced IIe and IIgs with BazFast 3 in slot 7 and the [recognized ProDOS kernels](../../Docs/ProdosHostFiles.md#kernel-recognition). The adapter builds by default on macOS. F4 exposes a shared Host Folder with separate GS/OS and ProDOS 8 permissions, both initially Read/Write. The environment variable overrides the initial ProDOS selection for testing.

| GS2_P8_HOST_TEST | P8 access |
|---|---|
| unset | Saved preference |
| `0` | Off |
| `1` | Read only |
| `rw` | Read/write on macOS |

**Writable mode lets guest software change and delete real files in the selected folder.** Use a disposable folder and trusted software. GS/OS continues to use the same folder setting and its own access rules.

## Build and test on macOS

Run from the GSSquared repository root. The build uses the assembled `wrapper_bytes.inc` when Merlin32 is unavailable. To rebuild the overlay it looks for Merlin32 on PATH or in `~/src/Merlin32_v1.1/MacOs`. You can also supply `-DMERLIN32=/absolute/path/to/Merlin32`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGS2_P8_HOST_TEST=ON
cmake --build build --parallel --target GSSquared
disk="$HOME/src/AppleIIDisks/Prodos Various/ProDOS_2_4_3.po"
python3 testdev/p8host/smoke.py "$disk" --conflict
python3 testdev/p8host/smoke.py "$disk" --writable
python3 testdev/p8host/smoke.py "$disk" --filer "$HOME/src/AppleIIDisks/Prodos Various/ProDOS 1.1.1.dsk"
```

The first test waits for the Bitsy Bye menu, cold-resets the machine, and verifies the wrapper after the menu returns. It injects a small MLI caller into disposable guest RAM and checks the stack, registers, carry, native disk reads, combined and host-only ON_LINE, catalogs, file data, EOF, write refusal and closed references. It also exercises native and host prefix changes, eight simultaneous handles, newline reads, Finder metadata, symlink exclusion, directory refresh and a two-block directory. The macOS harness isolates settings under a temporary home, selects a temporary Host Folder, boots a read-only copy of the image and exits through the debug protocol.

The writable suite checks exclusive creation, overwrite across a block boundary, growth, truncation, access and date changes, rename, busy files, deletion, resource forks and the 24-bit limit. It checks both orders of native and host buffer allocation, reference exhaustion and reuse, prefixes, block calls and LEVEL filtering for CLOSE and FLUSH. It creates all host fixtures inside the temporary home.

The FILER test boots a temporary writable copy of 2.4.3, enters BASIC.SYSTEM and mounts a temporary read-only copy of the User’s Disk in drive 2. It extracts RAM5 from the copy with CiderPress2 (override with `--cp2 /path/to/cp2`). FILER copies RAM5 to /HOST, reboots and copies it back to the boot volume as ROUNDTRIP. The harness checks the bytes via native and host MLI calls plus access, type, auxiliary type, storage, blocks and modification date. The undated original receives a creation date. The emulator discards the working disk on exit.

### Kernel compatibility

Use `--kernel` with `1.1.1`, `1.9`, `2.0.3`, `2.4.2` or `2.4.3`. The harness copies the input first, then uses CiderPress2 to build a temporary read-only volume named `PRODOS.TEST` containing just PRODOS and BASIC.SYSTEM from that copy. This isolates the actual kernel from startup menus and applications.

```sh
disk="$HOME/src/AppleIIDisks/Prodos Various/ProDOS 1.1.1.dsk"
python3 -B testdev/p8host/smoke.py "$disk" --kernel 1.1.1
python3 -B testdev/p8host/smoke.py "$disk" --kernel 1.1.1 --writable
python3 -B testdev/p8host/smoke.py "$disk" --kernel 1.1.1 --basic
python3 -B testdev/p8host/smoke.py "$disk" --kernel 1.1.1 --basic --writable
```

The read-only MLI run also simulates replacement of the global page, checks rejection of invalid or busy kernels, then restores a valid page and verifies reinstallation. The native comparison uses the original entry for each kernel.

For the BASIC application test, use a ProDOS 2.4.3 disk that starts BASIC.SYSTEM directly. These commands create a separate test disk using CiderPress2.

```sh
cp2="$HOME/src/cp2_1.0.5_osx-x64_sc/cp2"
tmp=$(mktemp -d)
"$cp2" cdi "$tmp/basic.po" 140k prodos
cp "$disk" "$tmp/source.po"
"$cp2" copy "$tmp/source.po" PRODOS BASIC.SYSTEM "$tmp/basic.po"
python3 testdev/p8host/smoke.py --basic "$tmp/basic.po"
python3 testdev/p8host/smoke.py --basic --writable "$tmp/basic.po"
```

The read-only BASIC test enters `CATALOG /HOST` and `BLOAD /HOST/HELLO.TXT,A$4000,TTXT` and checks the bytes at $4000. It then changes the prefix, lists a subdirectory and checks a relative load at $4100. The writable test creates a directory, changes the prefix, saves an Applesoft program and verifies its type. It cold-boots, loads the program from /HOST and checks the output of RUN. All tests use the normal batched CPU without ATINIT.

## IIgs tests

Run the original 2.4.3 Bitsy Bye disk through the harness. It copies the image, selects BASIC.SYSTEM, catalogs the share, reads nested files and checks that all 14 native device entries survive. It also compares fast and shadow RAM after a read and checks the 65816 hidden accumulator. For the write test, CiderPress2 prepares a second boot volume that starts BASIC directly.

```sh
for platform in 5 6
do
    python3 -B testdev/p8host/smoke.py "$disk" --platform "$platform"
    python3 -B testdev/p8host/smoke.py "$disk" --platform "$platform" --basic --kernel 2.4.3 --writable
done
```

### BazFast selector

Run `python3 -B testdev/p8host/smoke.py "$disk" --kernel 2.4.3 --platform 5 --live bazfast`. Repeat with platforms 3 and 6. The test sends standard and extended SmartPort STATUS calls, changes the F4 selector from the platform default (8 on the IIe, 32 on the IIgs) to the other count and back, and cold boots after each change. At eight units it checks the ProDOS network entry, catalog and `ON_LINE` result for S3D1.

### GS/OS round trip

Set `gsdisk` to a GS/OS boot HDV with Host FST installed, System:P8 version 2.0.3 and BASIC.System at the root. The commands below assume the GSHD1 image with a root STARTUP program. Omit the move if there is no STARTUP. This replaces System:Start only in a disposable copy. Use Merlin32 and CiderPress2 on macOS.

```sh
(
    set -e
    tmp=$(mktemp -d)
    cp "$gsdisk" "$tmp/boot.hdv"
    cp testdev/p8host/transition.s "$tmp/"
    (
        cd "$tmp"
        cp2="$HOME/src/cp2_1.0.5_osx-x64_sc/cp2"
        "$HOME/src/Merlin32_v1.1/MacOs/Merlin32" . transition.s
        "$cp2" add --overwrite boot.hdv:System START
        "$cp2" set-attr boot.hdv type=S16,aux=0x0000 System:Start
        "$cp2" move boot.hdv STARTUP OLD.STARTUP
    )
    for platform in 5 6
    do
        python3 -B testdev/p8host/smoke.py "$tmp/boot.hdv" --platform "$platform" --transition
    done
)
```

The [launcher](transition.s) queries Host FST, launches BASIC.SYSTEM through QuitGS and returns after BYE. The harness sends Return for a fresh BASIC prompt before issuing commands. It catalogs /HOST, loads HELLO.TXT, verifies its contents in memory, saves ROUNDTRIP and checks the saved Applesoft bytes. On return, the launcher records successful GetFileInfoGS results for both HELLO.TXT and ROUNDTRIP in text RAM. The harness checks those results and verifies the ProDOS vector has been replaced. It makes a fresh writable copy for each run.

## Phase 5 failure tests

Run these from the repository root using the disk variables above. Each invocation creates an isolated host folder, settings and boot disk copy. The harness clears inherited quota and fault settings before selecting a scenario.

```sh
python3 -B testdev/p8host/smoke.py "$disk" --failures quota
python3 -B testdev/p8host/smoke.py "$disk" --failures fault
python3 -B testdev/p8host/smoke.py "$disk" --failures safety
python3 -B testdev/p8host/smoke.py "$tmp/basic.po" --basic --failures quota
python3 -B testdev/p8host/smoke.py "$disk" --failures collision --temp-dir "$case_sensitive_dir"
```

For the collision test, set `case_sensitive_dir` to a writable folder on a case-sensitive filesystem. It creates two files with names that fold to the same ProDOS name. OPEN, CREATE and DESTROY must reject both names and the catalog must omit them.

To exercise disk-full handling interactively with a disposable Host Folder, use either command below. Both modes perform real writes to that folder.

```sh
GS2_P8_HOST_TEST=rw GS2_P8_HOST_QUOTA=100 ./build/GSSquared -p 3
GS2_P8_HOST_TEST=rw GS2_P8_HOST_FAULT=short:3,enospc:7,flush,close ./build/GSSquared -p 3
```

The quota is a simulated capacity of 1 through 65,535 logical 512-byte blocks. It counts existing visible files, index blocks and directories under the share, including the root. Subdirectories are scanned synchronously up to the ProDOS path limit. Use a small local folder. The displayed usage stops at the quota if other host programs add files. Overwrites within the current allocation still work. CREATE and SET_EOF reject unaffordable growth with $48. WRITE accepts the largest prefix that fits and returns $48 with the transferred count. Truncation and deletion release blocks.

The fault list is independent of reported capacity. It applies to all host files on this adapter, in request order. Relaunch to rearm it.

| Setting | Effect |
|---|---|
| `short:N` | Limit each underlying write to N bytes and exercise the retry loop. |
| `enospc:N` | After N accepted bytes, fail one underlying write with ENOSPC. Zero fails the first write. |
| `flush` | Fail the first dirty flush with $27 and keep the file dirty for retry. |
| `close` | Report $27 after the first successful regular file close. The reference is retired. |

Byte limits are decimal and at most 65,535. Invalid settings leave the writable adapter disabled. These test controls have no effect in read-only mode. A guest reset leaves the adapter's remaining fault budget intact.

The safety scenario checks invalid buffers and paths, permission loss, external edits and deletion, replacement of the selected folder and a cold reset with an open writable file. The adapter reports $45 while the original root is missing or replaced. The test restores the original root before reset and checks the persisted data again after emulator shutdown.

## Live access controls

Use a 2.4.3 BASIC boot disk prepared above. These checks use F4 and the standard macOS IIe and IIgs panel layouts. The `--live gsos` test invokes the emulator’s GS/OS WDM handler directly. Use `--platform 5 --live p8` to check ProDOS permissions on the IIgs. It does not exercise Finder caching.

```sh
python3 -B testdev/p8host/smoke.py "$tmp/basic.po" --live p8
python3 -B testdev/p8host/smoke.py "$tmp/basic.po" --live gsos
```

Check that writable references block Read Only and Off, readers allow Read Only, the other OS can change independently, and re-enabling access works without rebooting. For a manual folder test, select a different directory while a host reference is open. Confirm the old path remains selected. Close the reference, repeat the selection and reopen the catalog.

## Interactive test

Open F4 on the enhanced IIe or IIgs and click the Host Folder path to select a disposable folder. This test exposes the selected folder's eligible regular files for reading by guest software. Use only a trusted boot disk. Close open host files before changing the root. Reopen a catalog to see additions and removals within that root.

```sh
GS2_P8_HOST_TEST=1 ./build/GSSquared -p 3 -ds6d1="$tmp/basic.po"
```

For writes, replace `GS2_P8_HOST_TEST=1` with `GS2_P8_HOST_TEST=rw`. Set `GS2_P8_TRACE=1` to log the MLI command, parameter list address and dispatch result. A result of -1 means native pass-through and -2 means a combined call.

With the stock ProDOS 2.4.3 image, select BASIC.SYSTEM in Bitsy Bye and enter `CATALOG /HOST`. A successful installation prints `P8 host: installed BazFast slot 7 wrapper at $C774` in the terminal. In BASIC.SYSTEM, `PRINT PEEK(48897),PEEK(48898)` should show 116 and 199 for the wrapper, or 183 and 191 for the original 2.4.3 dispatcher. On 1.9 and 2.0.3 the original values are 75 and 191.

Both absolute and relative names work. For a shared folder containing `Work/Sub/Lines.Txt`, try

```basic
CATALOG /HOST
PREFIX /HOST/WORK
CATALOG
BLOAD SUB/LINES.TXT,A$4100,TTXT
```

Use ProDOS-compatible names of up to 15 letters, digits and periods starting with a letter. The expanded path must fit in 64 bytes. An open directory is a snapshot. The root block count includes immediate entries and their directory streams, without traversing all descendants.

To omit the adapter entirely, configure with `cmake -S . -B build -DGS2_P8_HOST_TEST=OFF` followed by `cmake --build build --parallel`.

## Phase 5A device enumeration

The slot 7 ROM supplies the MLI wrapper. ProDOS assigns the share a separate logical slot and drive using [Apple PFI allocation order](../../Docs/ProdosHostFiles.md#phase-5a--volume-identity-and-enumeration). With 32 units on the enhanced IIe the 13 native entries left slot 2 drive 2 available. The adapter logged unit $A0 and added $A4 to DEVLST. Other configurations can produce a different assignment. A full table leaves /HOST accessible by pathname only. In that case BASIC.SYSTEM can report block counts for the last native device even when the directory listing comes from /HOST.

The read-only suite compares all-unit ON_LINE against the original MLI dispatcher, checks the device list and driver vectors, exercises low-nibble variations, reboots, and simulates full, reduced and empty device lists. The optional `--conflict` check uses CiderPress2 to create a temporary native /HOST disk and mounts it in drive 2. All-unit ON_LINE gives the native name priority until a subsequent scan finds it gone.

BASIC.SYSTEM and FILER use the share for normal file operations. AppleWorks 4.3 opened a text file in a host subdirectory and saved an edited word processor document to it under a free filename.

Copy II Plus 8.4 running under ProDOS 2.4.3 displays /HOST in the device selector after pressing `?`. Its Catalog Disk and Copy Files commands both read physical directory blocks. The adapter returns Apple's network error $88. The program displays `ERROR $88` or `NO FILES` respectively. Use FILER for file copies.

## FILER compatibility check

Boot a writable copy of ProDOS 2.4.3, select BASIC.SYSTEM, then mount the ProDOS 1.1.1 User's Disk in slot 6 drive 2. Enter `-/PRODOS/FILER` and choose File Commands, Copy Files. Use full destination filenames.

- Copy `/PRODOS/RAM5` to `/HOST/RAM5`. In writable mode FILER 1.0.1 should report `COPY COMPLETE`. In read-only mode it reports `FILE TOO LARGE` because the read-only volume advertises zero free blocks. It stops before CREATE. A repeated request to insert the destination disk indicates a lookup failure instead.
- Copy a small `/HOST/HELLO.TXT` to `/PRODOS.2.4.3/HELLO` and compare the destination bytes with the expected ProDOS text. FILER can report success without calling READ. It uses the first data block that OPEN places in the caller's I/O buffer.

This tests FILER running under 2.4.3. Use the kernel compatibility tests above to boot 1.1.1 itself.

## What this proves

- Merlin32 assembles a 58-byte overlay for $C774. The controller maps a private copy of the slot page. The external firmware source, shipped ROM and CPU core remain unchanged.
- A frame callback verifies the dispatcher at $BFB7 and redirects the $BF00 jump operand when a recognized kernel is idle. It watches the vector for replacement and resumes detection if a new boot overwrites the wrapper. This also permits late disk insertion. A second handler on $C006 retries the same checks when the machine switches from internal to slot ROM. The IIgs also retries on state register writes to $C068. This covers Bitsy Bye waiting inside the internal ROM between frames. No SmartPort status call or per-instruction execution hook is required.
- The wrapper writes its entry SP to $C0F8 and triggers dispatch at $C0F9. The controller adjusts the stacked return for handled and combined calls. For a combined ON_LINE it supplies three inline bytes at $C79C. The firmware calls native ProDOS and writes A to $C0FA before returning.
- Host access uses the configured Host FST path and its FinderInfo, type inference, date and text converters. Directory scans and file lookups use pinned descriptors and reject links. Each open file has its own mark, I/O buffer and newline settings. Read-only mode reports zero free blocks. Writable mode uses available filesystem space, bounded by the ProDOS 16-bit volume fields. For shares too large to represent, the displayed usage is approximate.
- OPEN and SET_BUF reserve four pages in the ProDOS bitmap at $BF58. Native ProDOS keeps its own buffer table. CLOSE 0 and FLUSH 0 operate at LEVEL ($BF94) and above, then call native ProDOS once and give native errors precedence.
- The macOS adapter stores type and auxiliary type in FinderInfo, modification time in the host timestamp and P8 access and creation date in a five-byte `org.gssquared.prodos` extended attribute. Data writes and resizing operate on the original file descriptor. RENAME stays in the same directory and never replaces a target. New names use uppercase. Case-only renames return duplicate name.

## Limits

This is a POSIX adapter tested on macOS. It assumes main RAM and a visible slot 7 ROM during MLI calls. It cannot handle an MLI call with internal firmware mapped over the wrapper. It reserves references $40–$47 without general conflict negotiation. Native name conflicts are detected during all-unit ON_LINE. There is no AppleTalk session service. Boot timing, other operating systems, conflicting patches and nested calls need further qualification.

Only data forks up to 16 MiB minus one byte are visible. Incompatible names and ambiguous case variants are omitted. Writable mode requires macOS extended attributes. File operations run synchronously. Concurrent host editing is unsupported. An identity or timestamp mismatch rejects a subsequent write, but there is no transaction or rollback across MLI calls. A background worker remains future work. Use a small local test directory. The harness exercises selected MLI operations and does not certify buffer validation or full ProDOS compatibility.
