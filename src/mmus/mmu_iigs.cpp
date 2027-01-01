#include "mmu_iigs.hpp"
#include "NClock.hpp"
#include "devices/languagecard/languagecard.hpp"
#include "mmus/mmu.hpp"
#include "memoryspecs.hpp"

#include <cstring>

// Show an access on the Mega II bus to the slot cards, except those that the
// slots can't see. $C035-$C037 and, for reads, $C02D, $C068 and the ROM at
// $C071-$C07F are in the FPI (Fast Processor Interface), which keeps /M2SEL
// high for them (Apple IIgs Technical Note 68, "The Mega II Select Signal").
bool MMU_IIgs::report_megaii_access(uint32_t address, uint8_t &value, bool read) {
    const uint16_t a = address;
    if (a == 0xc035 || a == 0xc036 || a == 0xc037) return false;
    if (read && (a == 0xc02d || a == 0xc068 || (a >= 0xc071 && a <= 0xc07f))) return false;
    if (read) value = megaii->floating_bus_read();
    const bool driven = observe_bus_access(address, value, read);
    // Time of this access is added later by the CPU core, as a slow cycle. A
    // hold leaves the cycle type at fast, so set it again.
    set_next_cycle_type(CYCLE_TYPE_SYNC);
    return driven;
}

// These two routines create static lookup tables for shadow memory, and aux-mapping.

// shadow_mask is one entry per 1K of the low 17 address bits. or_mask enables
// the slot when any listed inhibit is clear. and_mask enables it only when
// every listed inhibit is clear. Odd hi-res needs both: the page bit and
// AUXHGR are an AND, and that term is OR'd with SHR.
void MMU_IIgs::fill_shadow_mask() {
    std::memset(shadow_mask, 0, sizeof(shadow_mask));
    shadow_mask[1].or_mask = SHADOW_INH_TEXT1;
    shadow_mask[65].or_mask = SHADOW_INH_TEXT1;
    if (is_rom03) {
        shadow_mask[2].or_mask = SHADOW_INH_TEXT2;
        shadow_mask[66].or_mask = SHADOW_INH_TEXT2;
    }
    for (int slot = 8; slot <= 15; slot++) {
        shadow_mask[slot].or_mask = SHADOW_INH_HGR1;
    }
    for (int slot = 16; slot <= 23; slot++) {
        shadow_mask[slot].or_mask = SHADOW_INH_HGR2;
    }
    for (int slot = 72; slot <= 79; slot++) {
        shadow_mask[slot].or_mask = SHADOW_INH_SHR;
        shadow_mask[slot].and_mask = static_cast<uint8_t>(SHADOW_INH_HGR1 | SHADOW_INH_AUXHGR);
    }
    for (int slot = 80; slot <= 87; slot++) {
        shadow_mask[slot].or_mask = SHADOW_INH_SHR;
        shadow_mask[slot].and_mask = static_cast<uint8_t>(SHADOW_INH_HGR2 | SHADOW_INH_AUXHGR);
    }
    for (int slot = 88; slot <= 103; slot++) {
        shadow_mask[slot].or_mask = SHADOW_INH_SHR;
    }
}

// aux_region is used to quickly determine which memory pages (256-byte units) are
// currently mapped to aux bank. The index is packed read or write flag bits.
void MMU_IIgs::fill_aux_region() {
    constexpr uint8_t kZp = 0x01;
    constexpr uint8_t kText = 0x02;
    constexpr uint8_t kHires = 0x04;
    constexpr uint8_t kAll = 0x08;

    std::memset(aux_region, 0, sizeof(aux_region));
    aux_region[0x00] = kZp;
    aux_region[0x01] = kZp;
    for (int page = 0xC0; page <= 0xFF; page++) aux_region[page] = kZp;
    for (int page = 0x04; page <= 0x07; page++) aux_region[page] = kText;
    for (int page = 0x20; page <= 0x3F; page++) aux_region[page] = kHires;
    aux_region[0x02] = kAll;
    aux_region[0x03] = kAll;
    for (int page = 0x08; page <= 0x1F; page++) aux_region[page] = kAll;
    for (int page = 0x40; page <= 0xBF; page++) aux_region[page] = kAll;
}

uint8_t float_area_read(void *context, uint32_t address) {
    if (DEBUG(DEBUG_MMUGS)) printf("Float area read at address %06X\n", address);
    return address >> 16 ;
}

inline uint8_t mega_bus_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_SYNC);

    mmu_iigs->detect_slot_motor(address);
    uint8_t value;
    if (mmu_iigs->observe_megaii_access(address, value, true)) return value;
    return mmu_iigs->megaii->read(address & 0xFFFF);
}

inline void mega_bus_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_SYNC);

    mmu_iigs->detect_slot_motor(address);
    if (mmu_iigs->observe_megaii_access(address, value, false)) return;
    mmu_iigs->megaii->write(address & 0xFFFF, value);
}

/* Bank E1 read/write */

inline uint8_t bank_e1_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    if ((address & 0xF000) == 0xC000) return mega_bus_read(context, address);
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_SYNC);

    uint8_t value;
    if (mmu_iigs->observe_megaii_access(address, value, true)) return value;
    if (!mmu_iigs->is_bank_latch()) {
        return mmu_iigs->megaii->read(address & 0xFFFF);
    } else 
    {
        uint16_t a16 = (uint16_t)address;
        /* $FF ROM overlays the LC window here just as it does in bank $E0; verified
           against a real ROM 01. Cycle type stays SYNC - whether the FPI serves this
           as a fast ROM cycle instead is unverified. */
        if (a16 >= 0xD000 && !mmu_iigs->is_lc_read_enable()) {
            return mmu_iigs->read_mega_rom(a16);
        }
        uint8_t *ram = mmu_iigs->megaii->get_memory_base();
        return ram[mmu_iigs->e1_aux_index(a16)];
    }
}

