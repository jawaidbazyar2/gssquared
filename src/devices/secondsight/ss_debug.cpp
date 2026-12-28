/*
 *   Second Sight panels and memory views for the debugger. They read the state
 *   of the chips directly, because reading a port would change the chips: it
 *   can clear an interrupt or move on to the next palette color.
 *
 *   Register names: Zilog UM0050 pp. 55-115 and 173-179, Oak OTI-087 databook
 *   pp. 29-46, Brooktree Bt481A data sheet L481A_C pp. 14-20.
 */

#include "ss_debug.hpp"
#include "ss_card.hpp"
#include "cpus/z180/Z180Disassembler.hpp"
#include "debugger/DebugMemory.hpp"
#include "util/DebugFormatter.hpp"
#include <algorithm>
#include <cstdio>
#include <utility>

DebugFormatter *secondsight_debug_board(SSCard &card, const char *firmware, bool int0_pullup) {
    const auto &capture = card.capture_state();
    auto *df = new DebugFormatter;
    df->addLine("Second Sight (with Z180)");
    df->addLine("Firmware: %s Lattice chip: %s INT0 pull-up: %d", firmware,
                capture.lattice_map == SSCapture::LatticeMap::V2 ? "v2.0 (BBB1)" : "Original (BE8C)", int0_pullup);
    df->addLine("Apple data in: %02X out: %02X event: %02X pending: %d bands: %02X", capture.host_input, card.output_latch(),
                capture.event_address, capture.pending, capture.bands);
    df->addLine("D3: %d inhibit: %d B: %d HIRES: %d PAGE2: %d RAMWRT: %d 80STORE: %d", capture.mode_d3,
                capture.copy_inhibit, capture.bank_held, capture.hires, capture.page2, capture.ramwrt, capture.store80);
    df->addLine("Bus: %02X driven: %d BUSACK: %d", card.interrupt_bus_byte(), card.data_bus_driven(),
                card.processor().bus_acknowledged());
    df->addLine("Copies: %llu events: %llu held bus cycles: %llu", card.copies, card.events, card.held_cycles);
    return df;
}

static uint8_t peek_z180(SSCard &card, uint16_t address) {
    return card.peek_memory(card.processor().physical_address(address));
}

static std::vector<std::string> list_z180(SSCard &card, uint16_t &pc, unsigned count) {
    return Z180Disassembler::list(pc, count, [&card](uint16_t address) { return peek_z180(card, address); });
}

DebugFormatter *secondsight_debug_z180(SSCard &card) {
    const auto &cpu = card.processor();
    const auto d = cpu.debug_state();
    const auto &s = d.registers;
    auto *df = new DebugFormatter;
    df->addLine("Z8S180 clock: %u T states: %llu", cpu.clock_hz(), s.tstates);
    df->addLine("PC: %04X physical: %05X SP: %04X IX: %04X IY: %04X", s.pc, cpu.physical_address(s.pc), s.sp, s.ix, s.iy);
    df->addLine("AF:  %04X BC:  %04X DE:  %04X HL:  %04X", s.af, s.bc, s.de, s.hl);
    df->addLine("AF': %04X BC': %04X DE': %04X HL': %04X", s.af2, s.bc2, s.de2, s.hl2);
    df->addLine("I: %02X R: %02X IM: %u IFF1: %u IFF2: %u %s", s.i, s.r, s.im, s.iff1, s.iff2,
                s.halt == 2 ? "SLP" : s.halt ? "HALT" : "");
    df->addLine("MMU CBAR: %02X CBR: %02X BBR: %02X", d.cbar, d.cbr, d.bbr);
    df->addLine("DMA0 SAR: %05X DAR: %05X BCR: %04X", d.sar0, d.dar0, d.bcr0);
    df->addLine("DMA1 MAR: %05X IAR: %05X BCR: %04X", d.mar1, d.iar1, d.bcr1);
    df->addLine("DSTAT: %02X DMODE: %02X DCNTL: %02X DREQ1-0: %d%d", d.dstat, d.dmode, d.dcntl, d.dreq >> 1 & 1, d.dreq & 1);
    df->addLine("INT0-2: %d %d %d NMI: %d pending: %d EI delay: %d IL: %02X ITC: %02X", d.irq[0], d.irq[1], d.irq[2], d.nmi,
                d.nmi_pending, d.after_ei, d.il, d.itc);
    df->addLine("TCR: %02X IOCR: %02X CSI/O: %d ASCI0: %d ASCI1: %d", d.tcr, d.iocr, d.serial_irq[0], d.serial_irq[1],
                d.serial_irq[2]);
    // If the processor stopped in the middle of an instruction, PC can point
    // past the first byte, and the first line of the list is wrong.
    uint16_t pc = s.pc;
    for (const auto &line : list_z180(card, pc, 6)) df->addLine(line);
    return df;
}

