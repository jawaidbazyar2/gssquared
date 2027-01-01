#pragma once

#include "debugger/TraceDisplayOptions.hpp"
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
    // Output belongs to the caller's buffer. The optional display settings are borrowed.
    explicit TraceFormatter(processor_type model, bool show_bytes = false)
        : model_(model), show_bytes_(show_bytes) {}

    TraceFormatter(processor_type model, const TraceDisplayOptions &options)
        : model_(model), show_bytes_(options.show_opbytes), display_(&options) {}
    TraceFormatter(processor_type, TraceDisplayOptions &&) = delete;

    const trace_column_layout &layout() const;
    const char *format_header(line_buffer &out) const;
    const char *format_row(const mos65xx::TraceEntry &entry, RowKind kind, line_buffer &out) const;

private:
    processor_type model_;
    bool show_bytes_;
    const TraceDisplayOptions *display_ = nullptr;
};
