/*
 *   Private state of the Z8S180 bus scheduler, included inside class Z180.
 *   Opcode handlers ask for memory or port transactions. Z180.cpp advances
 *   those transactions to the next permitted clock edge and calls the board.
 *
 *   PHI is the processor clock; a T-state is one PHI and a half-PHI is half
 *   that period. Ti is an internal clock with no data transfer. DMA is direct
 *   memory access by an on-chip copy channel. BUSREQ asks for bus ownership;
 *   BUSACK grants it. An instruction stays on the host stack across scheduler
 *   deadlines. A scheduler grant is the available CPU time
 *   up to the next deadline. Fast paths combine bus phases when inputs cannot
 *   change during that interval.
 *
 *   Sources: Zilog UM005004-0918 pp. 19-30 for bus edges, pp. 65-115 for
 *   interrupt/DMA timing, and pp. 251-280 for instruction cycle sequences.
 *   FRC is the free-running divider counter; PRTs are the two programmable
 *   reload timers. TIF records a timeout and TOUT is the timer output pin,
 *   which can replace address pin A18. These counters follow pp. 157-164.
 *   Direct-read pointers and fast-path flags are emulator
 *   bookkeeping, not processor registers.
 */

// fetch reads an opcode; operand reads a following instruction byte; read/write
// access data memory; input/output access ports; internal consumes Ti clocks.
// acknowledge reads an interrupt vector; nmi enters non-maskable interrupt;
// refresh refreshes dynamic RAM; halt repeats HALT fetch timing; release
// advances clocks while an external master owns the bus.
enum class cycle_kind : uint8_t {
    fetch,
    operand,
    read,
    write,
    input,
    output,
    internal,
    acknowledge,
    nmi,
    refresh,
    halt,
    release
};
enum class cycle_owner : uint8_t { cpu, dma, refresh };
// The bus operation that Z180 runs now.
// address is physical for memory. waits/trailing/nominal count whole PHI,
// start is the half-PHI time of T1. ttp requests an undefined-opcode trap
// extension clock. no_arbitration prohibits handing the bus off at the end.
struct cycle_job {
    cycle_kind kind = cycle_kind::internal;
    cycle_owner owner = cycle_owner::cpu;
    uint32_t address = 0;
    uint8_t data = 0;
    uint16_t waits = 0;
    uint64_t start = 0;
    uint8_t nominal = 3;
    uint8_t trailing = 0;
    // The edge at which the port strobe starts, or zero without a strobe.
    uint8_t io_select_edge = 0;
    bool ttp = false;
    bool no_arbitration = false;
    // Bit n: the board or the observer receives edge n.
    uint8_t edges = 0;
};
bool cycle_executing = false;
// No refresh, DMA, bus request or interrupt change can come before the end of
// the grant. Each function that changes a pin or a register clears this.
bool instruction_fast = false;
// The whole instruction fits before the next deadline and nothing can change
// an input or take the bus in it. Its direct reads then only take their byte:
// the clocks do not have them until cycle_settle(), which comes before each
// callback. instruction_start is the half-PHI time at the start of the instruction.
bool instruction_whole = false;
uint64_t instruction_start = 0;
// The end of the grant, or the next refresh, which takes the bus inside an
// instruction, less the memory waits of six accesses. No instruction has more.
// Zero ends the span after this instruction.
uint64_t whole_end = 0;
// The completed bus accesses of the instruction. A whole instruction has only
// the bytes here, one for each bus_number.
struct {
    uint8_t data, clocks;
} access[8]{};
unsigned accesses = 0;
// The last byte of the direct reads that cycle_settle() puts on the bus.
int direct_byte = -1;
// A stop inside an instruction. The rest of its handler runs without clocks or
// bus cycles (leaving), and the registers go back to the start of the instruction.
// The next run() starts the handler again. It then gets the bytes of the cycles
// that were complete, up to resume_nominal, and continues with the next cycle.
bool cycle_stop = false;
bool leaving = false;
unsigned resume_nominal = 0;
Z180Registers start;
// Whether the board ended run() here.
bool stopped() const { return cycle_stop || (half_phi >= run_soft_target && !cycle_executing); }
bool fast_irq_valid = false;
bool bus_ack = false;
bool sampled_bus_request = false;
bool boundary_allowed = true;
bool dma_allowed = false;
bool dma_start_pending = false;
bool refresh_pending = false;
bool refresh_after_sleep = false;
uint8_t sampled_dreq = 0;
uint64_t dma_edge_generation[2]{}, dma_edge_accepted[2]{}, dma_edge_sampled[2]{};
uint8_t refresh_address = 0;
// The clock, and the time at which the current grant ends. A yield or a reset
// ends the grant now.
uint64_t half_phi = 0;
uint64_t grant_end = 0;
// The PHI and refresh dividers do not run in the low-power states: this is
// the time that they did not count.
uint64_t stopped_half_phi = 0;
// The FRC and PRT counters have their value at timer_anchor. timer_deadline is
// the next PRT timeout; it may change TIF, interrupt priority or TOUT/A18.
// refresh_deadline is the next refresh request.
uint64_t timer_anchor = 0;
uint64_t timer_deadline = UINT64_MAX;
uint64_t refresh_deadline = UINT64_MAX;
uint64_t divider_deadline = UINT64_MAX;
// Fast spans with running PRTs stop at timer_limit, the next timeout that
// can change a sampled input or A18. scheduler_limit is the end of the grant
// without that stop.
uint64_t timer_limit = UINT64_MAX;
cycle_job cycle;
unsigned bus_number = 0, nominal = 0;
unsigned family = 0, opcode = 0;
bool trapping = false, third_trap = false;
int sampled_interrupt = -1;
bool interrupt_recovery = false;
bool dma_nmi = false;
int instruction_interrupt = -1;
int ack_vector = -1;
uint8_t dma_channel = 0xff;
uint8_t dma_stage = 0;
uint8_t dma_continue = 0xff;
uint8_t dma_byte = 0;
uint32_t dma_source = 0, dma_destination = 0;
bool dma_source_io = false, dma_destination_io = false;
uint8_t dma_source_mode = 0, dma_destination_mode = 0;
std::function<unsigned(uint32_t, bool, bool)> bus_wait;
std::function<void(uint32_t, bool, uint8_t, bool)> io_strobe;
uint16_t strobe_mask = 0, strobe_match = 0;
std::function<void(uint64_t, uint8_t, uint8_t, uint32_t, uint8_t)> cycle_observer;
std::function<void(bool)> busack_cb;
std::array<uint8_t const *, 16> direct_read{};
// Direct logical read pages combine MMU mapping, multiplexed A18 and the
// board's physical read pages. They cache addresses, never the data read.
std::array<uint8_t const *, 16> direct_logical{};
uint8_t *direct_read_bus = nullptr;
bool direct_read_valid_default = false;
bool *direct_read_valid = &direct_read_valid_default;
// Retain the byte driven by a direct read so floating-bus/IM0 behaviour
// is identical to callback-based reads.
uint8_t drive_direct_read(uint8_t data) {
    *direct_read_bus = data;
    *direct_read_valid = true;
    return data;
}
// Rebuild sixteen logical 4-KiB read views from the MMU and board-owned physical pages.
void cycle_update_direct_reads();
// Return a stable byte pointer for physical address, or null when the board
// has not supplied that 64-KiB page. A18 may be driven by the timer output.
uint8_t const *cycle_direct_read(uint32_t address) const {
    address = a18_tout_address(address);
    uint8_t const *const page = direct_read[(address >> 16) & 15];
    return page ? page + (address & 0xffff) : nullptr;
}
// Run instructions, interrupts, HALT and the other bus owners until the grant ends.
void execute_machine_cycles();
// Run one instruction, and the next ones while they are whole.
void execute_instructions();
// Apply LDD pointer/count/flag changes after byte data reaches the destination (UM0050 p. 225).
void ldd_registers(uint8_t data);
// Service a scheduler deadline and continue the same handler on this stack.
void cycle_suspend();

