#pragma once

#include <string>
#include <cstdint>
#include <vector>

#include "mmus/mmu.hpp"
#include "cpus/mos65xx/Disassembler.hpp"
#include "debugger/trace.hpp"

class Disassembler {
    public:
        Disassembler(MMU *mmu, processor_type cputype);
        ~Disassembler();

        void setAddress(uint32_t address);
        std::vector<std::string> disassemble(int count);
        void disassemble_one();

        /** Seed listing widths. Emulation mode forces 8-bit operands even after REP. */
        void set_mx(bool m_8bit, bool x_8bit, bool emulation = false);

        /** Match trace column layout and Bytes toggle for prospective / list output. */
        void set_format(const trace_column_layout &layout, bool show_opbytes);

    private:
        uint32_t address;
        MMU *mmu;
        std::vector<std::string> output_buffer;
        processor_type cpu_type;
        mos65xx::Disassembler decoder;
        mos65xx::DecodeContext context;
        trace_column_layout layout_{};
        bool show_opbytes_ = true;
        bool layout_set_ = false;

        uint8_t read_mem(uint32_t address);
        void apply_sep_rep(mos65xx::StatusChange change, uint8_t mask);
};
