# Arekkusu MemState 260731

Eight automated programs share the original 140 KB ProDOS
release. See the [upstream discussion](https://github.com/mamedev/mame/pull/15803).
Arekkusu permits redistribution provided the original 140 KB ProDOS
[image](disks/MemState_260731.po) stays intact. Keep the image byte for
byte as released. The [assembly sources](src/) and [author’s notes](Read_me.txt)
accompany it. All eight assembly files reproduce their matching disk binaries byte for byte.

No assembler is needed to run the test. From the repository root with a desktop build
and a graphical session, run any of the following.

```sh
python3 tests/run.py memstate
python3 tests/run.py arekkusu --platform 5
python3 tests/run.py mustbe0 shadow bankmap
python3 tests/run.py --tag informational
python3 -m unittest discover -s tests/accuracy/arekkusu
python3 tests/run.py --tag banking --failures-only
python3 -m unittest discover -s tests/accuracy/arekkusu/memstate
```

Each run boots a private read-only copy in slot 6 drive 1 with the built-in
slot configuration. The runner checks the debug platform and guest ID,
selects the requested program, then waits for the BASIC prompt and verifies
the loaded program, screen and result bytes. The
watchdog covers boot and execution. A missing disk yields SKIP and a wrong
digest yields ERROR. Both make the run incomplete.

## IIgs programs

The three IIgs-only packages support ROM 01 and ROM 03. Each boots ProDOS
from scratch. A contradiction between guest verdict and memory readback
marks the attempt incomplete. Each run archives a final screenshot.

| Program | Checks per machine | Evidence |
| --- | --- | --- |
| [A · MUSTBE0](src/MUSTBE0.txt) | 12 register checks | Compare the displayed verdict for each address with the floating bus flags and error masks at $0310 and $0320. |
| [B · SHADOW](src/SHADOW.txt) | 4 groups | Decode the two shadow matrices, bank selection, linearization and I/O mapping at $7000–$7523. Record failing offsets within each group. |
| [C · BANKMAP](src/BANKMAP.txt) | 1 bank map | Compare $2000 against the guest predictions at $2200, including the E1 dispatch check and ROM disk exception. Noise at $2100 is diagnostic. |

## Informational programs

Each runs on the IIe Enhanced and both IIgs profiles. Select one by its
lowercase name or run all twelve profiles with `--tag informational`.
The `arekkusu` suite runs both scored and informational programs.

| Menu | Program | Evidence |
| --- | --- | --- |
| 1 | [SWITCHES](src/SWITCHES.txt) | Two reads across $C000–$C08F with different display patterns |
| 3 | [CLRROM](src/CLRROM.txt) | Expansion ROM disable addresses and floating bus behavior |
| 4 | [SLOTROM](src/SLOTROM.txt) | Slot firmware before and after expansion ROM disable |
| 5 | [INTC8ROM](src/INTC8ROM.txt) | Firmware selection when two slots are accessed in succession |

The collector verifies the program signature, table layout and return to
BASIC. The observed values depend on installed cards, timing and bus
behavior. A completed capture leaves pass and failure counts unchanged.
Inspect the screenshot in the dashboard or read the `text-screen` event in
the run JSON. Its `raw` field stores row-major bytes as hexadecimal, including
inverse and flash attributes. The text preview is approximate.

The author describes configuration-dependent results in [Read_me.txt](Read_me.txt).

## Menu item 2 · MEMSTATE

| Profile | Default RAM | Matrix at $7000 | LC read-only / read-write bytes |
| --- | --- | --- | --- |
| 3, IIe Enhanced | 128 KiB | 22 × 32 bytes | $72C0 03 0F |
| 5, IIgs ROM 01 | 8 MiB fast | Two passes, then four IRQ words | $7588 03 0F 03 07 |
| 6, IIgs ROM 03 | 8 MiB fast | Two passes, then four IRQ words | $7588 03 0F 03 07 |

The guest verdict includes the two language card checks. They are also
reported separately to localize failures. For both IIgs profiles, normal
$C078 should match $FF/C078. With ROMBANK toggled, ROM 01 should read
$FF/8078 and ROM 03 should still read $FF/C078. A PASS that contradicts
these readbacks is a collection error. The collector leaves floating-bus
interpretation to the guest.

## Verifying the release

The bundled [MEMSTATE.S](src/MEMSTATE.S) has SHA-256
`ee7669be0a3855be46613dcfd21d133aef59a581f0a29ecc519338e8c78e910b`.
From `src/`, use CiderPress II to export readable Applesoft
listings and extract the machine code. The BASIC listings are converted
from tokenized ProDOS files. The assembly needs no conversion.

```sh
disk=../disks/MemState_260731.po
out=$(mktemp -d)
disk="$PWD/$disk"
src="$PWD"
(
  set -e
  cd "$out"
  cp2 export "$disk" bas STARTUP
  for name in MEMSTATE MUSTBE0 SHADOW BANKMAP CLRROM SLOTROM INTC8ROM SWITCHES
  do
    cp2 export "$disk" bas "$name"
    cp2 extract "$disk" "$name.B"
    dasm "$src/$name.S" -f3 -o"$name.bin"
    cmp "$name.B" "$name.bin"
  done
)
```

Verified with CiderPress II 1.0.5 and [DASM](https://github.com/dasm-assembler/dasm/commit/e629d260b92dd8d2b5c2ff11cbbc6265ebb46946).
For MEMSTATE the 2,009 bytes at $6000 matched exactly, SHA-256
`cc99ae216b62da53284104160dfcf64bb3bc95f65df20de05e7cb91d9261c123`.
The program modifies its code during execution, so the live check uses the
first 128 bytes together with the full disk digest.
