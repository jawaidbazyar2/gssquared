#include <assert.h>
#include <stdio.h>

#include <algorithm>

#include "mmu.hpp"
#include "NClock.hpp"
#include "util/DebugFormatter.hpp"

void MMU::add_bus_observer(SlotType_t slot, bus_observer_t observer) {
    bus_observers.push_back({slot, slot_has_m2b0(slot), std::move(observer)});
    // The CPU's read caches hold pages that the observer must now see.
    invalidate_fetch_cache();
}

void MMU::remove_bus_observer(SlotType_t slot) {
    bus_observers.erase(std::remove_if(bus_observers.begin(), bus_observers.end(),
        [slot](const bus_observer_entry_t &observer) { return observer.slot == slot; }), bus_observers.end());
    invalidate_fetch_cache();
}

// The start of the current bus cycle on the slot bus tick count (slot_bus.hpp).
// The CPU makes its access at the start of the cycle. The 1 MHz clock of an
// 8-bit Apple makes it in the middle, and has the long bus period first in a
// line; the slot bus count has it last.
uint64_t MMU::bus_cycle_start() const {
    const uint64_t now = clock->get_c14m();
    if (!clock->uses_phase0()) return now;
    const bool after_long_period = clock->get_scanline_14M_count() >= 14 + 7;
    return now - 7 - (after_long_period ? 2 : 0);
}

// Report the bus cycle that ends at this PH0 fall. While RDY is low the CPU
// repeats its cycle. A card gets each one, but not those of its own hold: it
// knows about them.
inline void MMU::present_bus_cycle(uint64_t fall) {
    for (bus_observer_entry_t &observer : bus_observers) {
        if (observer.taken >= fall) continue;
        slot_bus_transfer_t cycle = *bus_access;
        cycle.ticks = fall;
        cycle.m2b0 &= observer.has_m2b0;
        cycle.driven = false;
        observer.taken = UINT64_MAX;
        const uint64_t held_ticks = observer.observe(cycle);
        observer.taken = held_ticks ? slot_bus_fall_at_or_after(fall + held_ticks) : fall;
        bus_hold_end = std::max(bus_hold_end, observer.taken);
        if (!cycle.driven || (!cycle.read && (cycle.address & 0xF000) == 0xC000)) continue;
        bus_access->data = cycle.data;
        bus_access->driven = true;
    }
}

bool MMU::observe_bus_access(uint16_t address, bool m2b0, uint8_t &value, bool read) {
    // The memory accesses of an observer, and a held write that comes again,
    // are not new bus accesses.
    if (bus_access) return false;
    // The debugger's access is not a bus cycle: no time passes and nothing is
    // held. A read may still show what a card would drive.
    const bool inspect = accessor == accessor_t::DEBUGGER;
    if (inspect && !read) return false;
    slot_bus_transfer_t transfer = {0, address, value, read, m2b0, false, accessor == accessor_t::CARD, inspect};
    for (bus_observer_entry_t &observer : bus_observers) observer.taken = 0;
    bus_access = &transfer;
    // The CPU's own clock step, which follows the access, ends its last cycle.
    uint64_t fall = bus_hold_end = slot_bus_cycle_end(bus_cycle_start());
    present_bus_cycle(fall);
    // The cards share RDY: the access ends when the last one lets go.
    while (bus_hold_end > fall && accessor == accessor_t::CPU) {
        fall = bus_hold_end;
        advance_bus_hold(fall);
        present_bus_cycle(fall);
    }
    bus_access = nullptr;
    value = transfer.data;
    return transfer.driven;
}

// Each held period is one more cycle of the clock. The CPU's own clock step is
// the last one of the access. RDY stops the CPU only: the rest of the machine
// continues. This is not in the CPU core, because a card can also hold the
// accesses that the disk devices make through the MMU.
void MMU::advance_bus_hold(uint64_t ticks) {
    if (accessor != accessor_t::CPU) return;
    for (uint64_t fall; (fall = slot_bus_cycle_end(bus_cycle_start())) < ticks;) {
        present_bus_cycle(fall);
        repeat_bus_cycle();
    }
}

void MMU::repeat_bus_cycle() {
    clock->incr_cycles();
    clock->process_due();
    if (held_cycle_handler) held_cycle_handler();
    if (end_batch_handler) end_batch_handler();
}

void MMU::assert_dma(SlotType_t slot) {
    dma_slots |= 1 << slot;
    if (end_batch_handler) end_batch_handler();
}

uint8_t MMU::read_bus_cycle(accessor_t who, uint32_t address) {
    if (clock->uses_phase0()) clock->phase0_low();
    uint8_t value;
    {
        MMUAccess access(this, who);
        value = read(address);
    }
    end_bus_cycle();
    return value;
}

uint8_t MMU::dma_read_memory(uint16_t address) {
    return read_bus_cycle(accessor_t::CARD, card_address(address));
}

