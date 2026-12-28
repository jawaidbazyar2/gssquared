#pragma once

#include <cstdint>
#include <assert.h>

#include <array>
#include <functional>
#include <vector>
#include "gs2.hpp"
#include "util/DebugFormatter.hpp"
#include "slot_bus.hpp"
#include "memoryspecs.hpp"      // not used here but used by lots of stuff that includes this.

#define C0X0_BASE 0xC000
#define C0X0_SIZE 0x100

enum memory_type_t {
    M_NON,
    M_RAM,
    M_ROM,
    M_IO,
};

typedef uint8_t *page_ref;
typedef uint32_t page_t;

// Function pointer type for memory bus handlers
typedef uint8_t (*memory_read_func)(void *context, uint32_t address);
typedef void (*memory_write_func)(void *context, uint32_t address, uint8_t value);

struct read_handler_t {
    memory_read_func read;
    void *context;
};

struct read_handler_pair_t {
    read_handler_t hs[2];
};

struct write_handler_t {
    memory_write_func write;
    void *context;
};

struct write_handler_pair_t {
    write_handler_t hs[2];
};

struct page_table_entry_t {
    page_ref read_p; // pointer to uint8_t pointers
    page_ref write_p;
    read_handler_t read_h;
    write_handler_t write_h;
    write_handler_t shadow_h;
    const char *read_d;
    const char *write_d;
};

// Contiguous guest-to-host extent for instruction/data range caches.
// base and len are 256-byte aligned; len == 0 means uncacheable / empty.
struct ReadRange {
    const uint8_t *ptr = nullptr; // host pointer for guest address `base`
    uint32_t base = 0;
    uint32_t len = 0;
};

class NClock;

class MMU {
    protected:
        //cpu_state *cpu;
        int num_pages = 0;
        // One array per field. A read loads read_p[page] (stride 8).
        uint8_t **read_p = nullptr;
        uint8_t **write_p = nullptr;
        read_handler_t *read_h = nullptr;
        write_handler_t *write_h = nullptr;
        write_handler_t *shadow_h = nullptr;
        const char **read_d = nullptr;
        const char **write_d = nullptr;
        uint8_t floating_bus_val = 0xEE;
        uint32_t page_size = 0;
        uint32_t page_size_bits = 0;
        uint32_t page_size_mask = 0;
        uint32_t read_map_epoch = 1;

        static bool read_ptr_contiguous(const uint8_t *p, const uint8_t *p0,
                                        uint32_t q, uint32_t page, uint32_t stride) {
            if (p == nullptr) return false;
            const uintptr_t pu = reinterpret_cast<uintptr_t>(p);
            const uintptr_t p0u = reinterpret_cast<uintptr_t>(p0);
            if (q >= page) {
                return pu == p0u + static_cast<uintptr_t>(q - page) * stride;
            }
            return p0u == pu + static_cast<uintptr_t>(page - q) * stride;
        }

        /* static constexpr uint32_t PAGE_SIZE_BITS = __builtin_ctz(PAGE_SIZE);
        static constexpr uint32_t PAGE_MASK = PAGE_SIZE - 1; */
            
/**
 * MMU provides the memory management interface for the CPU.
 * 
 * Any memory space access here is "raw". It does not trigger cycles in the CPU.
 * 
 * The base implementation in MMU supports pages of type RAM, ROM, and IO. IO calls the memory_bus_read and memory_bus_write methods.
 * This is relatively generic. 
 */
    public:
        // Who reads or writes memory now (MMUAccess). HELD_CPU is the CPU in a
        // cycle that a card gives it with RDY low (dma_refresh_cpu).
        enum class accessor_t : uint8_t { CPU, HELD_CPU, CARD, DEBUGGER };

