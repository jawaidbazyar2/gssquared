Here is a comparison strictly focused on the **65816 CPU simulation core** — KEGS (`engine.h`, `engine_c.c`, `defs_instr.h`, `instable.h`, `sim65816.c`) vs. GSSquared (`src/cpus/base_6502.cpp`, `src/cpus/cpu_65816.cpp`, `src/cpus/cpu_traits.hpp`, `src/cpu.hpp`) — ordered roughly by performance impact.

---

### 1. Tight Batch Inner Loop vs. Per-Instruction Double Virtual Dispatch

* **KEGS** runs a tight `while (dfcyc <= g_dcycles_end)` loop inside `enter_engine_acc8` / `enter_engine_acc16` (`engine.h:51-68`), executing hundreds or thousands of 65816 instructions before ever returning. Mode dispatch (`enter_engine`, `engine_c.c:934-961`) only happens on loop entry or when an instruction actually flips the `M` flag (`UPDATE_PSR` triggers `FINISH(RET_PSR, 0)` at `engine_c.c:109-111`).
* **GSSquared** executes **one instruction per call**, paying **two virtual calls** on every instruction (`cpu->cpun->execute_next(cpu)` → `CPU65816::execute_next` → `current_core->execute_next(cpu)`), plus an unconditional `update_current_core_if_needed(cpu)` check of `E`, `_M`, and `_X` before every instruction:

```70:74:src/cpus/cpu_65816.cpp
    int execute_next(cpu_state* cpu) override {
        // Check for mode changes (REP/SEP instructions, CLC/XCE)
        update_current_core_if_needed(cpu); // these should be done inside the cores in REP/SEP/XCE somehow rather than impact every instruction.
        return current_core->execute_next(cpu);
    }
```

---

### 2. Host Register Residency vs. Memory-Resident `cpu_state *` + Aliasing

* **KEGS** snapshots all architectural state (`kpc`, `acc`, `xreg`, `yreg`, `stack`, `dbank`, `direct`, `psr`, `zero`, `neg7`, `dfcyc`) into local scalar variables at the top of `enter_engine_*` (`engine.h:33-47`) and writes them back once on loop exit (`engine.h:70-84`). The host compiler keeps these in CPU registers across instructions.
* **GSSquared** reads and writes `cpu->pc`, `cpu->a`, `cpu->x`, `cpu->y`, `cpu->sp`, `cpu->p`, etc. directly through `cpu_state *cpu` (`src/cpu.hpp:59-190`). Because every bus cycle invokes virtual functions (`cpu->mmu->read`/`write` and `this->clock->incr_cycles()`), the compiler must assume `cpu` may alias and repeatedly spill/reload `cpu_state` fields to memory within a single instruction.

---

### 3. Single Fast-Path Opcode+Operand Fetch vs. Byte-by-Byte Virtual `fetch_pc()`

* **KEGS** (`FETCH_OPCODE`, `engine_c.c:845-874`) does **one** flat lookup into `page_info_rd_wr[kpc >> 8]` to get a raw `byte *ptr`, reads `opcode = *ptr`, and sets `arg_ptr = ptr`. For the ~99% non-I/O, non-page-tail case (`(addr & 0xff) <= 0xfc`), `GET_1BYTE_ARG` / `GET_2BYTE_ARG` / `GET_3BYTE_ARG` (`engine_c.c:81-83`) read operands directly from `arg_ptr[1..3]` with zero extra lookups or calls, and `kpc` is updated once (`INC_KPC_2/3/4`).
* **GSSquared** fetches every byte individually through `fetch_pc`:

```399:404:src/cpus/base_6502.cpp
inline uint8_t fetch_pc(cpu_state *cpu) {
    uint8_t b = cpu->mmu->read(_PC(cpu));
    incr_cycles(cpu);
    cpu->pc++;
    return b;
}
```

A 4-byte instruction (e.g. `LDA long`) performs **4 virtual `mmu->read()` calls, 4 virtual `incr_cycles()` calls, and 4 `cpu->pc++` memory RMWs** just to fetch the opcode and operand bytes.