DebugFormatter *secondsight_debug_oti087(SSCard &card) {
    static const char *const modes[] = {"Text", "Planar", "VGA256", "Packed", "CGA"};
    const auto &video = card.video();
    const auto state = video.display_state();
    const auto &timing = video.display_timing();
    auto *df = new DebugFormatter;
    df->addLine("OTI-087X %s %dx%d depth: %u", modes[unsigned(state.mode)], state.width, state.height, state.depth);
    df->addLine("Start: %05X pitch: %u %s", state.start, state.pitch,
                state.mode == ss_video_mode_t::Packed ? "bytes" : "VGA address units");
    df->addLine("Raster: %dx%d pixel clock: %u divider: %u", timing.total_width, timing.total_height, timing.pixel_clock,
                timing.pixel_divisor);
    df->addLine("Frame: %.6f ms line: %.3f us position: %d,%d", timing.frame_period() * 1e3, timing.line_period() * 1e6,
                video.hpos(), video.vpos());
    df->addLine("Frames: %llu CINT: %d", video.frame_number(), video.cint_r());
    return df;
}

// Eight colors per line, as red, green and blue.
template <typename Color>
static void add_colors(DebugFormatter *df, unsigned count, Color color) {
    for (unsigned base = 0; base < count; base += 8) {
        char text[64];
        int length = std::snprintf(text, sizeof(text), "%02X:", base);
        for (unsigned i = 0; i < 8; ++i)
            length += std::snprintf(text + length, sizeof(text) - length, " %06X", color(base + i) & 0xffffffu);
        df->addLine(std::string(text));
    }
}

DebugFormatter *secondsight_debug_bt481(SSCard &card) {
    const auto &dac = std::as_const(card.video()).dac();
    const uint8_t command = dac.command_r();
    auto *df = new DebugFormatter;
    df->addLine("Bt481A command A: %02X B: %02X mask: %02X overlay mask: %X", command, dac.command_b(), dac.pixel_mask(),
                dac.overlay_pixel_mask());
    df->addLine("Format: %s bytes/pixel: %u palette bits: %d asleep: %d",
                !(command & 0x80) ? "indexed" : (command & 0x10) ? "RGB888" : (command & 0x40) ? "RGB565" : "RGB555",
                dac.bytes_per_pixel(), dac.eight_bit_palette() ? 8 : 6, dac.asleep());
    df->addLine("Palette after the mask:");
    add_colors(df, 256, [&](unsigned i) { return dac.pixel_select(i).value; });
    df->addLine("Overlay palette:");
    add_colors(df, 16, [&](unsigned i) { return dac.overlay_select(i).value; });
    return df;
}

void secondsight_debug_memory(std::function<SSCard &()> card, DebugMemory &memory) {
    memory.add({"ssram", SSCard::SRAM_SIZE, [card](uint32_t start, uint32_t count, uint8_t *out) {
        std::copy_n(card().sram_data().data() + start, count, out);
    }});
    memory.add({"ssvram", OTI087::VRAM_SIZE, [card](uint32_t start, uint32_t count, uint8_t *out) {
        const auto &video = std::as_const(card().video());
        for (uint32_t i = 0; i < count; ++i) out[i] = video.mem_linear_r(start + i);
    }});
    // Program addresses of the Z180, as its MMU maps them now.
    memory.add({"z180", 0x10000, [card](uint32_t start, uint32_t count, uint8_t *out) {
        SSCard &now = card();
        for (uint32_t i = 0; i < count; ++i) out[i] = peek_z180(now, uint16_t(start + i));
    }, [card](uint16_t &pc, unsigned count) { return list_z180(card(), pc, count); }});
}