        // A slot card that watches the slot bus (slot_bus.hpp). Its observer
        // may answer an access, and it returns the time it holds RDY (Ready)
        // low, in 14.31818 MHz ticks. Add it on startup, and remove it before
        // shutdown, but not from inside an observer. The MMU that the CPU uses
        // has the observers. It needs its clock.
        using bus_observer_t = std::function<uint64_t(slot_bus_transfer_t &)>;
        void add_bus_observer(SlotType_t slot, bus_observer_t observer);
        void remove_bus_observer(SlotType_t slot);
        // An observer can let the Apple's time pass, up to this absolute
        // 14.31818 MHz tick, while it holds the current access with RDY.
        void advance_bus_hold(uint64_t ticks);
        // Called in each cycle that a card adds. The frame loop waits then.
        inline void set_held_cycle_handler(std::function<void()> handler) { held_cycle_handler = std::move(handler); }
        // Called when the CPU must stop after its instruction: a card takes the
        // bus, or it added a cycle. The instruction limit of a batch keeps it
        // clear of the next clock event, but allows only for the time that the
        // instructions take.
        inline void set_end_batch_handler(std::function<void()> handler) { end_batch_handler = std::move(handler); }
        inline void set_clock(NClock *clock) { this->clock = clock; }

        // A card takes the bus from the CPU with /DMA (Direct Memory Access).
        // The CPU stops after its instruction. Until the card deasserts /DMA,
        // its handler runs in place of each CPU instruction. A call makes one
        // or more bus cycles with the dma_ functions, and about as many as an
        // instruction. The card that has the bus keeps it. When more than one
        // card waits for the bus, the lowest slot gets it: DMA OUT of a slot is
        // DMA IN of the next one (Apple IIgs 256K schematic, part 7).
        void set_dma_handler(SlotType_t slot, std::function<void()> handler) { dma_handlers[slot] = std::move(handler); }
        void assert_dma(SlotType_t slot);
        void deassert_dma(SlotType_t slot) { dma_slots &= ~(1 << slot); dma_owner &= ~(1 << slot); }
        bool dma_asserted(SlotType_t slot) const { return dma_slots >> slot & 1; }
        inline bool dma_asserted() const { return dma_slots != 0; }

        // One bus cycle for the card that has the bus: the access and its time.
        uint8_t dma_read_memory(uint16_t address);
        void dma_write_memory(uint16_t address, uint8_t value);
        // The byte at that address for the debugger, with no bus cycle.
        uint8_t dma_peek_memory(uint16_t address);
        // One bus cycle that the card gives to the CPU, with RDY low. The CPU
        // reads its next opcode and does not use it. A 6502 needs this cycle
        // each 40 microseconds or it loses its registers.
        void dma_refresh_cpu();

        // For the CPU: one turn of the card that has the bus. The address is the
        // one that the CPU has for its next cycle.
        inline void run_dma(uint32_t address) {
            if (!dma_owner) dma_owner = dma_slots & -dma_slots;
            cpu_address = address;
            dma_handlers[__builtin_ctz(dma_owner)]();
        }

    protected:
        friend struct MMUAccess;

        struct bus_observer_entry_t {
            SlotType_t slot;
            bool has_m2b0;
            bus_observer_t observe;
            // The PH0 fall up to which it took the current access.
            uint64_t taken = 0;
        };
        std::vector<bus_observer_entry_t> bus_observers;
        accessor_t accessor = accessor_t::CPU;
        NClock *clock = nullptr;
        // The access that the observers take now, and the PH0 fall at which
        // the last card lets go of RDY.
        slot_bus_transfer_t *bus_access = nullptr;
        uint64_t bus_hold_end = 0;
        std::function<void()> held_cycle_handler;
        std::function<void()> end_batch_handler;

        // The slots that assert /DMA and the one that has the bus: a bit for each.
        uint8_t dma_slots = 0;
        uint8_t dma_owner = 0;
        uint32_t cpu_address = 0;
        std::array<std::function<void()>, NUM_SLOTS> dma_handlers;

        // Report one access to the observers before it completes. True means a
        // card answered it: value is the byte of a read, and a write is done.
        // Call it only with an observer: the callers test for one inline.
        bool observe_bus_access(uint16_t address, bool m2b0, uint8_t &value, bool read);
        void present_bus_cycle(uint64_t fall);
        uint64_t bus_cycle_start() const;
        // One more bus cycle of the access that a card holds.
        virtual void repeat_bus_cycle();
        // The address that the 16 address lines of a slot have in this machine.
        virtual uint32_t card_address(uint16_t address) const { return address; }
        uint8_t read_bus_cycle(accessor_t who, uint32_t address);
        // The clock time of a cycle on the slot bus.
        virtual void end_bus_cycle();
        // Whether the slot has the M2B0 signal.
        virtual bool slot_has_m2b0(SlotType_t slot) const { return false; }

