
#include "VideoScannerIIgs.hpp"
#include "VideoScannerII.hpp"
#include "ScanBuffer.hpp"
#include "mmus/mmu_ii.hpp"
#include "mmus/iigs_aux_linear.hpp"
#include "device_irq_id.hpp"

void VideoScannerIIgs::set_pal(bool pal, bool next_slot)
{
    // LANGSEL drives the preset at $1FF -> $C8/$FA. After that edge,
    // the counter must finish counting through $FF even if the bit changes.
    requested_cycles = pal ? PAL_FRAME_CYCLES : SCANNER_LUT_SIZE;
    if (scan_index + next_slot < PRESET_CYCLE) cycles_per_frame = requested_cycles;
}

void VideoScannerIIgs::reset()
{
    VideoScannerII::reset();
    cycles_per_frame = requested_cycles;
    lut_offset = 0;
}

void VideoScannerIIgs::scan_debug_frame()
{
    // The debugger repaints without clocking the machine. Return to the
    // same slot even when a late LANGSEL write is waiting for the next frame.
    const auto pending = requested_cycles;
    const auto handler = irq_handler;
    requested_cycles = cycles_per_frame;
    irq_handler = {};
    VideoScannerII::scan_debug_frame();
    irq_handler = handler;
    requested_cycles = pending;
}

void VideoScannerIIgs::init_video_addresses()
{
    allocate(PAL_FRAME_CYCLES);
    init_mode_table();
    
    printf("IIgs init_video_addresses()\n"); fflush(stdout);

    uint32_t hcount = 0;     // beginning of right border
    uint32_t vcount = 0x100; // first scanline at top of screen

    // One copy per mode in counter order: $100..$1FF, $C8..$F9, $FA..$FF.
    // NTSC skips the middle section without skipping any logical scan indices.
    for (uint32_t idx = 0; idx < PAL_FRAME_CYCLES; ++idx)
    {
        // hcount and vcount here are as they are defined inside the Apple II. They do not directly correspond to
        // the hcount and vcount values used in the video_cycle() function.

        // A2-A0 = H2-H0
        uint32_t A2toA0 = hcount & 7;

        // A6-A3
        uint32_t V3V4V3V4 = ((vcount & 0xC0) >> 1) | ((vcount & 0xC0) >> 3);
        uint32_t A6toA3 = (0x68 + (hcount & 0x38) + V3V4V3V4) & 0x78;

        // A9-A7 = V2-V0
        uint32_t A9toA7 = (vcount & 0x38) << 4;

        // A15-A10
        // Big difference IIe vs II is no HBL shifted up to bit 12
        uint32_t LoresA15toA10 = 0x400;
        uint32_t HiresA15toA10 = (0x2000 | ((vcount & 7) << 10));

        uint32_t lores_address = A2toA0 | A6toA3 | A9toA7 | LoresA15toA10;
        uint32_t hires_address = A2toA0 | A6toA3 | A9toA7 | HiresA15toA10;

        bool mixed_mode_text = (vcount >= 0x1A0 && vcount < 0x1C0) || (vcount >= 0x1E0) || (vcount < 0x100);

        lores_p1[idx].addr = lores_address;
        lores_p2[idx].addr = lores_address + 0x400;

        hires_p1[idx].addr = hires_address;
        hires_p2[idx].addr = hires_address + 0x2000;

        if (mixed_mode_text) {
            mixed_p1[idx].addr = lores_address;
            mixed_p2[idx].addr = lores_address + 0x400;
        }
        else {
            mixed_p1[idx].addr = hires_address;
            mixed_p2[idx].addr = hires_address + 0x2000;
        }

        if (hcount) {
            hcount = (hcount + 1) & 0x7F;
            if (hcount == 0) {
                vcount = (vcount + 1) & 0x1FF;
                if (vcount == 0)
                    vcount = 0xC8;
            }
        }
        else {
            hcount = 0x40;
        }

        // set the flags for the current scan address
        uint16_t fl = 0;
        uint32_t hc = idx % 65;
        const bool extra = idx >= PRESET_CYCLE && idx < PRESET_CYCLE + EXTRA_CYCLES;
        const uint32_t vc = idx / 65;
        if (hc >= 7 && hc <= 18) fl |= SA_FLAG_HBL;
        if (vc >= 221 && vc <= 242) fl |= SA_FLAG_VBL;
        if (hc == 12) fl |= SA_FLAG_HSYNC;
        if ((hc == 64) && (vc == 227)) fl |= SA_FLAG_VSYNC;

        if (!(fl & SA_FLAG_BLANK) && (hc < 25 || vc >= 192)) fl |= SA_FLAG_BORDER;
        // Even VM_BLANK paints pixels in the RGB generator. Keep the extra
        // cycles on the bus but send neither pixels nor HSYNC to the texture.
        if (extra) fl = SA_TIMING_ONLY | SA_FLAG_VBL;

        // SHR Mode: CPU sees $2000–$9FFF as linear (C029 bit 6); physical Mega II
        // aux is interleaved ($2000/$6000). Store physical $2000-half bases here so
        // video_cycle can fetch with addr, addr+0x4000, addr+1, addr+0x4001.
        // Covers pixels, SCBs ($9Dxx), and palettes ($9Exx).
        uint16_t shr_addr = 0x2000; // dummy default
        uint16_t shr_fl = fl;
        if (vc < 200) { // shr is 200 scanlines..
            // if in shr, unset border flag.
            if (hc>=25) {
                uint16_t linear = 0x2000 + ((hc-25)*4) + (vc * 160);
                shr_addr = iigs_aux_linear_to_phys(linear);
                shr_fl |= SA_FLAG_SHR;
                shr_fl &= ~SA_FLAG_BORDER;
            } else if (hc == 6) {
                shr_addr = iigs_aux_linear_to_phys(0x9D00 + vc);
                shr_fl |= SA_FLAG_SCB;
            } else if (hc >= 7 && hc <= 14) {
                uint16_t linear = 0x9E00 + ((hc - 7) * 4);
                shr_addr = iigs_aux_linear_to_phys(linear);
                shr_fl |= SA_FLAG_PALETTE;
            }
        }
        shr_p1[idx].addr = shr_addr;
        shr_p1[idx].flags = shr_fl;

        lores_p1[idx].flags = fl;
        lores_p2[idx].flags = fl;
        hires_p1[idx].flags = fl;
        hires_p2[idx].flags = fl;
        mixed_p1[idx].flags = fl;
        mixed_p2[idx].flags = fl;
    }
    /* dump_cycles(); */
}