inline void bank_e1_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    if ((address & 0xF000) == 0xC000) return mega_bus_write(context, address, value);
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_SYNC);

    if (mmu_iigs->observe_megaii_access(address, value, false)) return;
    if (!mmu_iigs->is_bank_latch()) {
        mmu_iigs->megaii->write(address & 0xFFFF, value);
    } else 
    {
        uint16_t a16 = (uint16_t)address;
        if (a16 >= 0xD000 && !mmu_iigs->is_lc_write_enable()) return; // LC write protected
        uint8_t *ram = mmu_iigs->megaii->get_memory_base();
        ram[mmu_iigs->e1_aux_index(a16)] = value;
    }
}

inline void MMU_IIgs::set_intcxrom(bool value) {
    megaii->set_intcxrom(value);
    g_intcxrom = value;
}

void MMU_IIgs::write_c0xx(uint16_t address, uint8_t value) {

    switch (address) {
        case 0xC000: g_80store = false; break;
        case 0xC001: g_80store = true; break;
        case 0xC002: g_ramrd = false; break;
        case 0xC003: g_ramrd = true; break;
        case 0xC004: g_ramwrt = false; break;
        case 0xC005: g_ramwrt = true; break;
        case 0xC008: g_altzp = false; break;
        case 0xC009: g_altzp = true; break;
        case 0xC029: reg_new_video = static_cast<uint8_t>(value & 0xE1); break;
        case 0xC006: // INTCXROMOFF
            set_intcxrom(false);
            /* // enable slot ROM in pages $C1 - $CF
            megaii->f_intcxrom = false;
            megaii->compose_c1cf();
            megaii->set_default_C8xx_map(); // TODO: is this right?  https://zellyn.com/a2audit/v0/#e000b
            //printf("IIe Memory: INTCXROMOFF\n"); */
            break;
        case 0xC007: // INTCXROMON
            set_intcxrom(true);
/*             // enable main ROM in pages $C1 - $CF
            megaii->f_intcxrom = true;
            megaii->compose_c1cf();
            //printf("IIe Memory: INTCXROMON\n"); */
            break;
        case 0xC00A: // SLOTC3ROM
            megaii->set_slotc3rom(false);
            break;
        case 0xC00B: // SLOTC3ROM
            megaii->set_slotc3rom(true);
            break;
        case 0xC054: g_page2 = false;  break;
        case 0xC055: g_page2 = true;  break;
        case 0xC056: g_hires = false;  break;
        case 0xC057: g_hires = true;  break;
        default:
            assert(false && "MMU_IIgs: Unhandled C0XX write");
    }
    megaii_compose_map();
    if (DEBUG(DEBUG_MMUGS)) printf("Reg Write: %04X: %02X\n", address, value);
}

inline uint8_t MMU_IIgs::read_c0xx(uint16_t address) {
    uint8_t retval = megaii->floating_bus_read();
    switch (address) {
        case 0xC054: g_page2 = false; /* Call Display; */; break;
        case 0xC055: g_page2 = true; /* Call Display; */; break;
        case 0xC056: g_hires = false; /* Call Display; */; break;
        case 0xC057: g_hires = true; /* Call Display; */; break;
        case 0xC029: retval = static_cast<uint8_t>(reg_new_video & 0xE1); break;
        default:
            assert(false && "MMU_IIgs: Unhandled C0XX read");
    }
    megaii_compose_map();
    return retval;
}

// $C028 toggles ROMBANK. Read and write both count; the data byte does not.
uint8_t read_c028(void *context, uint32_t address) {
    (void)address;
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->toggle_rombank();
    return mmu_iigs->megaii->floating_bus_read();
}

void write_c028(void *context, uint32_t address, uint8_t value) {
    (void)address;
    (void)value;
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->toggle_rombank();
}

uint8_t read_c068(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    return mmu_iigs->state_register();
}

/* 
   TODO: GuS optimized this by checking bits old vs new and only calling remapper functions if necessary.
*/
void write_c068(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_state_register(value);
    mmu_iigs->set_intcxrom((value & 0x01) ? true : false);
    //mmu_iigs->set_lc_bank1(((value & 0x04) != 0) ? false : true); // "if this bit is 1, lc ram bank 2 is selected" inverting sense (GS hw Ref is backwards)
    //mmu_iigs->set_lc_read_enable((value & 0x08) ? false : true); // If bit 3 is set, we need to update the LC read enable flag also.
    mmu_iigs->megaii_compose_map();
    mmu_iigs->bsr_map_memory();
    
    // also set PAGE2 display in video scanner
    if (value & 0x40) {
        mmu_iigs->megaii->write(0xC055, 0x00);
        mmu_iigs->set_page2(true);
    } else {
        mmu_iigs->megaii->write(0xC054, 0x00);
        mmu_iigs->set_page2(false);
    }
   /*  if (value & 0x80) { // ALTZP - not needed, megaii_compose_map() does this for us.
        mmu_iigs->megaii->write(0xC009,0x01);
    } else {
        mmu_iigs->megaii->write(0xC008,0x00);
    } */

}

void MMU_IIgs::set_slot_register(uint8_t value) {
    // store here
    reg_slot = value;
    if (DEBUG(DEBUG_MMUGS)) printf("setting slot register: %02X\n", value);
    // also update the megaii slot register.
    megaii->set_slot_register(value);
    //megaii->compose_c1cf(); // redundant since megaii->set_slot_register() does this.
}

// "Bit 3,0 must 0"
void write_c02d(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_slot_register(static_cast<uint8_t>(value & 0xF6));
}

uint8_t read_c02d(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    return (static_cast<uint8_t>(mmu_iigs->get_slot_register() & 0xF6));
}

// read/write handlers for C0XX registers as handed to the MegaII.
inline uint8_t megaii_c0xx_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    return mmu_iigs->read_c0xx(address);
}

inline void megaii_c0xx_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->write_c0xx(address, value);
}