// Discard partial cycles and pending bus ownership on reset.
void cycle_reset();
// PHI of an instruction, and the most that it can take, without inserted waits.
static unsigned clock_count(unsigned family_arg, unsigned opcode_arg);
static unsigned longest_clock_count(unsigned family_arg, unsigned opcode_arg);
// Choose family/opcode timing and Ti insertion positions (UM0050 pp. 251-280).
void cycle_decode(unsigned family_arg, unsigned opcode_arg);
// Clocks of a memory cycle without waits. A Z80 opcode fetch has a T4 (UM0080 p. 8).
static constexpr unsigned memory_clocks(cycle_kind kind) {
    return CPUTraits::z80 && kind == cycle_kind::fetch ? 4 : 3;
}
// Return internal PHI clocks required before kind at the current bus position.
unsigned cycle_prelude(cycle_kind kind) const;
// The same for a trap and the other cases that the table does not have.
unsigned cycle_prelude_slow(cycle_kind kind) const;
// Perform a logical CPU access; return its byte. data is used for writes.
[[gnu::always_inline]] inline uint8_t cycle_access(cycle_kind kind, uint32_t address, uint8_t data = 0);
// The same for each access that is not a direct read of a whole instruction.
uint8_t cycle_access_slow(cycle_kind kind, uint32_t address, uint8_t data);
// Run the device memory or port cycle of a whole instruction.
uint8_t cycle_device_access(cycle_kind kind, uint32_t address, uint8_t data);
// Give the clocks the direct reads up to this many PHI after the start of the
// whole instruction, waits included.
void cycle_settle(unsigned elapsed);
// Whether instructions can be whole now; sets whole_end.
bool cycle_admit_whole();
// Continue an instruction that does not stay whole with clocks that are up to date.
void cycle_leave_whole();
// PHI of the table clocks before the next access of a whole instruction, with
// or without the Ti clocks just before that access.
unsigned cycle_nominal_before(bool with_ti) const;
// Perform a complete logical access after prelude Ti clocks when the deadline permits it.
uint8_t cycle_whole_access(cycle_kind kind, uint32_t address, uint8_t data, unsigned prelude);
// Read a stable board-approved pointer, drive its byte on the bus and return it.
uint8_t cycle_certified_read(cycle_kind kind, uint8_t const *direct);
// Read or write a physical address through the board.
uint8_t cycle_mapped_access(cycle_kind kind, uint32_t physical, uint8_t data);
// Consume count whole Ti clocks; no_arbitration suppresses the final bus hand-off.
void cycle_whole_internal(unsigned count, bool no_arbitration = false);
// Keep a completed access, for a stop later in the instruction.
void cycle_record(uint8_t data, uint8_t clocks) { access[accesses++] = {data, clocks}; }
// The same for the accesses of an instruction that does not stay whole.
void cycle_record_whole();
// Retire a CPU bus access after its final edge, regardless of how the
// preceding phases were executed. Keep the arbitration
// bookkeeping together so fast and observed paths use the same completion rule.
[[gnu::always_inline]] inline void cycle_finish_access(uint8_t duration, bool no_arbitration) {
    nominal += duration;
    boundary_allowed = !no_arbitration;
    dma_allowed = !dma_start_pending;
    dma_start_pending = false;
    refresh_after_sleep = false;
}
// Perform a fast instruction's port cycle after pre Ti clocks; return its byte.
uint8_t cycle_whole_io(cycle_kind kind, uint32_t port, uint8_t data, unsigned pre);
// Whether this many half-PHI fit before the end of the grant.
bool grant_has(uint64_t ticks) const { return half_phi + ticks <= grant_end; }
// Half-PHI since the last rising PHI edge.
unsigned phi_half() const { return (half_phi - stopped_half_phi) & 1; }
// Meet a timer timeout or a refresh request that the clock has reached.
void advance_dividers();
void divider_event();
void schedule_refresh();
// Materialize the FRC and PRT counters and schedule the next timeout.
void sync_timers();
void schedule_timers();
// Limit the fast span to timer_deadline; return false if the edge is too close.
bool admit_timers();
// Continue the grant after a stop that only timer_limit made.
bool pass_timer_limit();
// Copy current pins and interrupt priority once for a span guaranteed to have no input changes.
void cycle_sample_stable_inputs();
// Latch DREQ and request-edge generations at a documented bus sample.
inline void cycle_sample_dma_inputs() {
    sampled_dreq = dreq;
    std::copy(std::begin(dma_edge_generation), std::end(dma_edge_generation), dma_edge_sampled);
}
// Sample IRQ or remember a DMA-time NMI at the falling edge. A fast span
// keeps its interrupt sample while the inputs stay fixed.
inline void cycle_sample_irq_edge() {
    if (cycle.owner == cycle_owner::cpu && cycle.kind != cycle_kind::release) {
        if (!(instruction_fast && fast_irq_valid))
            cycle_sample_interrupts();
    } else if (cycle.owner == cycle_owner::dma && dma_stage && nmi_pending)
        dma_nmi = true;
}
// Sample BUSREQ and the interrupt pins. The Z180 does it at the fall of T2,
// the Z80 at the rise of the last clock (UM0080 pp. 11-13).
inline void cycle_sample_requests(bool last_clock) {
    if (last_clock != CPUTraits::z80) return;
    sampled_bus_request = bus_released;
    cycle_sample_irq_edge();
}
// Recheck whether the remaining instruction may use a fast path after a partial access.
void cycle_resume_admission(bool interrupt = false);
// One Ti of an interrupt entry sequence.
void cycle_interrupt_internal();
// Move the clock inside the grant (UM0050 pp. 86, 157-164).
void cycle_clock_step(uint64_t ticks);
// Perform one access. Memory addresses are logical.
uint8_t cycle_transaction(cycle_kind kind, uint32_t address, uint8_t data, bool no_arbitration = false);
// Initialize the physical cycle record before edge execution.
inline void cycle_initialize(cycle_owner owner, cycle_kind kind, uint32_t address, uint8_t data,
                             bool no_arbitration) {
    cycle = {};
    cycle.owner = owner;
    cycle.kind = kind;
    cycle.address = address;
    cycle.data = data;
    cycle.no_arbitration = no_arbitration;
    cycle.start = half_phi;
}
// Initialize a new owner/kind cycle at physical address; data is its outgoing byte.
void cycle_begin(cycle_owner owner, cycle_kind kind, uint32_t address, uint8_t data = 0,
                 bool no_arbitration = false, bool force_memory_wait = false);
