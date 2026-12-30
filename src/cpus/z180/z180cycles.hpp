/*
 *   Z180Core bus cycles. Instruction handlers ask for a memory or port access,
 *   and this code runs its clocks.
 *
 *   Deadline: when the board, a serial port, a timer or the refresh needs
 *   service. Grant: time given by the scheduler, up to the next deadline. If a
 *   grant ends inside an instruction, the core calls the board from there and
 *   then continues the instruction. If no input can change before the deadline,
 *   a fast path runs the clocks of an access, or of whole instructions, in one
 *   step.
 *
 *   Sources: Zilog UM005004-0918 pp. 19-30 for bus edges, pp. 65-115 for
 *   interrupt and DMA timing, pp. 157-164 for timers and the TOUT/A18 pin, and
 *   pp. 251-280 for the cycles of each instruction.
 */

// fetch reads an opcode, operand the bytes after it. internal is Ti clocks,
// acknowledge reads an interrupt vector, nmi is the discarded fetch that starts
// an NMI, halt the repeated fetch in HALT, release the time while the board has
// the bus.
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
// Current bus cycle. address is physical for memory. waits, trailing and
// nominal are in PHI, start is T1 in half PHI. ttp is the extra clock in a
// third opcode trap. no_arbitration keeps the bus for the CPU at the end of the
// cycle.
struct cycle_job {
    cycle_kind kind = cycle_kind::internal;
    cycle_owner owner = cycle_owner::cpu;
    uint32_t address = 0;
    uint8_t data = 0;
    uint16_t waits = 0;
    uint64_t start = 0;
    uint8_t nominal = 3;
    uint8_t trailing = 0;
    // Edge where the port strobe starts, zero for no strobe.
    uint8_t io_select_edge = 0;
    bool ttp = false;
    bool no_arbitration = false;
    // Bit n: the board or observer wants edge n (listed at
    // set_cycle_observer()).
    uint8_t edges = 0;
};
bool cycle_executing = false;
// No refresh, DMA, bus request or interrupt change can occur before the grant
// ends. Cleared by every function that changes an input or an internal
// register.
bool instruction_fast = false;
// True if the whole instruction fits before the next deadline, and nothing can
// change an input or take the bus during it. Direct reads then just take their
// byte without moving half_phi; cycle_settle() adds the clocks before each
// callback. instruction_start is the instruction's start in half PHI.
bool instruction_whole = false;
uint64_t instruction_start = 0;
// Whole instructions must end before this time: end of the grant or next
// refresh, which can take the bus inside an instruction, minus the memory waits
// of six accesses. Clock tables have no waits, and no instruction has more
// accesses. Zero ends the loop in execute_instructions().
uint64_t whole_end = 0;
// Completed accesses of the current instruction, for a stop inside it. Whole
// instructions keep only the bytes, by bus_number.
struct {
    uint8_t data, clocks;
} access[8]{};
unsigned accesses = 0;
// Byte of the last direct read, which cycle_settle() still has to put on the
// data bus, or -1.
int direct_byte = -1;
// Stop inside an instruction (cycle_stop). Its handler finishes without clocks
// or bus cycles (leaving), and the registers go back to the start of the
// instruction. On the next run(), the handler starts again, gets the bytes of
// the completed cycles up to resume_nominal, and continues with the next cycle.
bool cycle_stop = false;
bool leaving = false;
unsigned resume_nominal = 0;
Z180Registers start;
// True if run() must end now.
bool stopped() const { return cycle_stop || (half_phi >= run_soft_target && !cycle_executing); }
// State between two bus cycles.
// - fast_irq_valid: no input changed since the last sample, so
//   sampled_interrupt is still correct.
// - boundary_allowed: refresh, DMA or the board may take the bus now.
// - dma_allowed: a DMA may start now. dma_start_pending: one more CPU cycle
//   must come first.
// - refresh_after_sleep: no CPU bus cycle since SLP yet, which a refresh must
//   wait for.
bool fast_irq_valid = false;
bool bus_ack = false;
bool sampled_bus_request = false;
bool boundary_allowed = true;
bool dma_allowed = false;
bool dma_start_pending = false;
bool refresh_pending = false;
bool refresh_after_sleep = false;
uint8_t sampled_dreq = 0;
// DREQ edge counts: all edges, those used by a DMA, and those at the last
// sample.
uint64_t dma_edge_generation[2]{}, dma_edge_accepted[2]{}, dma_edge_sampled[2]{};
uint8_t refresh_address = 0;
// half_phi is the clock, grant_end the end of the grant. A yield or reset ends
// the grant at once.
uint64_t half_phi = 0;
uint64_t grant_end = 0;
// Time while SLP had stopped PHI, not counted by the PHI and refresh dividers.
uint64_t stopped_half_phi = 0;
// FRC and timers hold their count as of timer_anchor. timer_deadline is the
// next timeout, which can request an interrupt or change the timer output on
// A18. refresh_deadline is the next refresh request, divider_deadline the
// earlier of the two.
uint64_t timer_anchor = 0;
uint64_t timer_deadline = UINT64_MAX;
uint64_t refresh_deadline = UINT64_MAX;
uint64_t divider_deadline = UINT64_MAX;
// timer_limit is timer_deadline while that ends the grant, so that no fast path
// crosses the timeout. scheduler_limit is where the grant ends otherwise.
uint64_t timer_limit = UINT64_MAX;
cycle_job cycle;
// Current instruction: accesses and clocks without waits so far, opcode table
// and opcode.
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
// For each logical 4 KiB page, its bytes in the set_direct_read_page() pages,
// after MMU and timer output on A18. Null: use the memory callbacks.
std::array<uint8_t const *, 16> direct_logical{};
uint8_t *direct_read_bus = nullptr;
bool direct_read_valid_default = false;
bool *direct_read_valid = &direct_read_valid_default;
// Direct reads also put their byte on the data bus, because floating bus reads
// and interrupt mode 0 can use it.
uint8_t drive_direct_read(uint8_t data) {
    *direct_read_bus = data;
    *direct_read_valid = true;
    return data;
}
void cycle_update_direct_reads();
// Pointer to the byte at this physical address in the set_direct_read_page()
// pages, or null.
uint8_t const *cycle_direct_read(uint32_t address) const {
    address = a18_tout_address(address);
    uint8_t const *const page = direct_read[(address >> 16) & 15];
    return page ? page + (address & 0xffff) : nullptr;
}
// Run instructions, interrupts, HALT and other bus owners until the grant ends.
void execute_machine_cycles();
void execute_instructions();
void cycle_suspend();