void VideoScannerIIgs::dump_cycles()
{
    FILE *f = fopen("bordercycles.txt", "w");
    if (!f) return;
    int bordercycles = 0;
    for (uint32_t cycle = 0; cycle < cycles_per_frame; ++cycle) {
        const uint32_t idx = cycle < PRESET_CYCLE ? cycle : cycle + PAL_FRAME_CYCLES - cycles_per_frame;
        uint16_t h = cycle % 65;
        uint16_t v = cycle / 65;

        fprintf(f, "%5u %04X [%3dH %3dV] ", cycle, shr_p1[idx].addr, h, v);
        if (lores_p1[idx].flags & SA_FLAG_BORDER) {
            bordercycles++;
            fprintf(f, "BORDER ");
        }
        if (lores_p1[idx].flags & SA_FLAG_SCB) fprintf(f, "SCB ");
        if (lores_p1[idx].flags & SA_FLAG_PALETTE) fprintf(f, "PALETTE ");
        if (lores_p1[idx].flags & SA_FLAG_SHR) fprintf(f, "SHR ");
        if (lores_p1[idx].flags & SA_FLAG_VSYNC) fprintf(f, "VSYNC ");
        if (lores_p1[idx].flags & SA_FLAG_HSYNC) fprintf(f, "HSYNC ");
        if (lores_p1[idx].flags & SA_FLAG_HBL) fprintf(f, "HBL ");
        if (lores_p1[idx].flags & SA_FLAG_VBL) fprintf(f, "VBL ");
        fprintf(f, "\n");
    }
    fprintf(f, "Border cycles: %d\n", bordercycles);
    fclose(f);
    printf("Border cycles: %d\n", bordercycles);
}