// Run the cycle to its end.
void cycle_run();
void z80_refresh();
// Perform the common memory data transfer at the opcode or data edge.
void cycle_sample_memory();
// Perform the data read/write once on its sampling edge (UM0050 pp. 21-23).
void cycle_sample_data();
// Advance ticks half-PHI and meet the board at each deadline in them.
void cycle_advance(unsigned ticks);
void cycle_advance_slow(unsigned ticks);
// Choose external master, refresh, DMA or CPU in priority order (UM0050 pp. 281-282).
void cycle_arbitrate();
// Latch channel 0/1 addresses and transfer modes before granting its first byte.
void cycle_dma_begin(unsigned channel);
// Perform one DMA read or write phase and retire a byte only after its write.
void cycle_dma_run();
// Return whether channel 0/1 is enabled and requested; do not consume a request edge.
bool cycle_dma_ready(unsigned channel) const;
// Evaluate channel 0/1 from the DREQ levels in lines and its request-edge count.
// Comparing edge numbers distinguishes a fresh DREQ pulse from a retained level.
bool dma_request(unsigned channel, uint8_t lines, uint64_t edge) const;
// Return true when no DMA transfer is active and no enabled channel requests.
bool dma_idle() const;
// Fill Ti clocks up to nominal_arg whole PHI.
void cycle_finish_cpu(int nominal_arg);
// Send edge number 0-5 and current bus state to the board and the optional observer.
void cycle_emit(uint8_t edge) {
    if (cycle.edges >> edge & 1)
        cycle_send_edge(edge);
}
void cycle_send_edge(uint8_t edge);
// Execute the selected interrupt entry and return nominal PHI (UM0050 pp. 73-86).
int cycle_interrupt();
// Return the eligible interrupt priority index or -1; respect EI and recovery delay.
int cycle_choose_interrupt();
// Latch the current highest-priority input at a CPU sampling edge (UM0050 pp. 73-81).
void cycle_sample_interrupts();
// Notify the board once that return-from-interrupt completed.
void cycle_reti();
