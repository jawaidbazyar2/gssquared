#pragma once

#include <string>

#include "cpus/mos65xx/TraceEntry.hpp"
#include "debugger/TraceBuffer.hpp"

using system_trace_entry_t = mos65xx::TraceEntry;
using system_trace_buffer = TraceBuffer<system_trace_entry_t>;

inline constexpr size_t kDefaultTraceBufferCapacity = 128 * 1024;

// The legacy file format is a chronological sequence of raw 65xx records.
bool save_trace(const system_trace_buffer &trace, const std::string &filename);
