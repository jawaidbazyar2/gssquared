# IRQ timing

The IRQ handler is entered, instead of the next opcode, when the **penultimate cycle** of the instruction just finished sampled both of these:

* `I` clear
* the IRQ line high

`I` and the line are latched together on that cycle. The last cycle of the instruction is sampled and does not decide the boundary. This is the T2 rule. Gating the line with the `I` flag as it stands at the boundary (T1) fails the CLI/SEI test below.

The current core implements the rule with a shift register: every cycle `incr_cycles` shifts in `(!I) & irq_asserted`, and the boundary tests bit 1 (`irq_pipe & 0x02`). That bit is the penultimate sample. The register's other bits are never read. This spec is the same rule, recorded as a cycle stamp so the per-cycle shift can go away.

Code today: `CPU6502Core::incr_cycles` and the boundary test at the top of `execute_batch_core` in `src/cpus/base_6502.cpp`.

## Sample point

A CPU cycle, in order:

1. The bus access. On I/O, the clock is committed first, so events flushed by that commit are part of this access. A line change here is visible to this cycle's sample.
2. The sample of `I` and the IRQ line.
3. The clock tick, and only when the fast-cycle counter expires. A line change here is first visible on the **next** cycle's sample.

A line change stamps `get_cycles()`. An in-core `I` write stamps `get_cycles_with_rem(fast_cycles_rem)`. Both are the last completed architectural cycle: the line's callers run only after a commit or after `cpu.add`, and `get_cycles_with_rem` adds the fast cycles the batch has not committed yet. The new level is first sampled on cycle `stamp + 1`. Reset and a debugger write of `P` are outside the batch, so they stamp `get_cycles()`.

* I/O and the commit before it run before this cycle has been counted, so `stamp + 1` is the cycle in progress.
* A tick runs from `slow_incr_cycles` after `cpu.add` of the cycle that just sampled the old level, so `stamp + 1` is the next cycle.

`set_irq_level` uses `get_cycles()`, not the batch's uncommitted fast-cycle remainder. Callers run only after a commit or after `cpu.add`. The external caller does not have the core's local remainder.

## State

| Field | Meaning |
|---|---|
| `irq_level` | IRQ line after the last edge. |
| `irq_change_cycle` | `get_cycles()` at the last edge that a sample can observe. |
| `irq_change_cycle_prev` | Stamp to restore if a second edge in the same flush cancels the first. The boundary test does not read it. |
| `i_change_cycle` | Architectural cycle of the last `I`-bit edge. In the core that is `get_cycles_with_rem`; reset and the debugger use `get_cycles()`. |

Both stamps start at 0. `irq_level` starts clear. Reset sets `I` and writes `i_change_cycle`.

## Changing the line

The interrupt-controller callback is the only writer of the CPU's IRQ input. It calls the core instead of storing the flag itself:

```cpp
void set_irq_level(bool level) {
    if (level == irq_level)
        return;
    uint64_t c = clock->get_cycles();
    if (c == irq_change_cycle) {
        // Second edge in this same flush. The sample sees the final level.
        irq_level = level;
        irq_change_cycle = irq_change_cycle_prev;
        return;
    }
    irq_change_cycle_prev = irq_change_cycle;
    irq_level = level;
    irq_change_cycle = c;
}
```

A raise and a clear inside one tick or one I/O access share one `get_cycles()` value. An even number of edges on that value leaves the previous stamp in place, because the sample never sees the intermediate level. An odd number leaves the new level stamped at `c`.

## Changing `I`

Every edge of the `I` bit stores one stamp, immediately after the write and before any later `incr_cycles`. `CLI`, `SEI`, `PLP`, `RTI`, `REP`, `SEP`, `BRK`, `COP`, and the hardware IRQ sequence use `get_cycles_with_rem(fast_cycles_rem)`, because inside a fast batch `get_cycles()` lags the architectural count by the uncommitted cycles. A store that leaves `I` unchanged does not move the stamp. Reset and a debugger write of `P` use `get_cycles()`. The position of the write relative to `incr_cycles` is already the position relative to the sample, and the boundary math below turns that into the delay.