void MMU_IIgs::megaii_compose_map() {
    const char *TAG_MAIN = "MAIN";
    const char *TAG_ALT = "AUX";
    
    //update_display_flags(iiememory_d);
    
    bool n_zp; 
    bool n_text1_r;
    bool n_text1_w;
    bool n_hires1_r;
    bool n_hires1_w;
    bool n_all_r;
    bool n_all_w;

    n_zp = g_altzp;
    n_all_r = g_ramrd;
    n_all_w = g_ramwrt;
    if (g_80store) {
        if (g_hires) {
            n_text1_r = g_page2;
            n_text1_w = g_page2;
            n_hires1_r = g_page2;
            n_hires1_w = g_page2;
        } else {
            n_text1_r = g_page2;
            n_text1_w = g_page2;
            n_hires1_r = g_ramrd;
            n_hires1_w = g_ramwrt;
        }
    } else { // 80STORE OFF
        n_text1_r = g_ramrd;
        n_text1_w = g_ramwrt;
        n_hires1_r = g_ramrd;
        n_hires1_w = g_ramwrt;
    }

    uint8_t *memory_base = megaii->get_memory_base();

    if (n_zp != m_zp) { // this is both read and write.
        // change $00, $01, $D0 - $FF
        uint32_t altoffset = n_zp ? 0x1'0000 : 0x0'0000;

        megaii->map_page_read(0x00, memory_base + altoffset + 0x0000, n_zp ? TAG_ALT : TAG_MAIN);
        megaii->map_page_write(0x00, memory_base + altoffset + 0x0000, n_zp ? TAG_ALT : TAG_MAIN);
        megaii->map_page_read(0x01, memory_base + altoffset + 0x0100, n_zp ? TAG_ALT : TAG_MAIN);
        megaii->map_page_write(0x01, memory_base + altoffset + 0x0100, n_zp ? TAG_ALT : TAG_MAIN);

        /* ALTZP moves the LC window too, so $D0-$FF has to be recomposed. Without
           this, $C008/$C009 left those pages on whichever bank the last $C08x or
           $C068 access selected, and a stale aux mapping made $E0's LC alias $E1's. */
        bsr_map_memory();
    }
    // Publish the same Mega II PTEs in contiguous runs. The subordinate
    // MMU has no CPU-facing map of its own.
    auto publish = [&](bool write, bool aux, page_t lo, page_t hi) {
        auto *base = memory_base + (aux ? 0x10000 : 0) + lo * GS2_PAGE_SIZE;
        const char *tag = aux ? TAG_ALT : TAG_MAIN;
        if (write) megaii->map_range_write(lo, hi, base, tag);
        else megaii->map_range_read(lo, hi, base, tag);
    };
    if (n_text1_r != m_text1_r) publish(false, n_text1_r, 0x04, 0x07);
    if (n_text1_w != m_text1_w) publish(true, n_text1_w, 0x04, 0x07);
    if (n_hires1_r != m_hires1_r) publish(false, n_hires1_r, 0x20, 0x3f);
    if (n_hires1_w != m_hires1_w) publish(true, n_hires1_w, 0x20, 0x3f);
    if (n_all_r != m_all_r) {
        publish(false, n_all_r, 0x02, 0x03);
        publish(false, n_all_r, 0x08, 0x1f);
        publish(false, n_all_r, 0x40, 0xbf);
    }
    if (n_all_w != m_all_w) {
        publish(true, n_all_w, 0x02, 0x03);
        publish(true, n_all_w, 0x08, 0x1f);
        publish(true, n_all_w, 0x40, 0xbf);
    }

    // update the "current memory map state" flags.
    m_zp = n_zp;
    m_text1_r = n_text1_r;
    m_text1_w = n_text1_w;
    m_hires1_r = n_hires1_r;
    m_hires1_w = n_hires1_w;
    m_all_r = n_all_r;
    m_all_w = n_all_w;

    // Absolute, not a delta. n_* already resolved 80STORE / PAGE2 / HIRES.
    constexpr uint8_t kZp = 0x01;
    constexpr uint8_t kText = 0x02;
    constexpr uint8_t kHires = 0x04;
    constexpr uint8_t kAll = 0x08;
    auto pack = [](bool zp, bool text, bool hires, bool all) -> uint8_t {
        return static_cast<uint8_t>((zp ? kZp : 0) | (text ? kText : 0) | (hires ? kHires : 0) | (all ? kAll : 0));
    };
    const uint8_t new_aux_read = pack(n_zp, n_text1_r, n_hires1_r, n_all_r);
    if (new_aux_read != aux_read_flags) {
        aux_read_flags = new_aux_read;
        invalidate_fetch_cache();
    }
    aux_write_flags = pack(n_zp, n_text1_w, n_hires1_w, n_all_w);
    select_fast_rows();
}

