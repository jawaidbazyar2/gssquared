#pragma once

#include <cstdint>

#include "debugger/line_buffer.hpp"
#include "debugger/trace.hpp"
#include "cpus/DecodedInstruction.hpp"

enum class RowKind { Completed, Speculative };

DecodedInstruction decode_record(processor_type model, const system_trace_entry_t &entry,
                                 RowKind kind);

// Shared instruction columns for the monitor, debugger listing and trace.
void emit_instruction(line_buffer &buffer, const trace_column_layout &layout,
                      bool is_65816, bool show_opbytes, const DecodedInstruction &decoded);
