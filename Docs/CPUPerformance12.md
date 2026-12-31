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

---

## Instruction & Data Contiguous Range Cache Design

Superseding the initial 1-slot 256-byte `fetch_pc` page cache (`get_fetch_page` + `read_map_epoch`), instruction fetch (`fetch_pc`) and data accesses (`bus_read` / `bus_write`) share a unified **2-slot variable-size contiguous range cache** design without giving up 8-bit bus cycle accuracy or maintaining a large flat page table.

### Constraints & Non-Goals

* **Preserve 8-bit bus cycle granularity**: Do **not** coalesce 16-bit or 24-bit memory ops into single host loads/stores. The 65816 has an 8-bit data bus; each byte transfer must execute on its own cycle with its own cycle stamp and `incr_cycles()` step.
* **No flat 64K-entry IIgs page table**: Materializing/rebuilding a 65,536-entry 256-byte table on map switches is too expensive for workloads that toggle memory soft switches frequently (8-bit code, interrupt handlers, ROM entry/exit).
* **No duplicated region logic in MMUs**: Range discovery must derive directly from each MMU's authoritative page mapping / single-page resolver so cached ranges cannot diverge from `read()` / `write()`.

### Range Representation & Hot-Path Check

Each cache slot holds a contiguous guest-to-host extent aligned to 256-byte multiples (at least 256 bytes, arbitrary length — no power-of-2 restriction):

```cpp
struct MemRange {
    uint8_t *ptr;   // host pointer corresponding to guest address `base` (const for reads)
    uint32_t base;  // guest start address (256-byte aligned)
    uint32_t len;   // byte length (multiple of 256); 0 means empty/invalid
};
```

Hit test for a single slot:

```cpp
uint32_t off = addr - slot.base;
if (__builtin_expect(off < slot.len, 1)) {
    return slot.ptr[off];
}
```

Compared to the fixed 256-byte page cache (`(addr >> 8) == page`, `ptr[addr & 0xFF]`):
* Avoids the shift and mask on the hit path (`sub` + unsigned `cmp` + indexed load/store).
* Eliminates the `$Cxxx` I/O check on hits because cached ranges never include I/O pages.
* Naturally spans whole regions — 512B ALTZP, 1K text, 8K hires, 12K ROM, 48K flat RAM (`$0000-$BFFF`), 64K banks, or multi-MB contiguous unshadowed IIgs RAM (`$02..ram_banks-1`).
* Eliminates `fetch_pc` misses on 256-byte page crossings and branches/calls within the same contiguous region.
* Absorbs moving 65816 `D` (Direct Page) and `S` (Stack) anywhere inside bank `$00`'s `$0000-$BFFF` read range without needing separate `bus_read_*` call-site variants.

### 2-Slot Fixed-Order Caches with 1-Bit MRU Replacement

Instruction fetch, data reads, and data writes each maintain their own dedicated **2-slot** cache in `ExecCtx` (kept separate so data traffic never evicts instruction ranges and vice versa):

* Instruction cache (`fetch_pc`): `icache0`, `icache1`, `icache_epoch`, `icache_mru` (1 bit: `0` or `1`)
* Data read cache (`bus_read`): `dread0`, `dread1`, `dread_epoch`, `dread_mru` (1 bit: `0` or `1`)
* Data write cache (`bus_write`): `dwrite0`, `dwrite1`, `dwrite_epoch`, `dwrite_mru` (1 bit: `0` or `1`)

Two slots eliminate ping-ponging across dual-region workloads:
* **Instruction fetch (`icache`)**: IIe RAM code (`$0000-$BFFF`) calling Monitor/Applesoft/LC routines (`$D000-$FFFF`), IIgs bank `$00` stubs calling bank `$02-$7F` code, or bank `$00` code calling LC RAM routines.
* **Data reads (`dread`)**: IIgs bank `$00` DP/Stack vs. banks `$02-$7F` heap/buffers, or IIe ZP/Stack vs. aux/ROM tables.
* **Data writes (`dwrite`)**: IIgs bank `$00` writes split around shadowed video (`$0400-$07FF` / `$2000-$5FFF`), or bank `$00` Stack/DP vs. banks `$02-$7F` buffers.

