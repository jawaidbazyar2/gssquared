# Ian Brumby’s IWMTest v1.0

[Failure punch list](PunchList.md) · [Per-test history](Report.md) · [CSV](results.csv) · [Baseline screen](history/20261217-01/complete.txt)

The 2026-12-17 baseline used the existing GSSquared executable on macOS, platform 5, Apple IIgs ROM 01. The build record identifies the checkout and hashes the executable separately. No controller changes were made. The 140 KB ProDOS disk supplies both IWMTEST.SYSTEM and IWMTEST.ASM.

## How to read the capture

IWMTEST.ASM defines TestResults as 20 groups of nine bytes. In this build it occupies $337B–$342E. The two description pointer tables follow the array, then ValidTbl, ExpectedLowTbl and ExpectedHighTbl at $3597, $364B and $36FF. The capture checks the tables against the loaded system file. The 540 bytes in tables.bin contain the last three tables in that order.

DrawTestResult (line 1507) skips invalid slots and accepts both bounds. The report follows those tables even when assembly comments differ. For example, Status 04 accepts $01–$04. The 67 descriptions in checks.txt follow the active description pointers in table order. Text captures strip the Apple high bit. A tick appears as D or inverse E and a failure as X or inverse control-X.

## Repeat from the repository root

Use a fresh working directory for each run. Only working copies are mounted. The protected copy has the WOZ INFO protection flag, a recalculated CRC and read-only file permissions. The writable replacement and the second drive each start from the same blank.

```sh
work=$(mktemp -d)
out=Docs/IWMTest/history/$(date +%Y%m%d-%H%M%S)
mkdir -p "$out"
cp ~/src/AppleIIDisks/Tests/iwmtest.po "$work/"
cp testdev/iwmtest/fixed1.woz "$work/"
cp "$work/fixed1.woz" "$work/writable.woz"
(cd "$work" && ~/src/cp2_1.0.5_osx-x64_sc/cp2 extract iwmtest.po IWMTEST.SYSTEM IWMTEST.ASM)
python3 - "$work" <<'PY'
from pathlib import Path
import sys, zlib
work = Path(sys.argv[1])
data = bytearray((work / 'fixed1.woz').read_bytes())
assert data[:4] == b'WOZ2' and data[12:16] == b'INFO'
data[22] = 1
data[8:12] = zlib.crc32(data[12:]).to_bytes(4, 'little')
disk = work / 'protected.woz'
disk.write_bytes(data)
disk.chmod(0o444)
PY
git rev-parse HEAD > "$out/build.txt"
shasum -a 256 build/GSSquared "$work"/IWMTEST.* "$work"/*.po "$work"/*.woz >> "$out/build.txt"
sock=/tmp/gs2-iwm-$$.sock
./build/GSSquared --no-quit-confirm --debug "$sock" -s -p 5 \
  -ds6d1="$work/iwmtest.po" -ds5d1="$work/protected.woz" -ds5d2="$work/fixed1.woz" &
pid=$!
while [ ! -S "$sock" ] && kill -0 "$pid" 2>/dev/null; do sleep .1; done
PYTHONPATH=clients/python/src python3 Docs/IWMTest/capture.py "$sock" "$work" "$out" && wait "$pid"
python3 Docs/IWMTest/report.py
```

The capture answers the two key prompts and swaps slot 5 unit 0 at the eject and insert prompts. Leave drive 2 mounted throughout. The report collects dated runs in chronological order. Use a separate history if the test version or layout changes.