void MMU_IIgs::bsr_map_memory() {
    select_fast_rows();

    uint32_t bankd0offset = (ll.FF_BANK_1 == 1) ? 0xD000 : 0xC000;
    uint32_t banke0offset = 0xE000;
    if (g_altzp) {
        bankd0offset += 0x1'0000; // alternate bank!
        banke0offset += 0x1'0000; // alternate bank!
    }

    //uint8_t *bank = (lc->FF_BANK_1 == 1) ? lc->ram : lc->ram + 0x1000;
    uint8_t *bankd0 = megaii->get_memory_base() + bankd0offset;
    uint8_t *banke0 = megaii->get_memory_base() + banke0offset;
    uint8_t *ff_rom = main_rom + rom_bank_ff_offset();

    const char *bank_d = (ll.FF_BANK_1 == 1) ? "LC_BANK1" : "LC_BANK2";

    /* Map D0 - DF */
    for (int i = 0; i < 16; i++) {
        if (ll.FF_READ_ENABLE) {
            megaii->map_page_read(i + 0xD0, bankd0 + (i*GS2_PAGE_SIZE), bank_d);
        } else { // reads == READ_ROM
            const uint16_t rom_addr = mega_rom_offset(static_cast<uint16_t>(0xD000 + i * GS2_PAGE_SIZE));
            megaii->map_page_read(i + 0xD0, ff_rom + rom_addr, "SYS_ROM");
        }

        if (!ll._FF_WRITE_ENABLE) {
            megaii->map_page_write(i+0xD0, bankd0 + (i*GS2_PAGE_SIZE), bank_d);

        } else { // writes == WRITE_NONE - set it to the ROM and can_write = 0
            megaii->map_page_write(i+0xD0, nullptr, "NONE"); // much simpler actually.. no write enable means null write pointer.
        }
    }

    /* Map E0 - FF */
    for (int i = 0; i < 32; i++) {
        if (ll.FF_READ_ENABLE) {
            megaii->map_page_read(i+0xE0, banke0 + (i * GS2_PAGE_SIZE), "LC RAM");

        } else { // reads == READ_ROM
            const uint16_t rom_addr = mega_rom_offset(static_cast<uint16_t>(0xE000 + i * GS2_PAGE_SIZE));
            megaii->map_page_read(i+0xE0, ff_rom + rom_addr, "SYS_ROM");
        }

        if (!ll._FF_WRITE_ENABLE) {
            megaii->map_page_write(i+0xE0, banke0 + (i * GS2_PAGE_SIZE), "LC RAM");
        } else { // writes == WRITE_NONE - set it to the ROM and can_write = 0
            megaii->map_page_write(i+0xE0, nullptr, "NONE"); // much simpler actually.. no write enable means null write pointer.
        }
    }

    invalidate_fetch_cache();

    /* if (DEBUG(DEBUG_LANGCARD)) {
        lc->mmu->dump_page_table(0xD0, 0xD0);
        lc->mmu->dump_page_table(0xE0, 0xE0);
    } */
}

uint8_t g_bsr_read_C0xx(void *context, uint32_t address) {
    MMU_IIgs *lc = (MMU_IIgs *)context;

    //if (DEBUG(DEBUG_LANGCARD)) printf("languagecard read %04X ", address);

    lc->ll.read(address);
    lc->set_lc_bank1(lc->ll.FF_BANK_1); // sync back to state reg
    lc->set_lc_read_enable(lc->ll.FF_READ_ENABLE);
    lc->bsr_map_memory();
    return lc->megaii->floating_bus_read();
}


void gs_bsr_write_C0xx(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *lc = (MMU_IIgs *)context;

    //if (DEBUG(DEBUG_LANGCARD)) printf("languagecard write %04X value: %02X\n", address, value);
    
    lc->ll.write(address);
    lc->set_lc_bank1(lc->ll.FF_BANK_1); // sync back to state reg
    lc->set_lc_read_enable(lc->ll.FF_READ_ENABLE);
    lc->bsr_map_memory();

}

uint8_t gs_bsr_read_C01x(void *context, uint32_t address) {
    MMU_IIgs *lc = (MMU_IIgs *)context;

    if (DEBUG(DEBUG_MMUGS)) printf("gs_bsr_read_C01x %04X \n", address);
    uint8_t fl = 0x00;
    switch (address & 0xF) {
        case 0x1: /* C011 */ fl = (lc->is_lc_bank1() == 0) ? 0x80 : 0x00; break;
        case 0x2: /* C012 */ fl = (lc->is_lc_read_enable() != 0) ? 0x80 : 0x00; break;
        case 0x3: /* C013 */ fl = (lc->state_register() & 0x20) ? 0x80 : 0x00; break;
        case 0x4: /* C014 */ fl = (lc->state_register() & 0x10) ? 0x80 : 0x00; break;
        case 0x5: /* C015 */ fl = (lc->state_register() & 0x01) ? 0x80 : 0x00; break;
        case 0x6: /* C016 */ fl = (lc->state_register() & 0x80) ? 0x80 : 0x00; break;
        case 0x7: /* C017 */ fl = lc->is_slotc3rom() ? 0x80 : 0x00; break;
        case 0x8: /* C018 */ fl = lc->is_80store() ? 0x80 : 0x00; break;

        // TODO: this is a weird place to have these. They don't affect memory map.
        case 0xA: /* C01A */ fl = lc->is_text() ? 0x80 : 0x00; break;
        case 0xB: /* C01B */ fl = lc->is_mixed() ? 0x80 : 0x00; break;

        /* These do affect memory map. */
        case 0xC: /* C01C */ fl = lc->is_page2() ? 0x80 : 0x00; break;
        case 0xD: /* C01D */ fl = lc->is_hires() ? 0x80 : 0x00; break;
    }
    
    /* KeyboardMessage *keymsg = (KeyboardMessage *)lc->mbus->read(MESSAGE_TYPE_KEYBOARD);
    uint8_t kbv = (keymsg ? keymsg->mk->last_key_val : 0xEE) & 0x7F;
    return kbv | fl; */
    return fl;
}

/*
TODO: need to add: c015, c016, c017, c018, c01a, c01b, c01c, c01d 
*/


// set shadow register
void c035_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    mmu_iigs->set_shadow_register(value);
}

uint8_t c035_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    return mmu_iigs->shadow_register();
}

uint8_t c036_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    return mmu_iigs->speed_register();
}

// set speed register
void c036_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    mmu_iigs->set_speed_register(value);
    mmu_iigs->set_ram_shadow_banks();
}

uint8_t c037_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    return mmu_iigs->get_dma_bank_register();
}

void c037_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    mmu_iigs->set_dma_bank_register(value);
}

/*
IIe Memory Mapping for Main/AUX:
    | 7 | ALTZP | 1 = ZP, Stack, LC are in Main; 0 = in Aux |
    | 6 | PAGE2 | 1 = Text Page 2 Selected |
    | 5 | RAMRD | 1 = Aux RAM is read-enabled |
    | 4 | RAMWRT | 1 = aux RAM is write-enabled |
    |   | 80STORE | 1 = 80-store is active (PAGE2 controls Main vs Aux) |
*/