    public:

        MMU(page_t num_pages, uint32_t page_size) {
            this->num_pages = num_pages;
            this->page_size = page_size;
            this->page_size_bits = __builtin_ctz(page_size);
            this->page_size_mask = page_size - 1;
            
            read_p = new uint8_t *[num_pages]();
            write_p = new uint8_t *[num_pages]();
            read_h = new read_handler_t[num_pages]();
            write_h = new write_handler_t[num_pages]();
            shadow_h = new write_handler_t[num_pages]();
            read_d = new const char *[num_pages]();
            write_d = new const char *[num_pages]();
        }

        virtual ~MMU() {
            delete[] read_p;
            delete[] write_p;
            delete[] read_h;
            delete[] write_h;
            delete[] shadow_h;
            delete[] read_d;
            delete[] write_d;
        }

        /** Contiguous RAM allocation, if any. Linear offsets for MAIN_RAW / MEGAII_RAW. */
        virtual uint8_t *get_memory_base() { return nullptr; }
        virtual uint32_t get_memory_size() { return 0; }
        /** Total addressable bus space covered by this MMU's page table. */
        uint32_t get_address_space_size() const { return static_cast<uint32_t>(num_pages) * page_size; }

        // Raw. Do not trigger cycles or do the IO bus stuff
        uint8_t read_raw(uint32_t address) {
            uint16_t page = address >> page_size_bits; // / GS2_PAGE_SIZE;
            uint16_t offset = address & page_size_mask; // % GS2_PAGE_SIZE;
            if (page > num_pages) return floating_bus_read();
            uint8_t *p = read_p[page];
            if (p == nullptr) return floating_bus_read();
            return p[offset];
        }

        // no writable check here, do it higher up - this needs to be able to write to 
        // memory block no matter what.
        void write_raw(uint32_t address, uint8_t value) {
            uint16_t page = address >> page_size_bits; // / GS2_PAGE_SIZE;
            uint16_t offset = address & page_size_mask; // % GS2_PAGE_SIZE;
            if (page > num_pages) return;
            if (read_p[page] == nullptr) return;
            write_p[page][offset] = value;
        }

        /* void write_raw_word(uint32_t address, uint16_t value) {
            write_raw(address, value & 0xFF);
            write_raw(address + 1, value >> 8);
        } */


