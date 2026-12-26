# Native BazFast driver for GS/OS

Install `BAZFAST.DRIVER` from [GS2.Drivers](Storage.md#mount-drivers)
and restart GS/OS. The existing ROM handles boot and ProDOS 8. The native
driver takes over after Startup on the first compatible BazFast card.

For a direct install on an unmounted copy of a boot image, CiderPress II
can copy the packaged driver with its file type and auxiliary type intact.

```sh
cp2="$HOME/src/cp2_1.0.5_osx-x64_sc/cp2"
"$cp2" copy assets/vdisk/drivers.hdv System:Drivers:BAZFAST.DRIVER /path/to/boot-copy.po
```

## Build and delivery

Run `make -C ~/src/gs2_firmware/bazfast_driver` to assemble the relocatable
driver with Merlin32 and copy it to `assets/vdisk/BAZFAST.DRIVER`. Set
`MERLIN32` and `DEST` to override the assembler and destination directory.
GSSquared builds use the supplied binaries. To refresh the installed copy
on the drivers volume after changing the assembly, run from GSSquared:

```sh
cp2="$HOME/src/cp2_1.0.5_osx-x64_sc/cp2"
work=$(mktemp -d /private/tmp/bazfast-release.XXXXXX)
cp assets/vdisk/BAZFAST.DRIVER "$work/BAZFAST.DRIVER#bb0120"
"$cp2" add --overwrite --strip-paths assets/vdisk/drivers.hdv:System:Drivers "$work/BAZFAST.DRIVER#bb0120"
"$cp2" test assets/vdisk/drivers.hdv
```

## Register map

Base = $C080 + 16 × slot. See the [register definitions](../src/devices/pdblock3/pdblock3.hpp)
and [card implementation](../src/devices/pdblock3/pdblock3.cpp).

| Offset | Slot 7 | Read | Write |
|---|---|---|---|
| 0 | $C0F0 | — | Reset FIFO |
| 1 | $C0F1 | — | Append one byte |
| 2 | $C0F2 | — | Execute |
| 3 | $C0F3 | Error | — |
| 4 | $C0F4 | Result low | — |
| 5 | $C0F5 | Result high | — |
| 6 | $C0F6 | — | Append low byte |
| 7 | $C0F7 | — | Append high byte |
| 8–F | $C0F8–FF | ProDOS 8 host B–F | ProDOS 8 host 8–A |

### Word writes

Map writes to both 6 and 7 to the existing put(byte) operation. The
[65816 store path](../src/cpus/base_6502.cpp) writes the low byte at the
effective address and the high byte at the next address. With M=0, a single
`STA $C0F6` in bank zero appends two bytes in order. No latch or CPU change
is needed. Eight stores still produce sixteen bus writes. The saving is in
guest instructions and operand loads. A word store to offset 1 would execute
after the first byte. Avoid read-modify-write instructions.

## Minimal v3 extension

Keep [v2 Extended SmartPort](../src/devices/pdblock2/pdb_structures.hpp) for
discovery, status, DIBs, control and eject. Its read/write list has no count.
Add only counted READ and WRITE to PDBlock3::execute. Use the existing 16-byte
FIFO for all versions. Each contiguous GS/OS transfer, even a single block,
takes one v3 command. Leave v1 and v2 packet formats unchanged.

| Word | Low byte | High byte |
|---|---|---|
| 0 | Version $03 | READ $01 or WRITE $02 |
| 1 | SmartPort unit (one-based) | Zero |
| 2 | Buffer address bits 0–7 | Bits 8–15 |
| 3 | Buffer address bits 16–23 (bank) | Bits 24–31 (zero on IIgs) |
| 4 | First logical block bits 0–7 | Bits 8–15 |
| 5 | First logical block bits 16–23 | Bits 24–31 |
| 6 | Byte count bits 0–7 | Bits 8–15 |
| 7 | Byte count bits 16–23 | Bits 24–31 |

The unit occupies its own word. Load the last six words directly from the
GS/OS direct page as three little-endian longwords (buffer pointer, starting
block and request count). The eight words fill the 16-byte FIFO exactly.

Save processor status and mask interrupts around
reset, packet, execute and result collection. Use byte stores for reset and
execute. Select bank zero explicitly for I/O. Make no GS/OS calls in this
sequence. Reject unknown operations and v3 packets other than 16 bytes.
An overflow flag distinguishes an overlong packet from an exact fit.

Example for a 64 KiB read from block $1234 of unit 2 to $03:8000, ending at
$04:7FFF. The distinct unit and bank make byte-order errors visible.

```text
STA words    $0103 $0002 $8000 $0003 $1234 $0000 $0000 $0001
FIFO bytes   03 01 02 00 00 80 03 00 34 12 00 00 00 00 01 00
```

Clear error and both result bytes before dispatch. Return GS/OS errors for
v3 and completed blocks at 4–5 even on failure ($0080 here on success).
Zero-extend the result before multiplying by 512 to set transferCount.

### Startup and compatibility

Startup asks the GS/OS slot arbiter for each slot in dispatcher order.
Before writing to private registers, the driver matches the BazFast boot
ROM prologue. It then uses the v2 byte FIFO to request the extended
SmartPort DIB for unit 1. Empty units return a complete DIB too. The
driver requires a 26-byte response, a nine-character ID beginning with
`BAZFAST3`, and version $0301 or later. Reads at offsets 6–7 stay unused.

If no compatible card is found, return from
Driver_Startup with A = $0010 (DevNotFound), carry set, for each candidate
DIB. Cache the failed probe for this startup pass. GS/OS installs a device
only after successful Startup (p. 215). This leaves the generated SmartPort
driver available, including for the boot device. An empty unit on a compatible
card is a successful startup with offline status.

### Reuse v2 for management

Submit the existing v2 packet (version, 16-bit command pointer, checksum)
through the FIFO. Keep the command byte and its extended list pointer in
the bank-zero native stack. The list and data may be banked.

| Operation | Extended command | Unit | Code |
|---|---|---|---|
| Advertised unit count | $40 Status | 0 | $00 |
| Online, writable, switched, capacity | $40 Status | 1–32 | $00 |
| Device identification | $40 Status | 1–32 | $03 |
| Eject | $44 Control | 1–32 | $04 |

Use the same capacity and switch state across both paths. Existing online
status and DIB queries consume the change bit. Process it on either query.
Ensure offline status also reports removal once. If v3 sees a pending change,
return $2E before accessing the image and leave acknowledgment to v2 status.
Never retry a write automatically against replacement media.

## GS/OS side

Use a single relocatable 65816 driver segment with a header and linked device
information blocks (DIBs). Start with one card in any supported slot. Provide
32 DIB candidates with unique names and private unit numbers. Discover once,
snapshot the configured 8 or 32 units at startup and return $10 for excess
candidates. Keep advertised empty units installed for later mounts. Verify
partial installation with the 8-unit setting before shipping.

Match the generated driver's slot word (including card/port) and SmartPort
unit exactly so GS/OS replaces the boot device in place. Preserve the caller's
DBR and direct page. Dispatch on A in native mode, return via RTL with A zero
and carry clear on success, or A holding the error and carry set.

| Call | Handling |
|---|---|
| $00 Startup | Probe, populate slot, unit, block count and capabilities. Block device, fast, read/write capable, no format. Track successful starts. |
| $01 Open, $04 Close | Succeed for block devices. |
| $02 Read, $03 Write | Start transferCount at zero. Validate blockSize = 512 and integral block count. Zero bytes succeeds locally. Send one packet, return actual progress. |
| $05 Status | GetDeviceStatus returns a status word and, with room for six bytes, the block count. Refresh the DIB. Support empty configuration and wait mode. No format or partition list. |
| $06 Control | EjectMedium operates on an icon as described below. Accept only empty configuration and synchronous wait mode. Follow the standard subcall table for reset and other controls. |
| $07 Flush | Return $20 for a block device. Handle host stream errors during WRITE. |
| $08 Shutdown | Release shared resources on last successful unit shutdown. Return $27 for earlier shutdowns to keep the segment resident (p. 254). |

Reject unknown calls with $20, unknown subcodes with $21 and invalid lists
with $22. Report online ($10), protected ($04) and switched ($01) in the
status word. Status itself succeeds for offline and changed media. Report
changes once on insertion and removal. Save deviceNum and callNum, set the
affected GS/OS device number and call $0002 for SET_DISKSW, then restore both.
Consume the change before the service call because it can query status again.

### Eject is intentionally per icon

A SmartPort unit is a volume. Its [BazFast icon](Storage.md) groups all images
and partitions mounted there. Resolve the requested unit through
`drives[unit - 1].key`. Never derive the icon number from the unit number.
For example, ejecting unit 9 on icon 2 also removes units 1 and 5 if they
share that icon. Unit 2 on another icon stays mounted.

Guest eject uses v2 Extended Control. The driver rejects eject for device 1.
The card resolves the unit to its icon and unmounts the whole group. Each
sibling reports its own change through v2 status polling. The guest has no
icon membership information. Keep other volumes off the boot icon if they
need independent eject, and close files across the group before ejecting.

## Host transfer path

- Validate the unit before indexing. Check online ($2F), write protection
  ($2B), count alignment ($2C), block range ($2D) and the full guest address
  range before I/O. Use wide arithmetic for data_offset + 512 × block and a
  portable large-file seek. Bound each request to its partition.
- Aim for one seek and one bulk fread or fwrite for ordinary requests. Use a
  bounded reusable staging buffer and chunk larger requests within the same
  command. Retain MMU reads and writes across bank boundaries for shadowing
  and mapping. Update activity and last block for the actual unit.
- On seek failure stop immediately. On short I/O report $27 and only count
  complete blocks. Never copy unread staging bytes. Check write and stream
  flush results. A failed write may already have modified the image.
  The same transfer loop serves legacy single-block commands.
- There is no extra emulator block cache. Leave GS/OS global cache settings
  alone. Start with direct reads and synchronous writes like Apple2TS.
  Verify deferred-write sessions and volume changes before release. A driver
  that participates in deferred caching must honor pending cached data and
  forced media reads (chapter 9). Never mix cached and direct paths blindly.

## Verification

### Prepare matched boot images

Use a fresh copy of the stock System 6.0.4 Live Install image for each run. Copy BenchmarkeD with its resource
fork, readme and test file before cloning the stock and native images.
From the GSSquared repository root on the development Mac, run

```sh
cp2="$HOME/src/cp2_1.0.5_osx-x64_sc/cp2"
disks="$HOME/src/IIgsDisks"
work=$(mktemp -d /private/tmp/bazfast-gsos.XXXXXX)
cp "$HOME/src/gsos/LiveInstall_604/Live.Install.po" "$work/base.po"
"$cp2" mkdir "$work/base.po" BD
"$cp2" copy "$disks/BenchmarkeD_800K.po" BenchmarkeD BD.ReadMeFirst File512K "$work/base.po:BD"
cp "$work/base.po" "$work/stock.po"
./build/GSSquared -p 5 -ds7d1="$work/stock.po"
```

After building the driver, use CiderPress II's NAPS filename suffix to set
type $BB and auxiliary type $0120 (active GS/OS device driver, maximum 32
devices, pp. 174–175). Check that the catalog shows DVR $0120 before boot.

```sh
cp "$work/base.po" "$work/native.po"
cp assets/vdisk/BAZFAST.DRIVER "$work/BAZFAST.DRIVER#bb0120" &&
  (cd "$work" && "$cp2" add native.po:System:Drivers 'BAZFAST.DRIVER#bb0120') &&
  "$cp2" catalog "$work/native.po" | grep -i 'System:Drivers:BAZFAST.DRIVER'
./build/GSSquared -p 5 -ds7d1="$work/native.po"
```

Boot one image at a time. Both volumes are named Live.Install. Launch
`Live.Install:BD:BenchmarkeD` in Finder. Compare option 3 (64 KiB buffer) with
option 4 (one block at a time), then options 2 and 1 (file read and write).
Keep the clock mode and cache settings the same. Verify v3 commands actually
reach the card on the native run, since fallback also boots successfully.

For direct launch on a disposable copy, move `System:Start` to
`Original.Start` with cp2 and copy BenchmarkeD into `System:Start` with
`File512K` alongside. Preserve both forks. Use the same layout for both runs.
BenchmarkeD 1.1 times in whole seconds and its display drops leading digits
at high rates. Time complete tests externally for fast reads.

### Stock 6.0.4 verification

On a copy of Live Install, the bundled Installer wrote a byte-identical
`System:Drivers:BAZFAST.DRIVER` with type DVR and auxiliary type $0120.
After reboot on ROM 01 at 2.8 MHz, BAZFAST01 was device 1. A breakpoint on
writes to $C0F6 during BenchmarkeD option 3 confirmed a 65,536-byte request
for block $0780, with buffer $0D:0000. Three full-volume runs (65,532 blocks)
took about 0.88 s each, measured from menu selection to completion prompt.
On matched copies with BenchmarkeD as System:Start, the 512 KiB file read
took 4.42 s with generated SmartPort and 0.43 s with the native driver.
These times include UI and debug polling overhead.

### Earlier development build comparison

Using the System 6.0.5b1 Live Install build, ROM 01 at 2.8 MHz and
BenchmarkeD 1.1 as System:Start, the 512 KiB file read took about 4.4 s
with the generated driver and 0.43 s with the native driver. These are
wall times from menu selection to the completion prompt, including polling.
The native 64 KiB block test covered the 65,535-block volume in about 0.9 s
on each of three runs. The generated driver reported a read failure on
that test. A build with the older 3.0 card and the native driver installed
fell back to generated SmartPort and read the file in about 4.4 s.
The Installer on this development image entered the monitor with BRK 02
even with the original drivers disk and pre-change card. Use stock 6.0.4
for the interactive installation check.

### Checks

Run `python3 clients/python/examples/test_bazfast.py ./build/GSSquared`
to exercise a temporary image with real 65816 byte and word stores. For
live debugging, use MEM_MAIN_RAW for RAM scans. MEM_MAIN reads mapped
addresses and can operate I/O switches.

1. Trace eight word stores through the CPU and compare with sixteen byte
   stores to offset 1. Verify the last high byte goes to 7 and host offset 8
   stays untouched. Test packet decoding, exact bytes above, bank crossing, last valid block,
   overflow, bad counts, offline, protected images, short I/O and partition
   boundaries. Confirm v1, v2 and host registers still work.
2. Boot the stock System 6.0.4 Live Install image with and without the driver. Verify $0300 falls back to
   generated SmartPort with no writes to 6–7 and $0301 activates the driver.
   Reject an unrelated SmartPort ID even if its version is high enough.
   Check device 1, duplicate volumes, a non-default slot, 8/32 units,
   initially empty units, repeated swaps, mixed protection and group eject.
3. Compare generated and native drivers at 2.8 MHz and unlimited speed.
   Run DRead/DWrite with 512 B, 4 KiB and 64 KiB requests on a scratch image.
   Record guest cycles, elapsed time, card commands, host I/O calls and bytes.
   Count libc calls separately from OS calls. Verify readback.
4. Measure Finder copies, application launch and HFS/ProDOS file I/O separately.
   Log the distribution of requestCount and cachePriority. Raw DRead/DWrite
   bypass the GS/OS cache (p. 208), so use FST workloads to test cache effects.

## References

- Apple, [GS/OS Device Driver Reference](https://storage.googleapis.com/apple2gs-downloads/library/Apple%20IIgs%20GS_OS%20Device%20Driver%20Reference%20-%20APDA%20A0008LL_C.pdf),
  printed pp. 175–194 (header, DIB, entry), 203–208 (cache), 211–254
  (calls, especially 214–215 for startup), and chapter 11 (system services).
- Apple, [GS/OS Technical Note #7](https://apple2.gs/technotes/tn-gsos-007/),
  direct-page setup for SET_DISKSW.
- Apple2TS [PR #564 and benchmarks](https://github.com/ct6502/apple2ts/pull/564),
  [65816 driver](https://github.com/ct6502/apple2ts/blob/39486570a53dee7f15ccd1b5a6112d171865fa77/src/worker/devices/gsos/a2tsdrv.s)
  and [card implementation](https://github.com/ct6502/apple2ts/blob/39486570a53dee7f15ccd1b5a6112d171865fa77/src/worker/devices/harddrivenative.ts).
  Its fixed slot, three units and pointer registers differ from BazFast.