void cycle_reset();
// Clocks of an instruction without waits, and the most it can take.
static unsigned clock_count(unsigned family_arg, unsigned opcode_arg);
static unsigned longest_clock_count(unsigned family_arg, unsigned opcode_arg);
void cycle_decode(unsigned family_arg, unsigned opcode_arg);
// Clocks of a memory cycle without waits. A Z80 opcode fetch has a T4 (UM0080
// p. 8).
static constexpr unsigned memory_clocks(cycle_kind kind) {
    return CPUTraits::z80 && kind == cycle_kind::fetch ? 4 : 3;
}
// Ti clocks before the next access.
unsigned cycle_prelude(cycle_kind kind) const;
// Used by cycle_prelude() in a trap, and where Ti depends on more than the
// opcode.
unsigned cycle_prelude_slow(cycle_kind kind) const;
// CPU access at a logical address. data is for writes.
[[gnu::always_inline]] inline uint8_t cycle_access(cycle_kind kind, uint32_t address, uint8_t data = 0);
// Used by cycle_access() for anything but a direct read in a whole instruction.
uint8_t cycle_access_slow(cycle_kind kind, uint32_t address, uint8_t data);
// Device memory or port cycle in a whole instruction.
uint8_t cycle_device_access(cycle_kind kind, uint32_t address, uint8_t data);
// Set half_phi to this many PHI after the start of the whole instruction, waits
// included, and put its last direct read byte on the data bus.
void cycle_settle(unsigned elapsed);
// True if an instruction can run whole now. Also sets whole_end.
bool cycle_admit_whole();
// Give up on running this instruction whole: set the clock and access list for
// the part already done, and run the rest access by access.
void cycle_leave_whole();
// Clocks from the start of a whole instruction to its next access, without
// waits, with or without the Ti clocks just before that access.
unsigned cycle_nominal_before(bool with_ti) const;
// Access in a fast instruction after prelude Ti clocks. Callers have checked
// that both fit in the grant.
uint8_t cycle_whole_access(cycle_kind kind, uint32_t address, uint8_t data, unsigned prelude);
// Read a byte from a direct page and count its cycle.
uint8_t cycle_certified_read(cycle_kind kind, uint8_t const *direct);
// Access at a physical address through the memory callbacks.
uint8_t cycle_mapped_access(cycle_kind kind, uint32_t physical, uint8_t data);
void cycle_whole_internal(unsigned count, bool no_arbitration = false);
// Keep a completed access, for a stop later in the instruction.
void cycle_record(uint8_t data, uint8_t clocks) { access[accesses++] = {data, clocks}; }
// cycle_record() for all accesses so far of an instruction that no longer runs
// whole.
void cycle_record_whole();
// End of every CPU access, fast or edge by edge.
[[gnu::always_inline]] inline void cycle_finish_access(uint8_t duration, bool no_arbitration) {
    nominal += duration;
    boundary_allowed = !no_arbitration;
    dma_allowed = !dma_start_pending;
    dma_start_pending = false;
    refresh_after_sleep = false;
}
// Port cycle in a fast instruction, after pre Ti clocks.
uint8_t cycle_whole_io(cycle_kind kind, uint32_t port, uint8_t data, unsigned pre);
// True if this many half PHI are left in the grant.
bool grant_has(uint64_t ticks) const { return half_phi + ticks <= grant_end; }
// Half PHI since the last rising PHI edge.
unsigned phi_half() const { return (half_phi - stopped_half_phi) & 1; }
// Handle a timer timeout or refresh request that is due.
void advance_dividers();
void divider_event();
void schedule_refresh();
// Bring FRC and timers up to now and find the next timeout.
void sync_timers();
void schedule_timers();
bool admit_timers();
// Clock is at timer_limit. Returns true if scheduler and board edge allow more
// time, so the grant continues.
bool pass_timer_limit();
// Sample the inputs once, for a period in which none can change.
void cycle_sample_stable_inputs();
inline void cycle_sample_dma_inputs() {
    sampled_dreq = dreq;
    std::copy(std::begin(dma_edge_generation), std::end(dma_edge_generation), dma_edge_sampled);
}
// At the falling edge: sample interrupts, or remember an NMI that arrives in a
// DMA write cycle. Fast paths keep their sample while the inputs stay the same.
inline void cycle_sample_irq_edge() {
    if (cycle.owner == cycle_owner::cpu && cycle.kind != cycle_kind::release) {
        if (!(instruction_fast && fast_irq_valid))
            cycle_sample_interrupts();
    } else if (cycle.owner == cycle_owner::dma && dma_stage && nmi_pending)
        dma_nmi = true;
}
// Sample BUSREQ and interrupts. A Z180 does this when T2 falls, a Z80 when the
// last clock rises (UM0080 pp. 11-13).
inline void cycle_sample_requests(bool last_clock) {
    if (last_clock != CPUTraits::z80) return;
    sampled_bus_request = bus_released;
    cycle_sample_irq_edge();
}
// After a bus cycle: check whether the rest of the instruction can use the fast
// path again.
void cycle_resume_admission(bool interrupt = false);
// One Ti clock during interrupt entry.
void cycle_interrupt_internal();
// Advance the clock within the grant and handle timeouts and refresh requests
// that come due (UM0050 pp. 86, 157-164).
void cycle_clock_step(uint64_t ticks);
uint8_t cycle_transaction(cycle_kind kind, uint32_t address, uint8_t data, bool no_arbitration = false);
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
// force_memory_wait: the caller already knows that the address has no direct
// page.
void cycle_begin(cycle_owner owner, cycle_kind kind, uint32_t address, uint8_t data = 0,
                 bool no_arbitration = false, bool force_memory_wait = false);
