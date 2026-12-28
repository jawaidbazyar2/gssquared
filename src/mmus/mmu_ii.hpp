#pragma once

#include "gs2.hpp"
#include "mmu.hpp"
#include "mmu_ii.hpp"


class NClock;

struct C8XX_handler_t {
    void (*handler)(void *context, SlotType_t slot);
    void *context;
};

class MMU_II : public MMU {
    protected:
        int ram_pages;
        uint32_t ram_size_ = 0;
        uint8_t *main_ram = nullptr;
        //uint8_t *main_io_4 = nullptr;
        uint8_t *main_rom_D0 = nullptr;

        read_handler_pair_t C0xx_memory_read_handlers[C0X0_SIZE] = { {nullptr, nullptr}, {nullptr, nullptr} };          // Table of memory read handlers
        write_handler_pair_t C0xx_memory_write_handlers[C0X0_SIZE] = { {nullptr, nullptr}, {nullptr, nullptr} };        // Table of memory write handlers
        /** When set, the second $C0xx read handler replaces the bus value instead of OR-ing. */
        bool C0xx_read_slot1_replaces[C0X0_SIZE] = {};

        int8_t C8xx_slot;
        C8XX_handler_t C8xx_handlers[8] = {nullptr};
        page_table_entry_t slot_rom_ptable[15]; // handle C1-CF

        virtual void power_on_randomize(uint8_t *ram, int ram_size);

        // Bus time for a slot card's observer, where the CPU uses this MMU.
        NClock *clock = nullptr;
        // The CPU's write while a card holds it with RDY.
        uint16_t held_write_address = 0;
        uint8_t held_write_data = 0;
        bool held_write_active = false;
        bool observe_bus_access(uint16_t address, uint8_t &value, bool read);
        uint64_t bus_cycle_start() const;
        
    public:
        bool f_intcxrom = false;

        MMU_II(int page_table_size, int ram_amount, uint8_t *rom_pointer);
        MMU_II();
        virtual ~MMU_II();
        uint8_t read(uint32_t address) override;
        void write(uint32_t address, uint8_t value) override;
        void set_clock(NClock *clock) { this->clock = clock; }
        void advance_bus_hold(uint64_t ticks) override;
        ReadRange get_read_range(uint32_t address) override {
            // A slot card's observer sees each bus cycle, so no read may
            // bypass read().
            if (!bus_observers.empty()) return {};
            const uint32_t page = (address >> 8) & 0xFFu;
            if ((page & 0xF0u) == 0xC0u) return {};
            uint8_t *p0 = read_p[page];
            if (p0 == nullptr) return {};

            uint32_t lo = page;
            uint32_t hi = page;
            auto eligible = [&](uint32_t q) -> uint8_t * {
                if ((q & 0xF0u) == 0xC0u) return nullptr;
                return read_p[q];
            };
            while (lo > 0) {
                uint8_t *p = eligible(lo - 1);
                if (!read_ptr_contiguous(p, p0, lo - 1, page, 256u)) break;
                --lo;
            }
            while (hi < 0xFFu) {
                uint8_t *p = eligible(hi + 1);
                if (!read_ptr_contiguous(p, p0, hi + 1, page, 256u)) break;
                ++hi;
            }
            const uint32_t base = (address & 0xFF0000u) | (lo << 8);
            const uint32_t len = (hi - lo + 1) << 8;
            const uint8_t *ptr = reinterpret_cast<const uint8_t *>(
                reinterpret_cast<uintptr_t>(p0) - static_cast<uintptr_t>(page - lo) * 256u);
            return {ptr, base, len};
        }
        
        virtual void set_C8xx_handler(SlotType_t slot, void (*handler)(void *context, SlotType_t slot), void *context);
        virtual void set_C0XX_read_handler(uint16_t address, read_handler_t handler);
        virtual void set_C0XX_write_handler(uint16_t address, write_handler_t handler);
        /** Second read handler at this $C0xx address drives the whole data bus. */
        virtual void set_C0XX_read_replaces(uint16_t address);
/*         virtual void get_C0XX_read_handler(uint16_t address, read_handler_t &handler);
        virtual void get_C0XX_write_handler(uint16_t address, write_handler_t &handler); */
        
        virtual void call_C8xx_handler(SlotType_t slot);
        virtual uint8_t *get_rom_base();
        uint8_t *get_memory_base() override { return main_ram; }
        uint32_t get_memory_size() override { return ram_size_; }
        virtual void init_map();
        virtual void set_default_C8xx_map();
        virtual void set_slot_rom(SlotType_t slot, uint8_t *rom, const char *name);
        virtual int get_C8xx_slot() { return C8xx_slot; };
        virtual void reset(bool cold_start = false) override;
        virtual void dump_C0XX_handlers();
        /* Handlers for "Slot ROM" area C1 - CF */
        virtual void compose_c1cf();
        virtual void map_c1cf_page_both(uint8_t page, uint8_t *data, const char *read_d);
        virtual void map_c1cf_page_read_only(page_t page, uint8_t *data, const char *read_d);
        virtual void map_c1cf_page_read_h(page_t page, read_handler_t handler, const char *read_d);
        virtual void map_c1cf_page_write_h(page_t page, write_handler_t handler, const char *write_d);
};

