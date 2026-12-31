#include "cpus/mos65xx/Speculation.hpp"
#include "cpus/mos65xx/opcodes.hpp"

namespace mos65xx {
namespace {

void update_widths(ListingCursor &cursor, StatusChange change, const TraceEntry &entry) {
    auto &ctx = cursor.context;
    if (change != StatusChange::None) {
        const bool set = change == StatusChange::Sep;
        if (entry.operand & 0x20) ctx.m_8bit = set;
        if (entry.operand & 0x10) ctx.x_8bit = set;
        if (entry.operand & 0x01) cursor.carry = set;
    } else if (entry.opcode == OP_CLC_IMP || entry.opcode == OP_SEC_IMP) {
        cursor.carry = entry.opcode == OP_SEC_IMP;
    } else if (entry.opcode == OP_XCE_IMP) {
        const bool old_e = ctx.emulation;
        if (cursor.carry.has_value()) ctx.emulation = *cursor.carry;
        cursor.carry = old_e;
    } else {
        // No arithmetic or stack simulation. Don't carry a stale assumption
        // through an instruction whose effect on C we haven't modeled.
        cursor.carry.reset();
    }
    if (ctx.emulation) ctx.m_8bit = ctx.x_8bit = true;
}

} // namespace

std::vector<TraceEntry> speculate(processor_type model, ListingCursor &cursor,
                                  std::size_t count, const Peek &peek) {
    const Disassembler decoder(model);
    const auto &isa = InstructionSet::get(model);
    std::vector<TraceEntry> records;
    records.reserve(count);
    while (records.size() < count) {
        const auto pc = decoder.advance(cursor.address, 0);
        const auto opcode = peek(pc);
        if (!opcode) break;

        TraceEntry entry{};
        entry.pb = static_cast<uint8_t>(pc >> 16);
        entry.pc = static_cast<uint16_t>(pc);
        entry.opcode = *opcode;
        const auto size = decoder.instruction_size(*opcode, cursor.context);
        entry.f_op_sz = size - 1;
        for (unsigned i = 1; i < size; ++i) {
            const auto byte = peek(decoder.advance(pc, i));
            if (!byte) return records;
            entry.operand |= uint32_t(*byte) << (8 * (i - 1));
        }

        records.push_back(entry);
        if (model == PROCESSOR_65816) {
            update_widths(cursor, isa.lookup(*opcode).status_change, entry);
        }
        cursor.address = decoder.advance(pc, size);
    }
    return records;
}

} // namespace mos65xx