## Boundary test

Once per instruction, after its last cycle, before the opcode fetch. `end` is `get_cycles_with_rem(fast_cycles_rem)`, the last completed CPU cycle. The penultimate sample is cycle `end - 1`.

```cpp
bool irq_pen = (irq_change_cycle < end - 1) ? irq_level : !irq_level;
bool i_pen   = (i_change_cycle   < end - 1) ? I         : !I;
if (!i_pen && irq_pen)
    enter the IRQ sequence;
```

`stamp < end - 1` is `stamp + 1 <= end - 1`: the new level was already visible on the penultimate sample. Otherwise the penultimate still had the previous level, which for a boolean is the opposite of the level now.

`incr_cycles` does not read the line or `I`. While both stamps are older than `end - 1`, the test is the current level: `!I && irq_level`.

### Active flag

`irq_active` means a stamp might still disagree with the live level at the penultimate cycle. The compare above runs only while it is set. A real edge of the line or of `I` sets it. A store that leaves the level unchanged does not. Once both stamps are older than `end - 1`, the flag clears, and the next boundaries use the live levels until another edge. The clear happens before the IRQ sequence, so the `I` write inside that sequence sets the flag again for the following instruction.

### Worked cycles

CLI on cycles 10–11, line already high, `I` cleared after cycle 11's sample. `i_change_cycle = 11`, `end = 11`. `11 < 10` is false, so the penultimate `I` is the old value, set. SEI runs.

SEI on cycles 12–13, `I` set after cycle 13. `i_change_cycle = 13`, `end = 13`. The penultimate `I` is the old value, clear. The line's stamp is still before cycle 12. The handler is entered.

RTI on cycles 20–25. `P` is pulled on cycle 23 and `I` is written after that sample, restored clear. `i_change_cycle = 23`, `end = 25`. `23 < 24`, so the penultimate (cycle 24, the low PC pull) sees `I` clear. The handler is entered immediately.

## What each instruction does

The line is held high. "This boundary" means the handler runs instead of the next opcode. "Next instruction" means that opcode runs, and the handler is entered after it if the line is still high and `I` is still clear.

| Instruction | When `I` is written | Penultimate sees | Handler |
|---|---|---|---|
| `CLI` | After cycle 2, the last sample | Old `I` (set) | After the next instruction |
| `SEI`, `I` was clear | After cycle 2 | Old `I` (clear) | This boundary. `SEI` does not suppress it. Pushed `P` has `I` set. |
| `CLI` then `SEI` | Each write is after that instruction's last sample | CLI masked, SEI clear | `SEI` runs, then the handler once. Real IIgs (1 MHz) and IIe + Mockingboard report `0001`. |
| `PLP` | After the pull, which is the last cycle | Old `I` | After the next instruction. Same delay as `CLI`. |
| `REP` / `SEP` | After the immediate (cycle 2), before the phantom (cycle 3) | Cycle 2, old `I` | Clearing `I` delays one instruction. Setting `I` with the line already pending is the `SEI` case. |
| `RTI`, restored `I` clear | After the `P` pull, before the PC pulls | New `I` | This boundary. Native 65816 pulls `PB` after `PC`; the penultimate is later and still after the `P` pull. |
| `RTI`, restored `I` set | Same | New `I` (set) | Not entered. The next opcode runs. |
| `BRK` / `COP` / hardware IRQ | After the status push, before the vector pulls | `I` set | The entry sequence does not re-enter. |

A line edge follows the same compare:

| Edge | First sample that sees it | This boundary |
|---|---|---|
| During the penultimate cycle's bus access | The penultimate cycle | Handler, if `I` is clear on that sample |
| During the last cycle's bus access | The last cycle | Next opcode. The following instruction's penultimate can take it. |
| Tick after the penultimate sample | The last cycle | Same as a rise on the last cycle. |
| Tick after the last sample | The next instruction's first cycle | Next opcode. |