/* uint32_t MMU_IIgs::calc_aux_write(uint32_t address) {
    uint32_t page = (address & 0xFF00) >> 8;
    if ((page >= 0x04 && page <= 0x07) && ((g_80store && g_page2) || (!g_80store && g_ramwrt))) return 0x1'0000;
    if ((page >= 0x20 && page <= 0x3F) && ((g_80store && g_page2  && g_hires) || (!g_80store && g_ramwrt))) return 0x1'0000;
    // we know at this point we were not originally C0 IO space. so.. 
    if (((page >= 0x00 && page <= 0x01) || (page >= 0xC0 && page <= 0xFF)) && (g_altzp)) return 0x1'0000;
    if ((page >= 0x02 && page <= 0xBF) && (g_ramwrt)) return 0x1'0000;
    return 0x0'0000;
}

uint32_t MMU_IIgs::calc_aux_read(uint32_t address) {
    uint32_t page = (address & 0xFF00) >> 8;
    if ((page >= 0x04 && page <= 0x07) && ((g_80store && g_page2) || (!g_80store && g_ramrd))) return 0x1'0000;
    if ((page >= 0x20 && page <= 0x3F) && ((g_80store && g_page2  && g_hires) || (!g_80store && g_ramrd ))) return 0x1'0000;
    //if (((page >= 0x00 && page <= 0x01) || (page >= 0xD0 && page <= 0xFF)) && (g_altzp || g_lcbnk2)) return 0x1'0000;
    // we know at this point we were not originally C0 IO space. so.. 
    if (((page >= 0x00 && page <= 0x01) || (page >= 0xC0 && page <= 0xFF)) && (g_altzp)) return 0x1'0000;
    //if (g_ramrd) return 0x1'0000;
    if ((page >= 0x02 && page <= 0xBF) && (g_ramrd)) return 0x1'0000;
    return 0x0'0000;
} */

/* Any ram bank that has shadowing enabled of any kind comes through here. */
uint8_t bank_shadow_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;

    uint32_t page = (address & 0xFF00) >> 8;

    // if IOLC is "shadowed" and it's an I/O location, send write down to Megaii.
    if ( mmu_iigs->is_iolc_shadowed() && (page >= 0xC0 && page <= 0xCF)) {
        return mega_bus_read(context, address);
    }
    
    // if IOLC is "shadowed" (enabled) and it's a language card location, map the address.
    if (mmu_iigs->is_iolc_shadowed() && (page >= 0xD0 && page <= 0xFF)) {
        
        if (mmu_iigs->is_lc_read_enable()) { // ram
            if (!mmu_iigs->is_lc_bank1()) {
                if (page >= 0xD0 && page <= 0xDF) address -= 0x1000; // bank 2 lives at $C000
            }
        } else {
            //uint8_t *addr;
            // rom
            mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM); // even though it's in "LC" area it's ROM. 
            if (DEBUG(DEBUG_MMUGS)) printf("Read: ROM Effective address: %06X\n", address);
            return mmu_iigs->read_mega_rom(static_cast<uint16_t>(address));
        }
    }
    // we know at this point we were not originally C0 IO space. so.. 

    address += mmu_iigs->calc_aux_read(address);    // handle RAMRD, 80STORE, ALTZP, PAGE2, HIRES (cuz we can have this AND LC at same time)
    if (DEBUG(DEBUG_MMUGS)) printf("Read: Effective address: %06X\n", address);
    // Unpopulated banks (SPEED_SHADOW_ALL past ram_banks): float = bank number.
    if (address >= mmu_iigs->get_memory_size()) {
        return (uint8_t)(address >> 16);
    }
    return mmu_iigs->get_memory_base()[address];
}

uint8_t MMU_IIgs::read_raw(uint32_t address, uint8_t fallback) {
    const uint32_t bank = address >> 16;
    if (bank >= static_cast<uint32_t>(num_pages)) return fallback;
    if (read_p[bank]) return MMU::read_raw(address, fallback);

    // Mirror the FPI translations without touching cycle type, motor latches
    // or bus observers. Never call an arbitrary card's read handler.
    const auto read_fn = read_h[bank].read;
    const uint16_t offset = static_cast<uint16_t>(address);
    const bool io = (offset & 0xF000) == 0xC000;
    const bool shadow = read_fn == bank_shadow_read;
    const bool mega = read_fn == mega_bus_read || read_fn == bank_e1_read;
    if (!shadow && !mega) return fallback;

    if (io && (mega || is_iolc_shadowed())) {
        // The FPI serves the interrupt trampolines directly from ROM.
        // $C070 is still the paddle strobe. Respect ROMBANK without a bus read.
        if (offset >= 0xC071 && offset <= 0xC07F) return read_mega_rom(offset);
        return megaii->read_raw(offset, fallback);
    }
    if (mega) {
        if (read_fn == mega_bus_read || !is_bank_latch()) {
            return megaii->read_raw(offset, fallback);
        }
        if (offset >= 0xD000 && !is_lc_read_enable()) return read_mega_rom(offset);
        return megaii->get_memory_base()[e1_aux_index(offset)];
    }
    if (is_iolc_shadowed() && offset >= 0xD000 && !is_lc_read_enable()) {
        return read_mega_rom(offset);
    }
    const auto *page = resolve_shadow_read_page(bank, offset >> 8);
    if (!page) return fallback;
    return page[offset & 0xFF];
}

