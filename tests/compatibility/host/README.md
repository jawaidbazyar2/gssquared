# Host filesystem regression scenarios

On macOS run `python3 tests/compatibility/run.py p8host --list`. Select
one ID or run the suite by name. Each configuration has one aggregate
check because the [original harness](../../system/p8hosttest/README.md)
builds state across successive assertions. An assertion failure retains
its source location. A missing prerequisite or a timeout is unresolved.
Python optimizations that disable assertions are rejected.

| Selection | Workload |
| --- | --- |
| `p8-stock` | Bitsy Bye with ProDOS 2.4.3 on the enhanced IIe and both IIgs ROMs |
| `p8-writable`, `p8-conflict`, `p8-filer` | Writable MLI calls, collision with a native HOST volume, FILER RAM5 round trip |
| `p8-mli-VERSION-ro`, `p8-mli-VERSION-rw` | Enhanced IIe low-level MLI calls on 1.1.1, 1.9, 2.0.3 and 2.4.3 |
| `p8-basic-VERSION-ro`, `p8-basic-VERSION-rw` | BASIC.SYSTEM on those kernels, including 2.4.3 on ROM 01 and ROM 03 |
| `p8-safety`, `p8-quota`, `p8-basic-quota`, `p8-fault` | Permission and root changes, block accounting, and simulated short writes and flush errors |
| `p8-live-p8`, `p8-live-gsos`, `p8-live-bazfast` | Runtime permissions and slot 7 unit selection through F4 |
| `p8-transition`, `p8-transition-installed` | GS/OS → BASIC.SYSTEM → GS/OS using the original transition launcher |

Inputs are pinned in [media.json](media.json) and [transition.json](transition.json).
Set `CP2` and `MERLIN32` to absolute executable paths to override the
sibling tools. CiderPress II builds the BASIC volumes. The transition
workload assembles [transition.s](../../system/p8hosttest/transition.s)
and installs the bundled Host FST driver, FST and test launcher on a
disposable GSHD1 copy. The installed variant uses the alternate disk
that already contains the two drivers. Insert accelerates startup until
the BASIC prompt. Timed checkpoints include the launcher status bytes,
program bank and PC, screen text and PNG. The original image is never mounted.

Only the worker's temporary home is used for preferences and the share.
The existing quota and fault scenarios compile a temporary macOS library
with Clang and load it only in the test worker's child emulator.
Use a local development build. The private suite needs no installation
on the host or on any original GS/OS disk.