Both read caches have a third slot, `icache2` and `dread2`, checked after slot `1`. Doom on the IIgs takes turns reading bank `$00`, bank `$01` and banks `$02-$7F`. With two slots it scanned the memory map 219,000 times a second, with three about 120 times.

**Lookup & replacement rules (identical across `icache`, `dread`, and `dwrite`; check slot `0` then slot `1` in fixed order):**

1. **Epoch check** (once for both slots, gated by `FetchCacheTraits::check_epoch`):
   * If `mmu->get_read_map_epoch() == cached_epoch` (for `icache` / `dread`) or `mmu->get_write_map_epoch() == dwrite_epoch` (for `dwrite`):
     * Test `off = a - slot0.base; if (off < slot0.len)` → `mru = 0`, access `slot0.ptr[off]`.
     * Else test `off = a - slot1.base; if (off < slot1.len)` → `mru = 1`, access `slot1.ptr[off]`.
   * Testing `slot0` then `slot1` in fixed order (without dynamic `slot[mru]` indexing or struct swapping on hit) lets the compiler keep both slots as plain scalar registers and avoids copying structs on strictly alternating dual-region traffic.
2. **Miss / stale-epoch refill (cold out-of-line helper)**:
   * On stale epoch, invalidate both slots (`slot0.len = 0; slot1.len = 0; mru = 1;` so the refill lands in `slot0`) and sync `cached_epoch` to the current MMU epoch.
   * Call `mmu->get_read_range(a)` (for `icache` and `dread`) or `mmu->get_write_range(a)` (for `dwrite`).
   * If a cacheable range is returned (`r.len > 0`):
     * Evict `victim = mru ^ 1`, write `r` into `slot[victim]`, set `mru = victim`, and perform the byte access directly through `r.ptr[a - r.base]`.
   * If uncacheable (`r.len == 0`):
     * Leave valid slots and `mru` untouched (an I/O touch, ROM-space `fetch_pc` in `$F0-$FF`, or shadowed video store does not evict warm RAM ranges).
     * Fall back to `mmu->read(a)` / `mmu->write(a, data)` (using the existing `$Cxxx` fast-cycle commit / event-change path when `(a & 0xF000u) == 0xC000u`; for `fetch_pc` this also handles `fast_cycles_rem` commit/re-begin just like `fetch_pc_slow`).
3. **WDM / MMU swap invalidation**:
   * Whenever `icache` is invalidated (e.g., `WDM` handler), invalidate all slots (`icache0/1/2`, `dread0/1/2`, `dwrite0/1` → `len = 0`).

### MMU Contract & Scan-Outward Range Discovery

Replace `MMU::get_fetch_page(uint32_t)` with unified virtual range methods on `MMU`:

* `virtual MemRange get_read_range(uint32_t address)` (used by both `fetch_pc` and `bus_read`)
* `virtual MemRange get_write_range(uint32_t address)` (used by `bus_write`)

**Eligibility rules:**

* **Reads (`icache` & `dread`)**: same semantics as the prior `get_fetch_page` — every byte in the returned range has no read side effects and uses default cycle timing.
  * `MMU_II` / `MMU_IIe2`: excludes `$C000-$CFFF` (I/O and slot `$C1-$CF` C800 side effects).
  * `MMU_IIgs`: excludes `$F00000-$FFFFFF` (`CYCLE_TYPE_FAST_ROM`), banks `$E0/$E1` (Mega II `CYCLE_TYPE_SYNC`), unpopulated banks, and when IOLC is shadowed: `$C0-$CF` (I/O + `SYNC`) and `$D0-$FF` when LC read is ROM (`CYCLE_TYPE_FAST_ROM`).