// Run the cycle to its end.
void cycle_run();
void z80_refresh();
void cycle_sample_memory();
// Read or write the cycle's byte at the clock edge of its transfer (UM0050 pp.
// 21-23), so that the board's callback runs at that time and not at the end of
// the instruction.
void cycle_sample_data();
// Advance the clock by this many half PHI, handling every deadline on the way.
void cycle_advance(unsigned ticks);
void cycle_advance_slow(unsigned ticks);
void cycle_arbitrate();
void cycle_dma_begin(unsigned channel);
void cycle_dma_run();
// True if the channel is enabled and has a request (UM0050 pp. 95-109). Doesn't
// use up a DREQ edge.
bool cycle_dma_ready(unsigned channel) const;
// lines and edge are the DREQ levels and edge count to test. In edge mode, only
// a new edge is a request.
bool dma_request(unsigned channel, uint8_t lines, uint64_t edge) const;
bool dma_idle() const;
void cycle_finish_cpu(int nominal_arg);
// Send an edge to the board and observer if they want it.
void cycle_emit(uint8_t edge) {
    if (cycle.edges >> edge & 1)
        cycle_send_edge(edge);
}
void cycle_send_edge(uint8_t edge);
// Enter the interrupt and return its clocks (UM0050 pp. 73-86, Tables 51-52).
int cycle_interrupt();
int cycle_choose_interrupt();
void cycle_sample_interrupts();
void cycle_reti();