// use different routine for direct aux bank shadow
void bank_shadow_write(void *context, uint32_t address, uint8_t value) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    
    uint32_t page = (address & 0xFF00) >> 8;

    // if IOLC is "shadowed" and it's an I/O location, send write down to Megaii.
    if ( (mmu_iigs->is_iolc_shadowed()) && (page >= 0xC0 && page <= 0xCF) ) {
        return mega_bus_write(context, address, value);
    }
    
    // if IOLC is "shadowed" (enabled) and it's a language card location, map the address.
    if (mmu_iigs->is_iolc_shadowed() && (page >= 0xD0 && page <= 0xFF)) {
        
        if (mmu_iigs->is_lc_write_enable()) { // is LC RAM writable?
            if (!mmu_iigs->is_lc_bank1()) {
                if (page >= 0xD0 && page <= 0xDF) address -= 0x1000; // bank 2 lives at $C000
            }
        } else {
            // ROM - do nothing, just fall through to here.
            return; // do not write to either LC RAM since _WRITE_ENABLE=1
        }
    }

    const uint32_t cpu_address = address;   // slot cards see the address before the aux mapping
    address += mmu_iigs->calc_aux_write(address);   // handle RAMWRT, 80STORE, ALTZP, PAGE2, HIRES

    if ( mmu_iigs->shadow_is_enabled(address)) {
        // Shadowed
        mmu_iigs->shadow_copy(cpu_address, address, value);
    }
    if (DEBUG(DEBUG_MMUGS)) printf("Write: Effective address: %06X\n", address);
    // Unpopulated banks: Mega II shadow already applied; discard RAM store.
    if (address >= mmu_iigs->get_memory_size()) {
        return;
    }
    mmu_iigs->get_memory_base()[address] = value;
}

uint8_t iolc_rom_read(void *context, uint32_t address) {
    MMU_IIgs *mmu_iigs = (MMU_IIgs *)context;
    mmu_iigs->set_next_cycle_type(CYCLE_TYPE_FAST_ROM);
    return mmu_iigs->read_mega_rom(static_cast<uint16_t>(address));
}

void MMU_IIgs::toggle_rombank() {
    g_rombank = !g_rombank;
    // ROM 03 tracks the latch. CYA pin 60 is grounded, so the windows stay put.
    if (map_initialized && !is_rom03) {
        // Ludicrous may be holding the language-card ROM window. A14 just moved.
        if (can_read_rom_directly()) invalidate_fetch_cache();
        sync_rom_windows();
    }
}

void MMU_IIgs::map_internal_cx_rom() {
    // The base is already A14-adjusted by sync_rom_windows. Clearing A14 again
    // would map $C100 to $4100.
    uint8_t *base = megaii->get_rom_base();
    for (int i = 1; i < 16; i++) {
        megaii->map_c1cf_internal_rom(0xC0 + i, base + i * GS2_PAGE_SIZE, "GS INT");
    }
}

void MMU_IIgs::sync_rom_windows() {
    // ROMBANK clear keeps $FF/C000. ROMBANK set on a ROM 01 selects $FF/8000.
    // mega_rom_offset is a no-op on ROM 03, so this writes the constructor pointer again.
    megaii->set_rom_base(main_rom + rom_bank_ff_offset() + mega_rom_offset(0xC000));
    map_internal_cx_rom();
    if (megaii->get_C8xx_slot() == SLOT_3) {
        megaii->call_C8xx_handler(SLOT_3);
    }
    megaii->compose_c1cf();
    bsr_map_memory();
}

read_handler_t float_read_handler = { (memory_read_func)float_area_read, nullptr };

void MMU_IIgs::init_c0xx_handlers() {
    for (uint32_t i = 0xC000; i <= 0xC009; i++) {
        megaii->set_C0XX_write_handler(i, {megaii_c0xx_write, this});
    }

    for (uint32_t i = 0xC011; i <= 0xC018; i++) {
        megaii->set_C0XX_read_handler(i, {gs_bsr_read_C01x, this});
    }

    //megaii->set_C0XX_read_handler(0xC01A, {gs_bsr_read_C01x, this});
    //megaii->set_C0XX_read_handler(0xC01B, {gs_bsr_read_C01x, this});
    //megaii->set_C0XX_read_handler(0xC01C, {gs_bsr_read_C01x, this});
    //megaii->set_C0XX_read_handler(0xC01D, {gs_bsr_read_C01x, this});

    megaii->set_C0XX_write_handler(0xC02D, {write_c02d, this});
    megaii->set_C0XX_read_handler(0xC02D, {read_c02d, this});

    for (uint32_t i = 0xC054; i <= 0xC057; i++) {
        megaii->set_C0XX_write_handler(i, {megaii_c0xx_write, this});
        megaii->set_C0XX_read_handler(i, {megaii_c0xx_read, this});
    }

    for (uint32_t i = 0xC080; i <= 0xC08F; i++) {
        megaii->set_C0XX_write_handler(i, {gs_bsr_write_C0xx, this});
        megaii->set_C0XX_read_handler(i, {g_bsr_read_C0xx, this});
    }

    for (uint32_t i = 0xC071; i <= 0xC07F; i++) {
        megaii->set_C0XX_read_handler(i, {iolc_rom_read, this});
    }

    megaii->set_C0XX_write_handler(0xC035, {c035_write, this});
    megaii->set_C0XX_write_handler(0xC036, {c036_write, this});
    megaii->set_C0XX_read_handler(0xC035, {c035_read, this});
    megaii->set_C0XX_read_handler(0xC036, {c036_read, this});
    megaii->set_C0XX_write_handler(0xC037, {c037_write, this});
    megaii->set_C0XX_read_handler(0xC037, {c037_read, this});
    
    megaii->set_C0XX_write_handler(0xC029, {megaii_c0xx_write, this});
    megaii->set_C0XX_read_handler(0xC029, {megaii_c0xx_read, this});
    
    megaii->set_C0XX_read_handler(0xC028, {read_c028, this});
    megaii->set_C0XX_write_handler(0xC028, {write_c028, this});
    megaii->set_C0XX_read_handler(0xC068, {read_c068, this});
    megaii->set_C0XX_write_handler(0xC068, {write_c068, this});
}

