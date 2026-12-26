# Native harnesses

Build the normal desktop targets and put CTest on PATH. From the checkout
root, use the [Python runner](../README.md) to record a run.

```sh
python3 tests/run.py --tag native --failures-only
python3 tests/run.py --tag cpu
python3 tests/run.py --tag mmu
python3 tests/run.py cputest
```

The 18 native packages cover all 18 [registered CTest cases](../../Specs/TestInventory.md)
and additional checks. Ten packages use the original CTest commands and
working directories for 14 cases. Each named case gets a separate verdict.
The other four CTest cases run directly through `cputest` and `cpu816test`
using verified copies of the [bundled binaries](../external/README.md).
A failure marker counts even when the process exits successfully.
A missing or contradictory verdict leaves the run incomplete.

| Additional package | Scoring |
| --- | --- |
| `cycletest` | Expect zero cycle mismatches for each CPU across 189 NMOS, 189 CMOS and 224 65816 vectors. |
| `iigsmmutest` | Check 55 ROM 01 and 56 ROM 03 results plus shadow and auxiliary mapping predicates. |
| `mmutest` | Run the bounded Apple II memory verification with `--verify`. |
| `mbtest` | Score ten expected W6522 reads from vectors 6–9. Earlier vectors and N6522 traces are diagnostic. |
| `rtctest` | Verify the RTC BRAM readback. |
| [cpuperftest](../performance/cpuperftest/) | Compare the final test number and cycle count across tracing modes. Save throughput for review without imposing a speed threshold. |

The cycle harnesses print only mismatches and the final `Failed tests: N`
line by default. Add `-v` to see every instruction.

```sh
./build/cycletest 6502
./build/cycletest -v 65c02
./build/cycletest816 -v
```

The C++ tables define the timing expectations. The runner records one
mismatch count per CPU and keeps failing instruction lines in local
check details. `manifest-v1.json` preserves the original per-vector scoring
for historical replay and reviewed reports.

Interactive programs and traces without an expected result remain manual.
