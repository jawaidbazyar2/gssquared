#include <assert.h>
#include <stdio.h>

#include <algorithm>

#include "mmu.hpp"
#include "NClock.hpp"
#include "util/DebugFormatter.hpp"

void MMU::add_bus_observer(SlotType_t slot, bus_observer_t observer) {
    bus_observers.push_back({slot, slot_has_m2b0(slot), std::move(observer)});
    // An Apple II or IIe slot observer sees every CPU cycle, including fetches.
    invalidate_fetch_cache();
    observer_changed();
}

void MMU::remove_bus_observer(SlotType_t slot) {
    bus_observers.erase(std::remove_if(bus_observers.begin(), bus_observers.end(),
        [slot](const bus_observer_entry_t &observer) { return observer.slot == slot; }), bus_observers.end());
    invalidate_fetch_cache();
    observer_changed();
}

// Start of the current bus cycle, in slot_bus.hpp ticks. A clock with phases
// (uses_phase0()) puts the access 7 ticks after the start. Its long cycle is
// the first of a line, while slot_bus.hpp has it last, so all other cycles
// start 2 ticks earlier there.
uint64_t MMU::bus_cycle_start() const {
    const uint64_t now = clock->get_c14m();
    if (!clock->uses_phase0()) return now;
    const bool after_long_period = clock->get_scanline_14M_count() >= 14 + 7;
    return now - 7 - (after_long_period ? 2 : 0);
}

bool MMU::observe_bus_access(uint32_t address, uint8_t &value, bool read) {
    // A read by an observer, or a repeat of a held access below, is not a new
    // bus cycle.
    if (observing) return false;
    // Show bytes supplied by a card to the debugger, but without a bus cycle.
    // Debugger writes don't go to the cards.
    const bool inspect = accessor == accessor_t::DEBUGGER;
    if (inspect && !read) return false;
    observing = true;
    uint64_t fall = slot_bus_cycle_end(bus_cycle_start());
    bool driven;
    for (;;) {
        bool held = driven = false;
        for (bus_observer_entry_t &observer : bus_observers) {
            slot_bus_transfer_t cycle = {fall, uint16_t(address), value, read, observer.has_m2b0 && (address & 0x10000),
                                         false, accessor == accessor_t::CARD, inspect};
            // All cards share the RDY line. It stays low while any of them
            // holds it.
            held |= observer.observe(cycle);
            if (!cycle.driven || (!read && (address & 0xF000) == 0xC000)) continue;
            driven = true;
            if (read) value = cycle.data;
        }
        // Without a hold, the access ends in this cycle and the caller adds the
        // cycle's time afterwards. RDY stops only the CPU: accesses by a card
        // or the debugger don't wait.
        //
        // This loop is here and not in the CPU core because disk devices also
        // access memory through the MMU on behalf of the CPU.
        if (!held || accessor != accessor_t::CPU) break;
        fall = slot_bus_next_fall(fall);
        do {
            // During a hold, the CPU repeats the access every cycle. Memory and
            // soft switches see all of them, including the first. For the IIgs:
            // Apple IIgs Technical Note 68, pp. 3-4; Cortland Custom ICs, 14
            // February 1986, pp. 22-24.
            if (!driven) {
                if (read) this->read(address);
                else write(address, value);
            }
            end_bus_cycle();
            begin_bus_cycle();
            if (held_cycle_handler) held_cycle_handler();
        } while (slot_bus_cycle_end(bus_cycle_start()) < fall);
        if (end_batch_handler) end_batch_handler();
    }
    observing = false;
    return driven;
}

void MMU::set_cpu_handlers(std::function<void()> end_batch, std::function<void(bool)> dma) {
    end_batch_handler = std::move(end_batch);
    dma_receiver = std::move(dma);
    if (dma_receiver) dma_receiver(dma_asserted());
}

void MMU::assert_dma(SlotType_t slot) {
    const bool was_asserted = dma_asserted();
    dma_slots |= 1 << slot;
    if (!was_asserted && dma_receiver) dma_receiver(true);
}