// lc = 0 for ordinary RAM, 1 for ROM / write-inhibited, 2 for LC bank 1,
// 3 for LC bank 2. The latter maps only $D000-$DFFF down by $1000.
// Resolve aux *after* the LC fold and shadow *after* aux, like the FPI.
void MMU_IIgs::fill_deltas(FastMemoryMap::Row &row, bool writing, unsigned lc) {
    for (unsigned i = 0; i < FastMemoryMap::slots; ++i) {
        const uint32_t start = i << FastMemoryMap::shift;
        uint32_t addr = start;
        const uint16_t lo = uint16_t(start);
        if (lc && lo >= 0xc000) {
            if (lo < 0xd000 || lc == 1) {
                row[i] = FastMemoryMap::slow;
                continue;
            }
            if (lc == 3 && lo < 0xe000) addr -= 0x1000;
        }
        addr += writing ? calc_aux_write(addr) : calc_aux_read(addr);
        const int32_t delta = int32_t(addr) - int32_t(start);
        if (writing && shadow_is_enabled(addr))
            row[i] = FastMemoryMap::mirror + delta;
        else
            row[i] = delta;
    }
}

void MMU_IIgs::select_fast_rows() {
    if (!fast.ram) return;
    publish_direct_rom();
    const unsigned bank = is_lc_bank1() ? 2 : 3;
    const unsigned r = !is_iolc_shadowed() ? 0 : is_lc_read_enable() ? bank : 1;
    const unsigned w = !is_iolc_shadowed() ? 0 : is_lc_write_enable() ? bank : 1;
    if (!fast.ram_end) return;
    auto &writes = write_rows[((reg_shadow & 63) << 6) | (w << 4) | aux_write_flags];
    if (!writes) {
        writes = std::make_unique<FastMemoryMap::Row>();
        fill_deltas(*writes, true, w);
    }
    fast.writes = writes->data();

    // In free run we can also publish the two possible LC ROM windows.
    // Across several pairs the ROM must not move with the RAM offset.
    // Let the special read path resolve the overlay in that configuration.
    const bool direct_lc = fast.lc_rom && fast.mapped_end <= FastMemoryMap::pair_size;
    const unsigned lc = direct_lc ? 4 + (mega_rom_offset(0xc000) == 0x8000) : r;
    auto &low = low_rows[(lc << 4) | aux_read_flags];
    if (!low) {
        FastMemoryMap::Row delta;
        fill_deltas(delta, false, r);
        low = std::make_unique<FastMemoryMap::Pages>();
        for (unsigned i = 0; i < low->size(); ++i) {
            const uint32_t a = i << FastMemoryMap::shift;
            const uint32_t index = a + uint32_t(delta[i]);
            if (index < fast.ram_end)
                (*low)[i] = FastMemoryMap::bias(fast.ram + index, a);
            else if (direct_lc && (a & 0xffff) >= 0xd000 && a < fast.ram_end)
                (*low)[i] = FastMemoryMap::bias(fast.lc_rom + (a & 0x3fff), a);
        }
    }
    fast.low = low->data();
}

void MMU_IIgs::set_ram_shadow_banks() {
    fast = {}; // republish only after all bank handlers have been installed
    const bool all_banks = (reg_speed & SPEED_SHADOW_ALL) != 0;
    uint32_t max_shadow_bank = all_banks ? ram_banks : 0x02;
    if (DEBUG(DEBUG_MMUGS)) printf("setting ram shadow banks: 0x00 - 0x%02X (all=%d)\n", max_shadow_bank - 1, all_banks);

    for (int i = 0x00; i < (int)max_shadow_bank; i++) {
        map_page_both(i, nullptr, "MAIN_RAM");
        set_page_read_h(i, {bank_shadow_read, this}, "SHADRD");
        set_page_write_h(i, {bank_shadow_write, this}, "SHADWR");       
    }
    for (int i = max_shadow_bank; i < (int)ram_banks; i++) {
        map_page_both(i, main_ram + i * BANK_SIZE, "MAIN_RAM");
        set_page_read_h(i, {nullptr, nullptr}, "MAIN_RAM");
        set_page_write_h(i, {nullptr, nullptr}, "MAIN_RAM");
    }

    // SPEED_SHADOW_ALL shadows through $EF (not only installed RAM). Skip $E0/$E1 (Mega II).
    auto map_float_shadow = [this](int bank) {
        map_page_both(bank, nullptr, "Float");
        set_page_read_h(bank, {bank_shadow_read, this}, "SHADRD");
        set_page_write_h(bank, {bank_shadow_write, this}, "SHADWR");
    };
    auto map_float_plain = [this](int bank) {
        map_page_both(bank, nullptr, "Float");
        set_page_read_h(bank, float_read_handler, "Float");
        set_page_write_h(bank, {nullptr, nullptr}, "Float");
    };

    if (all_banks) {
        for (int i = (int)ram_banks; i <= 0xDF; i++) {
            map_float_shadow(i);
        }
        for (int i = 0xE2; i <= 0xEF; i++) {
            map_float_shadow(i);
        }
    } else {
        // Restore unpopulated banks to float (same as init_map for $80-$DF / $E2+).
        for (int i = (int)ram_banks; i <= 0xDF; i++) {
            map_float_plain(i);
        }
        for (int i = 0xE2; i <= 0xEF; i++) {
            map_float_plain(i);
        }
    }

    // A card's secondary write handler must still be called. A full
    // bank remap replaces read/write mappings but retains these handlers.
    fast.ram = main_ram;
    // Only video RAM can get this tag. Its address has no LC fold. The
    // card sees the original address and the Mega II sees the translation.
    fast.shadow_store = [](MMU *base, uint32_t guest, uint32_t translated, uint8_t value) {
        auto *gs = static_cast<MMU_IIgs *>(base);
        gs->shadow_copy(guest, translated, value);
        gs->main_ram[translated] = value;
    };
    fast.mapped_end = max_shadow_bank * BANK_SIZE;
    fast.ram_end = get_memory_size();
    for (unsigned i = max_shadow_bank; i < ram_banks; ++i) fast.high[i] = FastMemoryMap::bias(read_p[i], i << 16);
    // The last even bank of an incomplete pair could address a missing
    // partner via AUX. Keep the bus responsible for that configuration.
    if (all_banks && (ram_banks & 1)) fast.disable();
    for (unsigned i = 0; i < ram_banks; ++i)
        if (shadow_h[i].write) fast.disable();
    select_fast_rows();

    if (DEBUG(DEBUG_MMUGS)) {
        dump_page_table(0x00, 0x03);
        dump_page_table(0xE0, 0xE1);
        dump_page_table(0xFE, 0xFF);
    }
}