* **Writes (`dwrite`)**: every byte in the returned range is one plain store to writable RAM. No `write_h`, no `shadow_h`, no IIgs video shadow copy, and no cycle-type change. See [Write Cache Requirements](#write-cache-requirements).
  * `MMU` / `MMU_II` / `MMU_IIe2`: requires `write_p[page] != nullptr && write_h[page].write == nullptr && shadow_h[page].write == nullptr` (and not `$Cxxx` on `MMU_II` / `MMU_IIe`).
  * `MMU_IIgs`: excludes `$F00000-$FFFFFF`, `$E0/$E1`, unpopulated banks. On shadowed banks (`write_p` null, `write_h` = `bank_shadow_write`), exclude `$C0-$CF` while IOLC is shadowed, `$D0-$FF` while LC write is disabled, and any page where `shadow_is_enabled(eff)` is true (Text1, Text2 on ROM03, HGR1/2, SHR, odd-bank AUXHGR). Flat `write_p` banks do not consult `shadow_is_enabled`.

**Deriving ranges without duplicated region logic (cold miss path only):**

* **`MMU` / `MMU_II` / `MMU_IIe2`** (256-byte `read_p[]` / `write_p[]`):
  * Check eligibility of `page = addr >> 8`. If ineligible, return `{nullptr, 0, 0}` immediately.
  * Scan `lo` downward and `hi` upward across pages while each neighbor is eligible and host-pointer contiguous (`ptr[q] == p0 + (q - page) * 256`).
  * Automatically discovers all contiguous runs from the live page table with zero soft-switch awareness.
* **`MMU_IIgs`**:
  * **Unshadowed banks** (`bank < 0xF0` and `read_p[bank] != nullptr` / writable with null `write_h` & `shadow_h`): scan adjacent banks `< 0xF0` while bank pointers are contiguous (`p[b] == p0 + (b - bank) * 65536`), returning the entire contiguous fast-RAM pool in one range.
  * **Shadowed banks** (`bank < ram_banks`, `bank != 0xE0`, `bank != 0xE1`): use a single authoritative per-page helper (`resolve_read_page(bank, page)` / `resolve_write_page(bank, page)`), verify the target page first (returning `{nullptr, 0, 0}` immediately with zero scan if ineligible), then scan `lo`/`hi` within the 256 pages of that bank while `resolve(bank, q) == p0 + (q - page) * 256`.

### Separate Read and Write Epochs

Maintain independent monotonic generation counters on `MMU`:

* `read_map_epoch` (existing): guards `icache` and `dread`.
* `write_map_epoch` (new, with `get_write_map_epoch()` / `invalidate_write_cache()`): guards `dwrite`.
  * Base `MMU`: increment in `map_page_both`, `map_page_read_only` (it clears `write_p`), `map_page_write`, `set_page_write_h`, `set_page_shadow`, `set_page_table_entry`. `map_page_read` leaves the write epoch alone.
  * `MMU_IIgs`: increment on the `MMU_IIgs` object when `aux_write_flags` changes inside `megaii_compose_map`, on **any** bit change in `reg_shadow` (reads only depend on `SHADOW_INH_IOLC`), on `SPEED_SHADOW_ALL` / `set_ram_shadow_banks`, in `set_lc_bank1`, in `set_lc_write_enable`, and on `reset`.
  * Mega II `map_page_write` bumps that object's epoch only. Bank `$00`/`$01` CPU stores resolve through `aux_write_flags` and `bank_shadow_write`, so a bump on the Mega II page table does not invalidate the CPU's `dwrite` slots.

Keeping epochs separate ensures `RAMWRT` or video shadow-register changes do not invalidate `icache` or `dread` ranges. `megaii_compose_map` already invalidates the read cache only when `aux_read_flags` changes, then stores `aux_write_flags` unconditionally. A `RAMWRT`-only flip, or an `80STORE` / `PAGE2` change that moves text or hires writes, has to bump the write epoch on that same path.

`set_lc_write_enable` bumps nothing today. `$C08x` is uncacheable, and the write epoch has to move inside that handler before the next instruction stores to `$D000`.

### Write Cache Requirements

A `dwrite` hit is one `uint8_t` store at the host address `write()` would have used, followed by the same `incr_cycles` a slow store takes. The slots live next to the read slots in `cpu_state::ReadCaches` (`uint8_t *ptr`, not `const uint8_t *`). The hit test is inline in `bus_write`, matching `bus_read_raw` / `range_cache_miss`: slot 0 in the inline path, slot-1 promote, epoch clear, and refill in a cold `GS2_PRESERVE_MOST` helper. `bus_write_raw` is `GS2_NOINLINE` for every store today; leaving the hit test inside that function makes the cache invisible.

The slot check runs before `(addr & 0xF000) == 0xC000`. A flat fast-RAM range legally contains `$02C000`, and that store is RAM. Bank `$00` `$C000` misses, then the existing commit / event-changed path runs. An uncacheable miss (`len == 0`) leaves warm slots in place, so a text-page store or a soft switch does not evict the stack range. A 16-bit store stays two `bus_write`s. `$03FF`/`$0400` is a hit and then a miss when `$0400` is shadowed.

`get_write_range` is not `get_read_range` with a non-const pointer. The host address is the write destination. An `INC` with `RAMRD` and `RAMWRT` aimed at different banks reads one pointer and writes the other.

| Guest access | Read lands in | Write lands in |
|---|---|---|
| `RAMRD` ≠ `RAMWRT`, or `80STORE` / `PAGE2` / `HIRES` splitting text and hires | `aux_read_flags` / `read_p` | `aux_write_flags` / `write_p` |
| Language card, write enable off | ROM or LC RAM, from read enable | nowhere (`write_p == nullptr`) |
| Language card bank 2, `$D000–$DFFF` | the `$D000` image | the image parked at `$C000` (`address - 0x1000`) |
| IIgs shadowed text / hires / SHR | one fast-RAM byte | fast RAM, plus Mega II, plus `CYCLE_TYPE_SYNC` |

Both caches hold pointers into the same RAM, not copies of bytes. A store through the write pointer is visible to the next fetch when that fetch maps at the same host address, so a RAM store does not flush `icache` or `dread`. Neither pointer is `restrict`. Flush the read caches only when the store is a soft switch that already bumps `read_map_epoch`. `invalidate_read_caches()` (`WDM`, `set_mmu`) clears the write slots too.

#### What stays a miss

`write()` does more than a store on the pages below. Caching them drops a side effect or a cycle-type request. The miss path calls `mmu->write` and keeps today's fast-cycle behavior.

* **Video shadow is two stores.** On a shadowed IIgs bank, `bank_shadow_write` stores to fast RAM and, when `shadow_is_enabled` is true on the address after `calc_aux_write`, also calls `megaiiWrite`. `VideoScannerIIgs` reads Mega II RAM, so skipping the copy leaves the screen stale while a later CPU read of bank `$00` still sees the byte. `megaiiWrite` forces `CYCLE_TYPE_SYNC`. `shadow_h` on the base `MMU` is the same shape (a second write after the direct store). Checking `shadow_h` alone misses the IIgs case: production shadowing lives inside `bank_shadow_write`, and `write_h` is set for the whole bank.
* **Cycle type stays on the slow path.** A cached read calls `note_cached_read()`, which latches `FAST_ROM` for the ludicrous batch. A fast-RAM store does not request a cycle type. A write hit does not call `note_cached_read` and does not clear a latch the fetch already set. `$F00000+` is a no-op store that still sets `FAST_ROM` in `MMU_IIgs::write`. `$E0` / `$E1` always set `SYNC`. `$E1` with the bank latch on is a raw pointer only after that `SYNC`, the linear/SHR remap, and the language-card write check.
* **Language-card write enable off is a no-op with no cycle-type request.** The read resolver may hand back LC ROM in ludicrous mode. The write resolver returns empty. There is no negative "discard this store" cache: ROM space and write-protected LC RAM are both empty ranges, and only the real `write()` knows which one sets `FAST_ROM`.
* **`$Cxxx` on `MMU_II` / `MMU_IIe`.** `$C0xx` handlers rewrite the map and move clock events. A write to `$C100–$C7FF` or `$CFFF` also runs the `$C8xx` slot map, including pages that otherwise have a `write_p`.

#### IIgs `resolve_write_page`

Banks `$00` and `$01` (and every bank while `SPEED_SHADOW_ALL` is set) have `write_p == nullptr` and `write_h == bank_shadow_write`. A `write_p` scan returns empty for all of bank `$00`, including zero page and the stack. The shadowed-bank path uses a per-page helper, parallel to `resolve_shadow_read_page`, then scans outward while the host pointers stay contiguous.

`resolve_write_page` follows `bank_shadow_write`:

* Apply `calc_aux_write` before the host pointer and before `shadow_is_enabled`.
* Language-card gating uses `is_lc_write_enable()`. Bank 2 subtracts `0x1000` from `$D0–$DF` only while writes are enabled, so the `$D000` range stops at `$DFFF` and does not join `$E000`.
* Drop `$C0–$CF` only while IOLC shadow is on. With IOLC inhibited those pages are ordinary RAM and belong in the range.
* Drop every page `shadow_is_enabled` accepts after aux resolution. With text and hires shadow on, bank `$00` breaks into runs such as `$0000–$03FF`, `$0800–$1FFF`, and `$6000–$BFFF`.
* Write enable off yields `nullptr` for `$D0–$FF`. It does not yield a ROM pointer.

Banks with a non-null `write_p` and a null `write_h` (banks `$02+` while `SPEED_SHADOW_ALL` is off) take the flat scan and do not call `shadow_is_enabled`. Those stores do not shadow today; excluding `$0400` there would refuse a plain RAM range. `$E0`, `$E1`, unpopulated banks, and `$F0–$FF` stay empty. A page with both `write_h` and `write_p` set is empty: `write()` calls the handler instead of the pointer.

Clearing a shadow inhibit bit (shadow turns on) makes a previously cached range too long: `$0400` would still hit and skip the Mega II copy. That is why every `reg_shadow` bit bumps the write epoch. Setting the inhibit bit (shadow turns off) leaves the old, shorter range correct until the next miss refills it.

### Verification

* `get_read_range()` against `read()`, as `tests/harnesses/iigsmmutest` does now.
* `get_write_range()` against `write()`, with a different oracle than `read()`:
  * Cacheable address: a direct store to `ptr[addr - base]` and `mmu->write` change the same single byte, leave Mega II unchanged, and leave the cycle type alone.
  * Shadowed text / hires / SHR address: the range is empty, and `write()` updates both fast RAM and Mega II.
  * `RAMWRT` only, and a text or hires bit in `$C035`: the read epoch stays put, the write epoch changes, and the write pointer moves.
  * Language-card bank 2: the `$D000` write pointer is the `$C000` image. Write enable off: empty range, including when the read range is live ROM.
  * Stale-epoch rejection across aux, LC write enable, LC bank, `SHADOW`, and `SPEED_SHADOW_ALL`.
* Benchmark via `tests/performance/cpuperftest` (and real IIgs/IIe workloads) to confirm net gain and monitor register pressure across all three caches (`icache`, `dread`, `dwrite`) on both ARM64 and x86-64. The write-cache win is zero page, stack, and non-video bank `$00` / `$02+` RAM. Shadowed text and hires stay on `mmu->write`.