void VideoScannerIIgs::video_cycle()
{
    apply_due_mode_changes();

    const scan_address_t &sa = video_addresses[scan_index + lut_offset];
    uint16_t address = sa.addr;

    video_byte = ram[address];
    mmu->set_floating_bus(video_byte);

    Scan_t scan;
    if (sa.flags & SA_FLAG_SCB) {
        scan.mode = (uint8_t)VM_SHR_MODE;
        // LUT addr is already physical (interleaved); single byte.
        scan.mainbyte = ram[address + 0x10000];
        scan.flags = mode_flags;
        frame_scan->push(scan);
        palette_index = (scan.mainbyte & 0x0F); // store palette index to control next palette read
        current_scb = scan.mainbyte;
    } else if (sa.flags & SA_FLAG_PALETTE) {
        scan.mode = (uint8_t)VM_SHR_PALETTE;
        // LUT addr = phys of linear $9E00+(hc-7)*4; +32 linear bytes ⇒ +16 phys in $2000 half.
        uint16_t phys = address + (palette_index * 16);
        uint8_t *aux = ram + 0x10000;
        scan.shr_bytes =
            aux[phys] |
            (uint32_t(aux[phys + 0x4000]) << 8) |
            (uint32_t(aux[phys + 1]) << 16) |
            (uint32_t(aux[phys + 0x4001]) << 24);
        scan.flags = mode_flags;
        frame_scan->push(scan);
    }
    if (sa.flags & SA_FLAG_BLANK) {
        if (!(sa.flags & SA_TIMING_ONLY)) {
            scan.mode = (uint8_t)VM_BLANK;
            scan.mainbyte = 0;
            scan.flags = mode_flags;
            tag_colorburst(scan);
            frame_scan->push(scan);
        }
    } else if (sa.flags & SA_FLAG_BORDER) {
        scan.mode = (uint8_t)VM_BORDER_COLOR;
        scan.mainbyte = border_color;
        scan.flags = mode_flags;
        frame_scan->push(scan);
    } else if (sa.flags & SA_FLAG_SHR) {
        scan.mode = static_cast<uint8_t>(video_mode); // SHR_PIXEL, SHR_PALETTE, SHR_MODE
        // LUT addr = physical of linear[0]; fetch interleaved linear L0..L3.
        uint8_t *aux = ram + 0x10000;
        scan.shr_bytes =
            aux[address] |
            (uint32_t(aux[address + 0x4000]) << 8) |
            (uint32_t(aux[address + 1]) << 16) |
            (uint32_t(aux[address + 0x4001]) << 24);
        frame_scan->push(scan);
    }  else {
        scan.mode = static_cast<uint8_t>(video_mode); 
        scan.auxbyte = ram[address + 0x10000];
        scan.mainbyte = video_byte;
        scan.flags = mode_flags;
        scan.shr_bytes = text_color;
        frame_scan->push(scan);
    }

    if (sa.flags & SA_FLAG_VSYNC) {
        scan.mode = (uint8_t)VM_VSYNC;
        scan.mainbyte = 0;
        scan.flags = mode_flags;
        frame_scan->push(scan);
    }
    if (sa.flags & SA_FLAG_HSYNC) {
        scan.mode = (uint8_t)VM_HSYNC;
        scan.mainbyte = 0;
        scan.flags = mode_flags;
        frame_scan->push(scan);
    }

    if (irq_handler.handler) {
        // fire when the SCB is read for this scanline.
        if (shr && (sa.flags & SA_FLAG_SCB) && (current_scb & 0x40)) {
            irq_handler.handler(irq_handler.context, VS_EVENT_SCB_INTERRUPT);
        }
        // VBL IRQ triggers on scanline 192, always, regardless of video mode.
        if (scan_index == (192*65)) {
            irq_handler.handler(irq_handler.context, VS_EVENT_VBL);
        }
        // quarter-second IRQ triggers on scanline 256.
        if (scan_index == PRESET_CYCLE) {
            irq_handler.handler(irq_handler.context, VS_EVENT_QTR);
        }
    }
    if (++scan_index == PRESET_CYCLE) {
        lut_offset = PAL_FRAME_CYCLES - cycles_per_frame;
    } else if (scan_index == cycles_per_frame) {
        scan_index = 0;
        lut_offset = 0;
        cycles_per_frame = requested_cycles;
    }
}


VideoScannerIIgs::VideoScannerIIgs(MMU_II *mmu) : VideoScannerII(mmu)
{
}