void MMU_IIgs::init_map() {

    for (int i = 0; i < rom_banks; i++) {
        map_page_read_only((0x100 - rom_banks) + i, main_rom + i * BANK_SIZE, "SYS_ROM");
    }
    for (int i = 0x80; i < 0xE0; i++) {
        set_page_read_h(i, float_read_handler, "Float");
    }

    set_page_read_h(0xE0, {mega_bus_read, this}, "MEGAII");
    set_page_write_h(0xE0, {mega_bus_write, this}, "MEGAII");

    set_page_read_h(0xE1, {bank_e1_read, this}, "MEGAII");
    set_page_write_h(0xE1, {bank_e1_write, this}, "MEGAII");

    for (int i = 0xE2; i < (0x100 - rom_banks); i++) {
        set_page_read_h(i, float_read_handler, "Float");
    }

    set_ram_shadow_banks();

    map_internal_cx_rom();

    /* megaii->set_slot_rom(SLOT_1, main_rom + 0x1'C100, "GS INT");
    megaii->set_slot_rom(SLOT_2, main_rom + 0x1'C200, "GS INT");
    megaii->set_slot_rom(SLOT_3, main_rom + 0x1'C300, "GS INT");
    megaii->set_slot_rom(SLOT_4, main_rom + 0x1'C400, "GS INT");
    megaii->set_slot_rom(SLOT_5, main_rom + 0x1'C500, "GS INT");
    megaii->set_slot_rom(SLOT_6, main_rom + 0x1'C600, "GS INT"); */

    init_c0xx_handlers();
    map_initialized = true;
}

void MMU_IIgs::reset(bool cold_start) {
    //reg_new_video = 0x01; reg_shadow = 0x08; reg_state = 0; g_80store = false; g_hires = false; g_rdrom = true; 

    reg_new_video = 0x01;
    g_hires = false;
    g_80store = false;
    g_text = true;
    g_mixed = false;

    // on RESET, set:
    set_slot_register(0x00);
    motor_detect = 0;
    set_speed_register(cold_start && is_rom03 ? 0xC0u : 0x80u); // bit 7 fast; ROM03 bit 6 = power-on on cold start
    set_shadow_register(0x08);
    set_state_register(0x0C); // KEGS does 0x0D - enable ROM RD, 
    set_intcxrom(g_intcxrom); // this is needed to set the C1-CF map correctly.
    // TODO: uh should I reset the LC state here? (or am I doing it via the state register above?)
    ll.reset();
    if (map_initialized) {
        set_ram_shadow_banks();
        // Stolen from c068 handler - consolidate somewhere
        megaii_compose_map();
        bsr_map_memory();
        // also set PAGE2 display in video scanner
        // don't do this here.
        //megaii->write(0xC054, 0x00);    
    }
    invalidate_fetch_cache();
}

void MMU_IIgs::debug_dump(DebugFormatter *df) {
    df->addLine("LC: BANK_1: %d, READ_ENABLE: %d, PRE_WRITE: %d, /WRITE_ENABLE: %d", ll.FF_BANK_1, ll.FF_READ_ENABLE, ll.FF_PRE_WRITE, ll._FF_WRITE_ENABLE);
    df->addLine("Shadow: %02X: ![IOLC: %d T2: %d AUXH: %d SHR: %d H2: %d H1: %d T1: %d]",
        reg_shadow,
        (reg_shadow & SHADOW_INH_IOLC) != 0,
        (reg_shadow & SHADOW_INH_TEXT2) != 0,
        (reg_shadow & SHADOW_INH_AUXHGR) != 0,
        (reg_shadow & SHADOW_INH_SHR) != 0,
        (reg_shadow & SHADOW_INH_HGR2) != 0,
        (reg_shadow & SHADOW_INH_HGR1) != 0,
        (reg_shadow & SHADOW_INH_TEXT1) != 0);
    df->addLine("SlotReg: %02X", reg_slot);
    df->addLine("State: %02X: INTCXROM: %d ROMBANK: %d LCBNK2: %d RDROM: %d",         
        reg_state,
        g_intcxrom,
        g_rombank,
        g_lcbnk2,
        g_rdrom
    );
    df->addLine("           RAMWRT:   %d RAMRD:   %d PAGE2:  %d ALTZP: %d",
        g_ramwrt,
        g_ramrd,
        g_page2,
        g_altzp);
    df->addLine("           80STORE:  %d HIRES:   %d", g_80store, g_hires);
    
    df->addLine("Speed: %02X", reg_speed);
    debug_output_page(df, 0x00);
    debug_output_page(df, 0x01);
    debug_output_page(df, 0x02);
    df->addLine("Mega II");
    df->addLine("C8xx_slot: %d", megaii->get_C8xx_slot());
    megaii->debug_output_page(df, 0x00);
    megaii->debug_output_page(df, 0x20);
    megaii->debug_output_page(df, 0x40);
    megaii->debug_output_page(df, 0x60);
    megaii->debug_output_page(df, 0xC3);
    megaii->debug_output_page(df, 0xC7);
    megaii->debug_output_page(df, 0xC8);
    megaii->debug_output_page(df, 0xD0);
    megaii->debug_output_page(df, 0xE0);
    megaii->debug_output_page(df, 0xFF);
}

uint8_t MMU_IIgs::vp_read(uint32_t address) {
    if (is_iolc_shadowed()) { // if IOLC is shadowed, read from ROM.
        return read_mega_rom(static_cast<uint16_t>(address));
    } else {
        return read(address);
    }
}
