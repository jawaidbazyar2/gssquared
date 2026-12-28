# Arekkusu FloatBus 260630

[Author's notes](Read_me.txt) · [Applesoft driver](src/FLOATBUS.txt) ·
[Startup](src/STARTUP.txt) · [Assembly](src/FLOATBUS.S)

Arekkusu permits distributing the intact 140 KiB release image.
[FloatBus_260630.po](disks/FloatBus_260630.po) was extracted directly
from FloatBus_260630.zip. Its SHA-256 is
`29714700008ce08fbbc1e160c6e00b1b830570faf69ef566c0c2aca96a10764c`.
Use a fresh writable copy per attempt. The program creates directories
and saves compressed snapshots. Older 260213 work disks already contain
machine-specific output.

CiderPress II exported the two Applesoft listings with the bas converter.
Trailing whitespace was stripped. DASM assembled the author's FLOATBUS.S
with `-f3` to the exact FLOATBUS.B on this disk, SHA-256
`8e358e793cac15122d1a7a1119578e712f4aba64e0b4b06dcc3a9afcd7582c56`.

## Running the tests

```sh
python3 tests/run.py --tag floatbus
python3 tests/run.py floatbus-iiplus
python3 tests/run.py floatbus-iie
python3 tests/run.py floatbus --platform 5
python3 tests/run.py floatbus --platform 6
```

Set `GS2_FLOATBUS_VISIBLE=1` to watch the run in an emulator window.
The default is offscreen software rendering.

On the II Plus and Enhanced IIe the collector waits for the machine name
on the STARTUP screen before arming the breakpoint. It watches the assembly dispatcher at
$0C03. It checks the guest's mode and operation before interpreting its
results. At the first unpack, $0302 still holds the sanity result.
$FF means success. On failure, the probe address comes from the release's
assembly table, which differs from the older labels in Applesoft.

Before each PACK, $0302 is the guest's first failed spot index or zero
for success. On failure $0303 records the byte the guest actually read.
The runner scores one check per mode because the guest stops testing
the mode at the first mismatch. The final BASIC prompt and summary must
agree with the observed mode results. Sanity is a separate check.
The II Plus and IIe Enhanced each have ten checks. Each IIgs ROM has twelve.

The IIgs driver temporarily switches refresh rate for HGR.MIX, GR2
and SHR.DP. The runner preserves the terminal screenshot, text and
dispatch arguments. The guest writes compressed snapshots only to the
disposable disk. They are not part of the results archive.