uint8_t MMU::dma_peek_memory(uint16_t address) {
    MMUAccess access(this, accessor_t::DEBUGGER);
    return read(card_address(address));
}

void MMU::dma_refresh_cpu() {
    read_bus_cycle(accessor_t::HELD_CPU, cpu_address);
}

void MMU::dma_write_memory(uint16_t address, uint8_t value) {
    if (clock->uses_phase0()) clock->phase0_low();
    {
        MMUAccess access(this, accessor_t::CARD);
        write(card_address(address), value);
    }
    end_bus_cycle();
}

void MMU::end_bus_cycle() {
    if (clock->uses_phase0()) {
        clock->phase0_high();
        return;
    }
    clock->incr_cycles();
    clock->process_due();
}

#if 0
/**
 * MMU provides the memory management interface for the CPU.
 * 
 * Any memory space access here is "raw". It does not trigger cycles in the CPU.
 * 
 * The base implementation in MMU supports pages of type RAM, ROM, and IO. IO calls the memory_bus_read and memory_bus_write methods.
 * This is relatively generic. 
 */

MMU::MMU(page_t num_pages) {
    this->num_pages = num_pages;
    page_table = new page_table_entry_t[num_pages];
    for (int i = 0 ; i < num_pages ; i++) {
        //page_table[i].readable = 0;
        //page_table[i].writeable = 0;
        //page_table[i].type_r = M_NON;
        //page_table[i].type_w = M_NON;
        page_table[i].read_p = nullptr;
        page_table[i].write_p = nullptr;
        page_table[i].read_h = {nullptr, nullptr};
        page_table[i].write_h = {nullptr, nullptr};
        page_table[i].shadow_h = {nullptr, nullptr};
    }
}

MMU::~MMU() {
    delete[] page_table;
}

/* void MMU::set_cpu(cpu_state *cpu) {
    this->cpu = cpu;
} */

// Raw. Do not trigger cycles or do the IO bus stuff
uint8_t MMU::read_raw(uint32_t address) {
    uint16_t page = address / GS2_PAGE_SIZE;
    uint16_t offset = address % GS2_PAGE_SIZE;
    if (page > num_pages) return floating_bus_read();
    page_table_entry_t *pte = &page_table[page];
    if (pte->read_p == nullptr) return floating_bus_read();
    return pte->read_p[offset];
}

// no writable check here, do it higher up - this needs to be able to write to 
// memory block no matter what.
void MMU::write_raw(uint32_t address, uint8_t value) {
    uint16_t page = address / GS2_PAGE_SIZE;
    uint16_t offset = address % GS2_PAGE_SIZE;
    if (page > num_pages) return;
    page_table_entry_t *pte = &page_table[page];
    if (pte->read_p == nullptr) return;
    pte->write_p[offset] = value;
}

void MMU::write_raw_word(uint32_t address, uint16_t value) {
    write_raw(address, value & 0xFF);
    write_raw(address + 1, value >> 8);
}

#if 0
/**
 * read 
 * Perform bus read which includes potential I/O and slot-card handlers etc.
 * This is the only interface to the CPU.
 *  */
uint8_t MMU::read(uint32_t address) {
    // TODO: incr_cycles(cpu); make sure there is a CPU method that incr_cycles whenever it calls this

    uint16_t page = address / GS2_PAGE_SIZE;
    uint16_t offset = address % GS2_PAGE_SIZE;
    assert(page < num_pages);

    page_table_entry_t *pte = &page_table[page];

    if (pte->read_p != nullptr) return pte->read_p[offset];
    else if (pte->read_h.read != nullptr) return pte->read_h.read(pte->read_h.context, address);
    else return floating_bus_read();
}

/**
 * write 
 * Perform bus write which includes potential I/O and slot-card handlers etc.
 * This is the only interface to the CPU.
 * 
 * If a page has a write_h, it's "IO" and we call that handler.
 * If a page has a write_p, it is "RAM" and can be written to.
 * If a page has no write_p, it is "ROM" and cannot be written to.
 * If a page has a shadow_h, it is "shadowed memory" and we further call the shadow handler.
 *  */
void MMU::write(uint32_t address, uint8_t value) {
    uint16_t page = address / GS2_PAGE_SIZE;
    uint16_t offset = address % GS2_PAGE_SIZE;

    assert(page < num_pages);
    page_table_entry_t *pte = &page_table[page];

    // TODO: incr_cycles(cpu); make sure there is a CPU method that incr_cycles whenever it calls this
    //incr_cycles(cpu);
    
    // if there is a write handler, call it instead of writing directly.
    if (pte->write_h.write != nullptr) pte->write_h.write(pte->write_h.context, address, value);
    else if (pte->write_p) pte->write_p[offset] = value;

    if (pte->shadow_h.write != nullptr) pte->shadow_h.write(pte->shadow_h.context, address, value);

    // if none of those things were set, silently do nothing.
}
#endif

uint8_t *MMU::get_page_base_address(page_t page) {
    return page_table[page].read_p;
}

