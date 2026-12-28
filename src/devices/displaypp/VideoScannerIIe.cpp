
#include "VideoScannerIIe.hpp"
#include "VideoScannerII.hpp"
#include "ScanBuffer.hpp"
#include "mmus/mmu_ii.hpp"

void VideoScannerIIe::init_video_addresses()
{
    allocate();
    init_mode_table();
    
    printf("IIe init_video_addresses()\n"); fflush(stdout);

    uint32_t hcount = 0;     // beginning of right border
    uint32_t vcount = 0x100; // first scanline at top of screen

    for (int idx = 0; idx < SCANNER_LUT_SIZE; ++idx)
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
                    vcount = 0xFA;  // PRESET to 011 111 010
            }
        }
        else {
            hcount = 0x40;
        }

        // set the flags for the current scan address
        uint16_t fl = 0;
        uint32_t hc = idx % 65;
        uint32_t vc = idx / 65;
        if (hc < 25) fl |= SA_FLAG_HBL;
        if (vc >= 192) fl |= SA_FLAG_VBL;
        // hc=0 vc=0 here is upper left pixel of data display.
        // VSYNC splits a blank row. All 262 rows still need an HSYNC.
        if (hc == 12) fl |= SA_FLAG_HSYNC;
        if ((hc == 64) && (vc == 227)) fl |= SA_FLAG_VSYNC;

        lores_p1[idx].flags = fl;
        lores_p2[idx].flags = fl;
        hires_p1[idx].flags = fl;
        hires_p2[idx].flags = fl;
        mixed_p1[idx].flags = fl;
        mixed_p2[idx].flags = fl;
    }
}

void VideoScannerIIe::video_cycle()
{
    // Sather Fig. 8.7. The main ROM load for the preceding fetch comes
    // after its CPU access. Its aux load used the earlier selection.
    // Finish the pair before emitting any blanking or sync for this slot.
    if (pending_visible) {
        if ((pending.flags ^ mode_flags) & VS_FL_ALTCHARSET) {
            pending.flags ^= VS_FL_ALTCHARSET;
            if (pending.mode == VM_TEXT80 ||
                ((pending.flags & (VS_FL_MIXED | VS_FL_80COL)) == (VS_FL_MIXED | VS_FL_80COL)
                 && scan_index >= 160 * 65))
                pending.flags |= VS_FL_AUX_ALT_DIFF;
        }
        frame_scan->push(pending);
        pending_visible = false;
    }

    begin_video_fetch();

    // GR+1 selects the address before the scanner clock advances the
    // latch. Carry that selection with the data to the GR+2 ROM stage.
    // A CPU write in N clocks into GR+1 late in N+1 and selects fetch N+2.
    const auto &fetch = mode_table[(vmode & ~graphics_mask) | gr1];
    const auto &sa = fetch.vaddr[scan_index];
    const uint8_t flags = (mode_flags & ~VS_FL_MIXED) | ((gr1 & F_MIXED) ? VS_FL_MIXED : 0);
    gr1 = vmode & graphics_mask;

    video_byte = ram[sa.addr];
    mmu->set_floating_bus(video_byte);

    if (!(sa.flags & SA_FLAG_BLANK)) {
        pending = {fetch.mode, ram[sa.addr + 0x10000], video_byte, flags, text_color};
        pending_visible = true;
        return;
    }

    Scan_t blank{VM_BLANK, 0, 0, flags, 0};
    tag_colorburst(blank, fetch.mode);
    frame_scan->push(blank);
    if (sa.flags & SA_FLAG_VSYNC) frame_scan->push({VM_VSYNC, 0, 0, flags, 0});
    if (sa.flags & SA_FLAG_HSYNC) frame_scan->push({VM_HSYNC, 0, 0, flags, 0});
}

VideoScannerIIe::VideoScannerIIe(MMU_II *mmu) : VideoScannerII(mmu)
{
}
