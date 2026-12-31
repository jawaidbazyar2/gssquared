#pragma once

#include <string>
#include <unordered_map>

#include "cpus/mos65xx/TraceEntry.hpp"
#include "cpus/processor_type.hpp"
#include "debugger/line_buffer.hpp"

enum class RowKind { Completed, Speculative };

/** Fixed column origins for a decoded trace line (absolute positions in line_buffer). */
struct trace_column_layout {
    int cycle_w;
    int a, x, y, sp, p;
    int pc;        // PB/PC or PC
    int opbytes;   // ignored when !show_opbytes
    int opcode;
    int operand;
    int eaddr;
    int dir;       // '>' read (Eff→M), '<' write (M→Eff)
    int data;
    int label;     // trailing truncated label zone
    int label_w;
};

class TraceFormatter {
public:
    using Labels = std::unordered_map<uint32_t, std::string>;

    // The optional label table is borrowed. Output belongs to the caller's buffer.
    explicit TraceFormatter(processor_type model, bool show_bytes = false, const Labels *labels = nullptr)
        : model_(model), show_bytes_(show_bytes), labels_(labels) {}

    const trace_column_layout &layout() const;
    const char *format_header(line_buffer &out) const;
    const char *format_row(const mos65xx::TraceEntry &entry, RowKind kind, line_buffer &out) const;

private:
    processor_type model_;
    bool show_bytes_;
    const Labels *labels_;
};
