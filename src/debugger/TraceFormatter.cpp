#include "debugger/TraceFormatter.hpp"

#include <utility>

#include "cpus/mos65xx/Disassembler.hpp"
#include "cpus/mos65xx/opcodes.hpp"

namespace {

constexpr int kLabelWidth = 12;

// 6502/65C02 — SP is one byte; PC is 16-bit.
constexpr trace_column_layout kLayout6502Bytes = {
    /*cycle_w*/ 12,
    /*a*/ 13, /*x*/ 16, /*y*/ 19, /*sp*/ 22, /*p*/ 25,
    /*pc*/ 28, /*opbytes*/ 34, /*opcode*/ 46, /*operand*/ 51,
    /*eaddr*/ 63, /*dir*/ 67, /*data*/ 69, /*label*/ 74, /*label_w*/ kLabelWidth,
};
constexpr trace_column_layout kLayout6502NoBytes = {
    /*cycle_w*/ 12,
    /*a*/ 13, /*x*/ 16, /*y*/ 19, /*sp*/ 22, /*p*/ 25,
    /*pc*/ 28, /*opbytes*/ 34, /*opcode*/ 34, /*operand*/ 39,
    /*eaddr*/ 51, /*dir*/ 55, /*data*/ 57, /*label*/ 62, /*label_w*/ kLabelWidth,
};

// 65816 — wider regs, PB/PC, 24-bit eaddr.
constexpr trace_column_layout kLayout65816Bytes = {
    /*cycle_w*/ 10,
    /*a*/ 11, /*x*/ 16, /*y*/ 21, /*sp*/ 26, /*p*/ 31,
    /*pc*/ 34, /*opbytes*/ 43, /*opcode*/ 55, /*operand*/ 60,
    /*eaddr*/ 72, /*dir*/ 79, /*data*/ 81, /*label*/ 87, /*label_w*/ kLabelWidth,
};
constexpr trace_column_layout kLayout65816NoBytes = {
    /*cycle_w*/ 10,
    /*a*/ 11, /*x*/ 16, /*y*/ 21, /*sp*/ 26, /*p*/ 31,
    /*pc*/ 34, /*opbytes*/ 43, /*opcode*/ 43, /*operand*/ 48,
    /*eaddr*/ 60, /*dir*/ 67, /*data*/ 69, /*label*/ 75, /*label_w*/ kLabelWidth,
};

bool mode_has_eaddr(mos65xx::AddressMode mode) {
    using namespace mos65xx;
    switch (mode) {
        case ACC:
        case IMP:
        case IMM:
        case REL:
        case REL_L:
        case NONE:
            return false;
        default:
            return true;
    }
}

void put_label_truncated(line_buffer &buffer, const char *label, int max_w) {
    if (!label || max_w <= 0) {
        return;
    }
    int n = 0;
    while (label[n] && n < max_w) {
        buffer.put(label[n]);
        n++;
    }
}

void emit_regs_6502(line_buffer &buffer, const mos65xx::TraceEntry &entry,
                    const trace_column_layout &layout) {
    buffer.pos(0);
    buffer.put(entry.cycle, layout.cycle_w);

    buffer.pos(layout.a);
    buffer.put((uint8_t)entry.a);
    buffer.pos(layout.x);
    buffer.put((uint8_t)entry.x);
    buffer.pos(layout.y);
    buffer.put((uint8_t)entry.y);
    buffer.pos(layout.sp);
    buffer.put((uint8_t)entry.sp);
    buffer.pos(layout.p);
    buffer.put((uint8_t)entry.p);
}

void emit_regs_65816(line_buffer &buffer, const mos65xx::TraceEntry &entry,
                     const trace_column_layout &layout) {
    buffer.pos(0);
    buffer.put(entry.cycle, layout.cycle_w);

    buffer.pos(layout.a);
    if (entry.p & 0x20) {
        buffer.put("  ");
        buffer.put((uint8_t)entry.a);
    } else {
        buffer.put((uint16_t)entry.a);
    }

    buffer.pos(layout.x);
    if (entry.p & 0x10) {
        buffer.put("  ");
        buffer.put((uint8_t)entry.x);
    } else {
        buffer.put((uint16_t)entry.x);
    }

    buffer.pos(layout.y);
    if (entry.p & 0x10) {
        buffer.put("  ");
        buffer.put((uint8_t)entry.y);
    } else {
        buffer.put((uint16_t)entry.y);
    }

    buffer.pos(layout.sp);
    buffer.put(entry.sp);
    buffer.pos(layout.p);
    buffer.put((uint8_t)entry.p);
}

void emit_memory(line_buffer &buffer, const mos65xx::TraceEntry &entry,
                 const trace_column_layout &layout, bool is_65816) {
    buffer.pos(layout.eaddr);
    if (is_65816) buffer.put(entry.eaddr);
    else buffer.put(static_cast<uint16_t>(entry.eaddr));

    buffer.pos(layout.dir);
    buffer.put(entry.f_write ? '<' : '>');
    buffer.pos(layout.data);
    if (entry.opcode == OP_JSR_ABS || entry.f_data_sz) buffer.put(entry.data);
    else buffer.put(static_cast<uint8_t>(entry.data));
}

DecodedInstruction decode_record(processor_type model, const mos65xx::TraceEntry &entry,
                                 RowKind kind, const mos65xx::Instruction &insn) {
    const bool completed = kind == RowKind::Completed;
    // Legacy traces omit E. Only the immediate operand width is needed here.
    const bool narrow = entry.f_op_sz != 2;
    const mos65xx::DecodeContext context{false, narrow, narrow};
    const mos65xx::Disassembler decoder(model);
    const uint32_t address = (uint32_t(entry.pb) << 16) | entry.pc;
    uint8_t bytes[4] = {entry.opcode};

    // The core skips invalid NOP operands and packs block moves in assembly
    // order. Speculative records always contain the actual bytes in PC order.
    if (completed && !insn.valid()) return decoder.decode(address, bytes, 1, context);
    if (insn.size > 1) {
        bytes[1] = static_cast<uint8_t>(entry.operand);
        bytes[2] = static_cast<uint8_t>(entry.operand >> 8);
        bytes[3] = static_cast<uint8_t>(entry.operand >> 16);
        if (completed && insn.mode == mos65xx::MOVE) std::swap(bytes[1], bytes[2]);
    }
    return decoder.decode(address, bytes, sizeof(bytes), context);
}

void emit_instruction(line_buffer &buffer, const trace_column_layout &layout,
                      bool is_65816, bool show_opbytes, const DecodedInstruction &decoded) {
    buffer.pos(layout.pc);
    if (is_65816) {
        buffer.put(static_cast<uint8_t>(decoded.address >> 16));
        buffer.put('/');
    }
    buffer.put(static_cast<uint16_t>(decoded.address));
    buffer.put(": ");
    if (show_opbytes) {
        buffer.pos(layout.opbytes);
        for (unsigned i = 0; i < decoded.size; ++i) {
            buffer.put(decoded.bytes[i]);
            buffer.put(' ');
        }
    }
    buffer.pos(layout.opcode);
    buffer.put(decoded.mnemonic);
    buffer.pos(layout.operand);
    buffer.put(decoded.operands.c_str());
}

} // namespace