## WAI and RDY

`WAI` and `RDY` use the live line, after the boundary test.

* If the line is already high, `WAI` does not wait.
* If the line rises while `RDY` is waiting, `RDY` clears and the next opcode runs.
* That opcode is a normal instruction. Its own penultimate sample decides whether the handler runs after it.

Reset is handled above the IRQ test and does not use this compare. It sets `I` and stamps `i_change_cycle`.

## Limit of one stamp

The compare is exact when the sampled level changes at most once after the penultimate cycle. A level that stays high (VBL, a 6522 held until the handler clears it) and every `I` write in the table above are in that set.

It mis-answers when the sampled level changes on the last cycle and again on the tick after that sample: a one-cycle pulse placed on the final cycle. `!level` is then the intermediate value, not the penultimate value. The CLI/SEI, RTI, VBL, and Mockingboard tests do not do that.

## Tests

Re-run these when the boundary compare changes. A failure here means the penultimate sample moved. Other failures in the same programs come from the interrupt source (6522 count, VBL edge, PAL scanline) and are not this rule.

### mb-audit

[tomcw/mb-audit](https://github.com/tomcw/mb-audit). Apple IIe with a Mockingboard. The suite is the 6522 and AY audit. The CPU rule shows up in card detection, where a timer is armed so it reaches zero on a known cycle of the instruction stream:

```
lda #2          ; T1C = $0004
ldx #1          ;       $0002
cli             ;       $0000
sta zpTmp2      ;       $FFFF, then the IRQ
stx zpTmp2
```

A real 6522 interrupts on the second cycle of that countdown, which is during `STA`. The handler must run after `STA` and before `STX`. Taking it after `STX` is what the audit calls a MegaAudio (FPGA) card: the IRQ landed one instruction late. The current suite pass on IIe is the regression for that cycle. See `Docs/Tests.md` and `src/devices/mockingboard/MB.md`.

### Arekkusu IRQ

[mamedev/mame#14749](https://github.com/mamedev/mame/pull/14749). Apple IIgs. Covers SCB, VBL, quarter-second, and one-second interrupt sources, and the CPU's response at `CLI`, `SEI`, `PLP`, and `RTI`.

The CPU cases that locked this spec:

* `SCB A@EE`. `RTI` was still using the old `I` on its penultimate pull, so a level that was still high re-entered immediately. `P` has to be visible before that pull. `CLI` and `PLP` still delay one instruction, because their write of `I` is after the sample that counts. A single delayed-`I` flag on all three instructions fails this test.

SCB and VBL also fail if the source re-asserts on enable. That is edge vs level in the Mega II / VGC, not the sample point. Quarter-second and one-second still fail where the test expects PAL scanline timing (`Docs/Tests.md`). Those are not a pipeline regression.

### 6502 IRQ

[Test_6502IRQ](https://github.com/jawaidbazyar2/apple2validation/blob/main/Test_6502IRQ/Test_6502IRQ.md), in `apple2validation`. Two binaries, same check.

* `mbtest` — IIe + Mockingboard. `SEI`, arm T1 at 0, `CLI`, `SEI`.
* `gstest` — IIgs. `SEI`, enable VBL, spin until the flag sets, `CLI`, `SEI`.

The handler counts and prints the count in hex. Hardware prints a single `0001`.

| Print | What the sample did |
|---|---|
| `0001` | `SEI` ran. The handler was entered after `SEI`, once. `RTI` restored `I` set, so it did not re-enter. |
| `0001`–`0100` | The handler was entered between `CLI` and `SEI`. `RTI` restored `I` clear and the line was still high, so it looped. |
| nothing | The handler never ran. |

Boot `mbtest.po`, Ctrl-Reset, `BLOAD MBTEST` or `BLOAD GSTEST`, `CALL -151`, `800G`. Source and the disk image live next to the writeup (`mbtest.a65`, `gstest.a65`).

## Diagram

The cases above, with the deciding cycle marked, are drawn in the IRQ timing canvas `irq-timing.canvas.tsx`.