void MMU::map_page_both(page_t page, uint8_t *data, const char *read_d) {
    if (page > num_pages) {
        return;
    }
    page_table_entry_t *pte = &page_table[page];

    pte->read_p = data;
    pte->write_p = data;
    pte->read_h = {nullptr, nullptr};
    pte->write_h = {nullptr, nullptr};
    pte->read_d = read_d;
    pte->write_d = read_d;
}

// map page to read only
void MMU::map_page_read_only(page_t page, uint8_t *data, const char *read_d) {
    if (page > num_pages) {
        return;
    }
    page_table_entry_t *pte = &page_table[page];

    pte->read_p = data;
    pte->write_p = nullptr;
    pte->read_d = read_d;
    pte->write_d = nullptr;
}

void MMU::map_page_read(page_t page, uint8_t *data, const char *read_d) {
    if (page > num_pages) {
        return;
    }
    page_table_entry_t *pte = &page_table[page];
    pte->read_p = data;
    pte->read_d = read_d;
}

void MMU::map_page_write(page_t page, uint8_t *data, const char *write_d) {
    if (page > num_pages) {
        return;
    }
    page_table_entry_t *pte = &page_table[page];
    
    pte->write_p = data;
    pte->write_d = write_d;
}

/* void MMU::map_page_read_write(page_t page, uint8_t *read_data, uint8_t *write_data, ) {
    if (page > num_pages) {
        return;
    }
    page_table_entry_t *pte = &page_table[page];
    //pte->type_r = type;
    //pte->type_w = type;
    pte->read_p = read_data;
    pte->write_p = write_data;
} */

void MMU::set_page_shadow(page_t page, write_handler_t handler) {
    page_table[page].shadow_h = handler;
}

void MMU::set_page_read_h(page_t page, read_handler_t handler, const char *read_d) {
    page_table[page].read_h = handler;
    page_table[page].read_d = read_d;
}

void MMU::set_page_write_h(page_t page, write_handler_t handler, const char *write_d) {
    page_table[page].write_h = handler;
    page_table[page].write_d = write_d;
}

void MMU::dump_page_table(page_t start_page, page_t end_page) {
    /* const char *type_str[] = {
        "NON",
        "RAM",
        "ROM",
        "IO"
    }; */

    printf("Page                        R-Ptr            W-Ptr              read_h   (    context     )        write_h  (     context    )        S-Handler(     context    )\n");
    printf("-------------------------------------------------------------------------------------------------------------------------------------------------------------\n");
    for (int i = start_page ; i <= end_page ; i++) {
        printf("%02X (%8s %8s): %16p %16p %16p(%16p) %16p(%16p) %16p(%16p)\n", 
            i, 
            page_table[i].read_d, page_table[i].write_d, //page_table[i].readable, page_table[i].writeable,
            page_table[i].read_p,
            page_table[i].write_p, 
            page_table[i].read_h.read, page_table[i].read_h.context,
            page_table[i].write_h.write, page_table[i].write_h.context,
            page_table[i].shadow_h.write, page_table[i].shadow_h.context
        );
    }
}

void MMU::debug_output_page(DebugFormatter *f, page_t page, bool header) {
    if (header) {
        f->addLine("Page                        R-Ptr            W-Ptr              read_h   (    context     )        write_h  (     context    )        S-Handler(     context    )\n");
        f->addLine("-------------------------------------------------------------------------------------------------------------------------------------------------------------\n");
    }
    f->addLine("%02X (%8s %8s): %16p %16p %16p(%16p) %16p(%16p) %16p(%16p)\n", 
        page, 
        page_table[page].read_d, page_table[page].write_d, //page_table[i].readable, page_table[i].writeable,
        page_table[page].read_p,
        page_table[page].write_p, 
        page_table[page].read_h.read, page_table[page].read_h.context,
        page_table[page].write_h.write, page_table[page].write_h.context,
        page_table[page].shadow_h.write, page_table[page].shadow_h.context
    );
}

void MMU::dump_page_table() {
    dump_page_table(0, num_pages - 1);
}

void MMU::dump_page(page_t page) {
    printf("Page %02X:\n", page);
    for (int i = 0; i < GS2_PAGE_SIZE; i++) {
        printf("%02X ", read((page << 8) | i) );
        if (i % 16 == 15) printf("\n"); // 16 bytes per line
    }
    printf("\n");
}

void MMU::reset(bool cold_start) {
    (void)cold_start;
    // do nothing.
}

const char *MMU::get_read_d(page_t page) {
    return page_table[page].read_d;
}

const char *MMU::get_write_d(page_t page) {
    return page_table[page].write_d;
}

void MMU::get_page_table_entry(page_t page, page_table_entry_t *pte) {
    *pte = page_table[page];
}

void MMU::set_page_table_entry(page_t page, page_table_entry_t *pte) {
    page_table[page] = *pte;
}
#endif