void MMU::deassert_dma(SlotType_t slot) {
    if (!dma_asserted(slot)) return;
    dma_slots &= ~(1 << slot);
    dma_owner &= ~(1 << slot);
    if (!dma_asserted() && dma_receiver) dma_receiver(false);
}

uint8_t MMU::read_bus_cycle(accessor_t who, uint32_t address) {
    begin_bus_cycle();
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
    begin_bus_cycle();
    {
        MMUAccess access(this, accessor_t::CARD);
        write(card_address(address), value);
    }
    end_bus_cycle();
}

void MMU::begin_bus_cycle() {
    if (clock->uses_phase0()) clock->phase0_low();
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

// Combine two adjacent 256-byte pages only if one host mapping covers
// both. Apple II and IIe slot space can select ROMs or trigger I/O even
// when a page pointer exists. External RamWorks banks use the normal bus.
void MMU::update_small_page(page_t page) {
    const uint32_t lo = page & ~1u;
    const uint32_t i = lo >> 1;
    const bool io = num_pages == 256 && (lo & 0xf0) == 0xc0;
    const auto delta = [&](uint8_t **pages) -> int32_t {
        const auto a = reinterpret_cast<uintptr_t>(pages[lo]);
        const auto b = reinterpret_cast<uintptr_t>(fast.ram);
        if (io || a < b || a - b > small->ram_bytes - 512 ||
            reinterpret_cast<uintptr_t>(pages[lo+1]) != a + 256)
            return FastMemoryMap::slow;
        return int32_t(a - b) - int32_t(lo << 8);
    };
    const bool system_rom = small->rom_d000 && lo >= 0xd0 && lo < 256 &&
        read_p[lo] == small->rom_d000 + ((lo - 0xd0) << 8) &&
        read_p[lo + 1] == read_p[lo] + 256;
    const bool readable = system_rom || delta(read_p) != FastMemoryMap::slow;
    small->low[i] = readable ? FastMemoryMap::bias(read_p[lo], lo << 8) : 0;
    const bool special = write_h[lo].write || write_h[lo+1].write ||
                         shadow_h[lo].write || shadow_h[lo+1].write;
    small->writes[i] = special ? FastMemoryMap::slow : delta(write_p);
}

void MMU::observer_changed() {
    if (small && num_pages == 256) {
        fast.ram_end = bus_observers.empty() ? small->ram_bytes : 0;
        fast.low = fast.ram_end ? small->low.data() : FastMemoryMap::disabled.data();
    }
}

void MMU::publish_small_pages(uint8_t *base, uint32_t ram_bytes, const uint8_t *rom_d000) {
    assert(page_size == 256 && (num_pages == 256 || num_pages == 65536));
    assert(base && ram_bytes >= 512);
    small = std::make_unique<SmallPages>();
    small->ram_bytes = ram_bytes;
    small->rom_d000 = rom_d000;
    fast = {base, small->writes.data(), FastMemoryMap::pair_size, ram_bytes};
    fast.low = small->low.data();
    if (num_pages == 256) {
        // The 16-bit bus exposes AUX through switches, never as guest bank 1.
        small->writes.fill(FastMemoryMap::slow);
        observer_changed();
    }
    const unsigned count = num_pages == 256 ? 256 : 512;
    for (page_t p = 0; p < count; p += 2) update_small_page(p);
}

bool MMU::publish_flat_ram(uint8_t *base) {
    if (!base || page_size != 256 || num_pages != 65536) return false;
    for (page_t p = 0; p < 65536; ++p) {
        if (read_p[p] != base + (p << 8) || write_p[p] != read_p[p] ||
            write_h[p].write || shadow_h[p].write) return false;
    }
    publish_small_pages(base, 0x1000000u);
    for (unsigned b = 2; b < 256; ++b) fast.high[b] = FastMemoryMap::bias(base, 0);
    return true;
}
