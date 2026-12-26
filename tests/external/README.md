# CPU reference binaries

The native harnesses load these four assembled files directly. Neither test
suite needs a submodule, assembler or sibling checkout to run. Verify the
import from this directory with `shasum -a 256 -c SHA256SUMS`. Keep the
binaries, corresponding source, licenses and harness expectations together
when updating. These are locally adapted builds, so upstream release files
may behave differently.

## 6502 and 65C02

The [klaus](klaus/) snapshot comes from the local `bin_2025` set dated
2025-07-03. The checkout was based on [Klaus Dormann's functional tests](https://github.com/Klaus2m5/6502_65C02_functional_tests/tree/7954e2dbb49c469ea286070bf46cdd71aeb29e4b).
The local set was outside upstream Git history. See the [license](klaus/license.txt)
and source headers. Bruce Clark's decimal test identifies its code as public domain.

All three start at $0400. The two full images add padding from address zero.
The decimal program was relocated to $0400 and given a terminal loop.

| Binary | Load address | Success condition |
| --- | --- | --- |
| `6502_functional_test.bin` | $0000 | Loop at $3469 |
| `65C02_extended_opcodes_test.bin` | $0000 | Loop at $23BC |
| `6502_decimal_test.bin` | $0400 | Loop at $044B with ERROR ($000B) zero |

The extended suite sets `rkwl_wdc_op = 0` and expects the Rockwell/WDC
extensions to act as NOPs. The decimal suite includes invalid BCD inputs and
checks accumulator and carry. Its success and failure paths share DONE.

For source investigation see [functional](klaus/6502_functional_test.a65),
[extended](klaus/65C02_extended_opcodes_test.a65c) and
[decimal](klaus/6502_decimal_test.a65). The original build used AS65 1.42
in binary output mode. Its local Makefile used `-l -m -w` for functional
and `-x2 -x -l -m -w` for extended. Retain the imported binaries as the
reference until any replacement build has been checked against them.

## 65816

The [snes-tests](snes-tests/) snapshot is based on
[gilyon's cputest](https://github.com/gilyon/snes-tests/tree/5ecdf555da920f0bd7b157542141965a8120186d/cputest)
with the [MIT license](snes-tests/LICENSE). In the local 2025-10-09
[main.asm](snes-tests/main.asm), `wait_for_vblank` returns immediately and
`wait_for_key` loops on failure. The harness loads eight 32 KiB LoROM banks
and recognizes the success loop at $00:81A2. The separate performance test
uses its own [stripped payload](../performance/cpuperftest/payload/).

To reproduce the imported ROM in a temporary copy of `snes-tests/`, use
Python 3 and cc65 tools. The second generator invocation reproduces the
original shared continuation table. The assembled instructions still come
from `tests-full.inc`. Only the unreachable continue-after-failure path
uses the table.

```sh
python3 make_cpu_tests.py
python3 make_cpu_tests.py --basic
ca65 main.asm -o cpu.o
ld65 -C lorom.cfg cpu.o -o rebuilt.sfc
cmp cputest-full.sfc rebuilt.sfc
```