        inline virtual uint8_t read(uint32_t address) {
            uint16_t page = address >> page_size_bits; // / GS2_PAGE_SIZE;
            uint16_t offset = address & page_size_mask; // % GS2_PAGE_SIZE;
            assert(page < num_pages);

            uint8_t *p = read_p[page];
            if (p != nullptr) return p[offset];
            else if (read_h[page].read != nullptr) return read_h[page].read(read_h[page].context, address);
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
        inline virtual void write(uint32_t address, uint8_t value) {
            uint16_t page = address >> page_size_bits; // / GS2_PAGE_SIZE;
            uint16_t offset = address & page_size_mask; // % GS2_PAGE_SIZE;

            assert(page < num_pages);

            // if there is a write handler, call it instead of writing directly.
            if (write_h[page].write != nullptr) write_h[page].write(write_h[page].context, address, value);
            else if (write_p[page]) write_p[page][offset] = value;

            if (shadow_h[page].write != nullptr) shadow_h[page].write(shadow_h[page].context, address, value);

            // if none of those things were set, silently do nothing.
        }

        // By default, this is the same as read.
        inline virtual uint8_t vp_read(uint32_t address) {
            return read(address);
        }

        // Monotonic generation counter bumped whenever read mappings change.
        inline uint32_t get_read_map_epoch() const { return read_map_epoch; }
        inline void invalidate_fetch_cache() { ++read_map_epoch; }

        // Contiguous host-backed read extent containing `address`, if every byte
        // in the run can be read with no side effects and default cycle timing.
        // Returns {nullptr, 0, 0} when the caller must fall back to read().
        virtual ReadRange get_read_range(uint32_t address) {
            const uint32_t page = address >> page_size_bits;
            assert(page < static_cast<uint32_t>(num_pages));
            uint8_t *p0 = read_p[page];
            if (p0 == nullptr) return {};

            uint32_t lo = page;
            uint32_t hi = page;
            uint32_t scan_lo = 0;
            uint32_t scan_hi = static_cast<uint32_t>(num_pages) - 1;
            if (page_size < 0x10000u) {
                const uint32_t pages_per_bank = 0x10000u >> page_size_bits;
                const uint32_t bank_first = page - (page % pages_per_bank);
                uint32_t bank_last = bank_first + pages_per_bank - 1;
                if (bank_last > scan_hi) bank_last = scan_hi;
                scan_lo = bank_first;
                scan_hi = bank_last;
            }

            while (lo > scan_lo) {
                uint8_t *p = read_p[lo - 1];
                if (!read_ptr_contiguous(p, p0, lo - 1, page, page_size)) break;
                --lo;
            }
            while (hi < scan_hi) {
                uint8_t *p = read_p[hi + 1];
                if (!read_ptr_contiguous(p, p0, hi + 1, page, page_size)) break;
                ++hi;
            }

            const uint32_t span = hi - lo + 1;
            const uint32_t off_in_page = address & page_size_mask;
            const uint32_t range_base = (address - off_in_page) - (page - lo) * page_size;
            const uint8_t *ptr = reinterpret_cast<const uint8_t *>(
                reinterpret_cast<uintptr_t>(p0) - static_cast<uintptr_t>(page - lo) * page_size);
            return {ptr, range_base, span * page_size};
        }

        void set_floating_bus(uint8_t val) { floating_bus_val = val; }
    
        uint8_t floating_bus_read() { return floating_bus_val; }
    

        uint8_t *get_page_base_address(page_t page) {
            return read_p[page];
        }

        void map_page_both(page_t page, uint8_t *data, const char *read_d) {
            if (page > num_pages) {
                return;
            }
            read_p[page] = data;
            write_p[page] = data;
            read_h[page] = {nullptr, nullptr};
            write_h[page] = {nullptr, nullptr};
            this->read_d[page] = read_d;
            write_d[page] = read_d;
            ++read_map_epoch;
        }

        // map page to read only
        void map_page_read_only(page_t page, uint8_t *data, const char *read_d) {
            if (page > num_pages) {
                return;
            }
            read_p[page] = data;
            write_p[page] = nullptr;
            this->read_d[page] = read_d;
            write_d[page] = nullptr;
            ++read_map_epoch;
        }

        void map_page_read(page_t page, uint8_t *data, const char *read_d) {
            if (page > num_pages) {
                return;
            }
            read_p[page] = data;
            this->read_d[page] = read_d;
            ++read_map_epoch;
        }

        void map_page_write(page_t page, uint8_t *data, const char *write_d) {
            if (page > num_pages) {
                return;
            }
            write_p[page] = data;
            this->write_d[page] = write_d;
        }

        // Pages [lo, hi] map to consecutive page_size blocks. base is the pointer
        // for page lo (not for page 0). A null base is stored as-is on every page.
        void map_range_read(page_t lo, page_t hi, uint8_t *base, const char *read_d) {
            if (lo > hi) {
                return;
            }
            for (page_t page = lo; page <= hi; page++) {
                uint8_t *ptr = base == nullptr ? nullptr : base + (page - lo) * page_size;
                map_page_read(page, ptr, read_d);
            }
        }

        void map_range_write(page_t lo, page_t hi, uint8_t *base, const char *write_d) {
            if (lo > hi) {
                return;
            }
            for (page_t page = lo; page <= hi; page++) {
                uint8_t *ptr = base == nullptr ? nullptr : base + (page - lo) * page_size;
                map_page_write(page, ptr, write_d);
            }
        }

        void set_page_shadow(page_t page, write_handler_t handler) {
            shadow_h[page] = handler;
        }

        void set_page_read_h(page_t page, read_handler_t handler, const char *read_d) {
            read_h[page] = handler;
            this->read_d[page] = read_d;
            ++read_map_epoch;
        }

        void set_page_write_h(page_t page, write_handler_t handler, const char *write_d) {
            write_h[page] = handler;
            this->write_d[page] = write_d;
        }

        void dump_page_table(page_t start_page, page_t end_page) {

            printf("Page                        R-Ptr            W-Ptr              read_h   (    context     )        write_h  (     context    )        S-Handler(     context    )\n");
            printf("-------------------------------------------------------------------------------------------------------------------------------------------------------------\n");
            for (int i = start_page ; i <= end_page ; i++) {
                printf("%02X (%8s %8s): %16p %16p %16p(%16p) %16p(%16p) %16p(%16p)\n", 
                    i, 
                    read_d[i], write_d[i],
                    read_p[i],
                    write_p[i], 
                    read_h[i].read, read_h[i].context,
                    write_h[i].write, write_h[i].context,
                    shadow_h[i].write, shadow_h[i].context
                );
            }
        }

        void debug_output_page(DebugFormatter *f, page_t page, bool header = false) {
            if (header) {
                f->addLine("Page                        R-Ptr            W-Ptr              read_h   (    context     )        write_h  (     context    )        S-Handler(     context    )\n");
                f->addLine("-------------------------------------------------------------------------------------------------------------------------------------------------------------\n");
            }
            f->addLine("%02X (%8s %8s): %16p %16p %16p(%16p) %16p(%16p) %16p(%16p)\n", 
                page, 
                read_d[page], write_d[page],
                read_p[page],
                write_p[page], 
                read_h[page].read, read_h[page].context,
                write_h[page].write, write_h[page].context,
                shadow_h[page].write, shadow_h[page].context
            );
        }

        void dump_page_table() {
            dump_page_table(0, num_pages - 1);
        }

        void dump_page(page_t page) {
            printf("Page %02X:\n", page);
            for (int i = 0; i < page_size; i++) {
                printf("%02X ", read((page << 8) | i) );
                if (i % 16 == 15) printf("\n"); // 16 bytes per line
            }
            printf("\n");
        }

        virtual void reset(bool cold_start = false) {
            // do nothing.
        }

        // IIgs C029: aux $2000–$9FFF is linearized (bit 6) or SHR is on (bit 7).
        // Default false so IIe/II+ and test apps need no MMU_IIgs RTTI.
        virtual bool is_aux_linear() { return false; }

        // IIgs Mega II (display RAM for banks $E0/$E1). Null on II/IIe so
        // debugger/tests need no dynamic_cast / MMU_IIgs typeinfo.
        virtual MMU *get_megaii_mmu() { return nullptr; }

        const char *get_read_d(page_t page) {
            return read_d[page];
        }

        const char *get_write_d(page_t page) {
            return write_d[page];
        }

        void get_page_table_entry(page_t page, page_table_entry_t *pte) {
            pte->read_p = read_p[page];
            pte->write_p = write_p[page];
            pte->read_h = read_h[page];
            pte->write_h = write_h[page];
            pte->shadow_h = shadow_h[page];
            pte->read_d = read_d[page];
            pte->write_d = write_d[page];
        }

        void set_page_table_entry(page_t page, page_table_entry_t *pte) {
            read_p[page] = pte->read_p;
            write_p[page] = pte->write_p;
            read_h[page] = pte->read_h;
            write_h[page] = pte->write_h;
            shadow_h[page] = pte->shadow_h;
            read_d[page] = pte->read_d;
            write_d[page] = pte->write_d;
            ++read_map_epoch;
        }

};

// Tell the MMU who makes the memory accesses of one scope, when it is not the
// CPU. What a card does for the debugger stays the debugger's.
struct MMUAccess {
    MMU *mmu;
    MMU::accessor_t previous;
    MMUAccess(MMU *mmu, MMU::accessor_t who) : mmu(mmu), previous(mmu ? mmu->accessor : who) {
        if (mmu && previous != MMU::accessor_t::DEBUGGER) mmu->accessor = who;
    }
    ~MMUAccess() {
        if (mmu) mmu->accessor = previous;
    }
    MMUAccess(const MMUAccess &) = delete;
    MMUAccess &operator=(const MMUAccess &) = delete;
};