const trace_column_layout &TraceFormatter::layout() const {
    if (model_ == PROCESSOR_65816) {
        return show_bytes_ ? kLayout65816Bytes : kLayout65816NoBytes;
    }
    return show_bytes_ ? kLayout6502Bytes : kLayout6502NoBytes;
}

const char *TraceFormatter::format_header(line_buffer &out) const {
    out.reset();
    const auto &cols = layout();
    auto field = [&](int col, const char *name) {
        out.pos(col);
        out.put(name);
    };
    // Right-align-ish cycle label in the cycle field.
    field(3, "Cycle");
    field(cols.a, "A");
    field(cols.x, "X");
    field(cols.y, "Y");
    field(cols.sp, "SP");
    field(cols.p, "P");
    field(cols.pc, model_ == PROCESSOR_65816 ? "PB/PC" : "PC");
    if (show_bytes_) {
        field(cols.opbytes, "Bytes");
    }
    field(cols.opcode, "Op");
    field(cols.operand, "Operand");
    field(cols.eaddr, "Eff");
    field(cols.dir, ">");
    field(cols.data, "M");
    field(cols.label, "Label");

    return out.get();
}

const char *TraceFormatter::format_row(const mos65xx::TraceEntry &entry, RowKind kind, line_buffer &out) const {
    out.reset();
    const auto &cols = layout();
    const bool banked = model_ == PROCESSOR_65816;
    const bool completed = kind == RowKind::Completed;
    if (completed) {
        if (banked) emit_regs_65816(out, entry, cols);
        else emit_regs_6502(out, entry, cols);
        if (entry.f_irq) {
            out.pos(cols.opcode);
            out.put("IRQ");
            return out.get();
        }
    }

    const auto &insn = mos65xx::InstructionSet::get(model_).lookup(entry.opcode);
    const auto decoded = decode_record(model_, entry, kind, insn);
    emit_instruction(out, cols, banked, show_bytes_, decoded);

    const bool has_access = completed && mode_has_eaddr(insn.mode);
    if (has_access) emit_memory(out, entry, cols, banked);

    if (display_ && !display_->labels.empty()) {
        const char *label = has_access ? display_->get_label(entry.eaddr) : nullptr;
        if (!label) label = display_->get_label(decoded.address);
        if (!label && decoded.control_target) label = display_->get_label(*decoded.control_target);
        if (!label && decoded.data_reference) label = display_->get_label(*decoded.data_reference);
        if (label) {
            out.pos(cols.label);
            put_label_truncated(out, label, cols.label_w);
        }
    }
    return out.get();
}