---

### 4. Batched 16/24-bit Data Accesses vs. Byte-by-Byte `bus_read`/`bus_write`

* **KEGS** has native `GET_MEMORY16`, `SET_MEMORY16`, `GET_MEMORY24`, `SET_MEMORY24`, `PUSH16`, `PULL16`, `PUSH24`, and `PULL24` fast paths (`engine_c.c:133-163, 197-329`). When not hitting I/O or a page boundary, a 16-bit or 24-bit transfer does **one** page lookup, reads/writes `ptr[0..2]` directly, and adds 2 or 3 cycles in one operation (`CYCLES_PLUS_2` / `CYCLES_PLUS_3`).
* **GSSquared** performs every 16-bit or 24-bit data/stack/pointer access one byte at a time via `bus_read` / `bus_write` (`src/cpus/base_6502.cpp:122-130, 410-447`), multiplying virtual `mmu` and `clock` calls by 2×–3× in 16-bit native mode.

---

### 5. Per-Cycle Virtual `incr_cycles()` + `irq_pipe` vs. Scalar Cycle Counter

* **KEGS** accounts for cycles with a single register addition (`dfcyc += dplus_1`, `engine_c.c:69-75`). It does **not** shift an IRQ pipeline every cycle; external IRQ assertion terminates the inner loop via `g_dcycles_end = 0` (`engine_recalc_events`), and clearing `I` checks `g_irq_pending` inside `UPDATE_PSR`.
* **GSSquared** runs `incr_cycles(cpu)` on **every single bus cycle** (opcode, operand bytes, data bytes, phantom cycles, internal cycles):

```66:75:src/cpus/base_6502.cpp
    inline void incr_cycles(cpu_state *cpu) { 
        // this has the loss down to 13emhz.
        cpu->irq_pipe = (cpu->irq_pipe << 1) | ((!cpu->I & cpu->irq_asserted)); // T2: Test IRQ and I penultimate
        ...
        this->clock->incr_cycles(); 
    }
```

Every bus cycle pays a memory RMW on `cpu->irq_pipe` (reading bitfield `cpu->I` and `cpu->irq_asserted`) plus a virtual call into `NClock::slow_incr_cycles()`.

---

### 6. Lazy N/Z Flags in Registers vs. Eager Bitfield Packing in Memory

* **KEGS** holds `zero` and `neg7` in separate register variables (`engine.h:42-43`). Updating N and Z after ALU/load/inc/dec ops is just 1–2 register moves/shifts with no comparisons or bitfield masking (`defs_instr.h:338-344`):
  ```c
  #define SET_NEG_ZERO16(val)  zero = val; neg7 = (val) >> 8;
  #define SET_NEG_ZERO8(val)   zero = val; neg7 = val;
  ```
  Branches test `zero` / `neg7 & 0x80` directly, and `psr` is only materialized when needed (`PHP`, `BRK`, `COP`, `IRQ`, loop exit).
* **GSSquared** stores processor flags as 1-bit C++ bitfields inside a union (`src/cpu.hpp:167-188`) and eagerly computes and packs `Z` and `N` into `cpu->p` in memory on every flag-setting instruction (`src/cpus/base_6502.cpp:1280-1287`).

---

### 7. Zero-Cost Disabled Tracing vs. `TraceEnabled` Always Compiled Into the 65816 Cores

* **KEGS** compiles `engine.h` twice with `LOG_PC_MACRO` / `LOG_DATA_MACRO` defined as **empty** (`enter_engine_acc8`, `enter_engine_acc16`) and twice with logging enabled (`_log` variants, `engine_c.c:877-931`), so normal execution has zero trace code or branches.
* **GSSquared** has a `TraceTraits` template parameter, **but `CPU65816` instantiates all 5 cores with the default `TraceEnabled`** (`src/cpus/cpu_65816.cpp:61-65`, `src/cpus/base_6502.cpp:60`). As a result, even when `cpu->trace == false`, every instruction executes:
  * Unconditional writes to `cpu->trace_entry` (`tb->flags = 0`, `tb->opcode = opcode`, plus `operand`, `eaddr`, `data`, `f_write`, `f_op_sz`, `f_data_sz` inside every addressing-mode helper), and
  * Two `if (cpu->trace)` branches per instruction (`src/cpus/base_6502.cpp:2164, 4696`).

---

### 8. Per-Instruction Control-State Polling vs. Event-Driven Loop Exit

* **GSSquared** tests 5 separate `cpu_state` flags in memory at the start of every single instruction before fetching the opcode (`src/cpus/base_6502.cpp:2151-2250`): `clock_stopped`, `reset_asserted`, `_reset_pending`, `irq_pipe & 0x02`, and `rdy`.
* **KEGS** checks **none** of these inside the instruction loop; `WAI`, `STP`, breakpoints, halts, and IRQs break out of `while (dfcyc <= g_dcycles_end)` via `FINISH(...)` or `g_dcycles_end = 0`, leaving a single comparison per instruction.

---

### 9. Bus-Accurate Phantom Cycles vs. Cycle-Only Accounting

* **GSSquared** executes actual `phantom_read` / `phantom_write` bus calls (each doing a virtual `mmu->read`/`write` + `incr_cycles`) and `phantom_read_ign` (virtual `incr_cycles`) on indexed page crossings, writes, RMW modify cycles, stack ops, etc. (`src/cpus/base_6502.cpp:144-170, 563-574, 657-699`).
* **KEGS** only emits a real dummy memory access where hardware side-effects require it (e.g., 8-bit index page cross/write, RMW modify cycle) and otherwise just executes `CYCLES_PLUS_1` (`defs_instr.h:174-178, 281-285`).

---

### 10. Code Specialization vs. I-Cache Footprint (Tradeoff)

* **GSSquared** specializes on all 5 `(E, M, X)` combinations (`E_8_8`, `N_8_8`, `N_8_16`, `N_16_8`, `N_16_16` in `src/cpus/cpu_65816.cpp:61-65`), eliminating runtime branches on `E` and `X` inside instructions.
* **KEGS** only specializes on `M` (`acc8` / `acc16`) and tests `psr & 0x10` (`X`) and `psr & 0x100` (`E`) at runtime.
* In isolation, GSSquared's 5-core specialization saves branches on index-register ops, **but** instantiating the ~2,500-line `execute_next` switch 5 times (with `TraceEnabled` stores baked in) creates a ~2.5× larger instruction footprint. In IIgs code that frequently toggles `M`/`X` via `SEP`/`REP`, bouncing across 5 large switch tables adds I-cache and BTB pressure on top of the dispatch overhead above.

---

### Summary Table

| Area | KEGS (`engine_c.c` / `engine.h`) | GSSquared (`base_6502.cpp` / `cpu_65816.cpp`) |
|---|---|---|
| Execution loop | Batch `while (dfcyc <= g_dcycles_end)` | 1 insn/call, 2 virtual calls + mode check every insn |
| CPU registers | Local scalars (host registers) | `cpu_state *` in memory, spilled across virtual calls |
| Instruction fetch | 1 page lookup → `arg_ptr[0..3]` | 1–4 virtual `mmu->read()` + `incr_cycles()` calls |
| 16/24-bit mem ops | Single lookup + 2/3-byte direct R/W | 2–3 separate virtual `bus_read`/`bus_write` calls |
| Cycle & IRQ step | `dfcyc += dplus_1`, async loop break | Virtual `clock->incr_cycles()` + `irq_pipe` RMW per bus cycle |
| N/Z flags | Lazy register vars (`zero`, `neg7`) | Eager 1-bit bitfield RMW in `cpu->p` |
| Trace / debug | Compiled out (`LOG_*` empty macros) | `TraceEnabled` compiled into all 5 cores unconditionally |
| Control checks | Handled outside inner loop | 5 flag checks + 2 `cpu->trace` checks every insn |
| Specialization | 2 cores (`M=0/1`), smaller I-cache | 5 cores (`E/M/X`), fewer X/E branches, larger I-cache |