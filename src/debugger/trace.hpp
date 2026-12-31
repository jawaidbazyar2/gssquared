#pragma once

#include <cstring>
#include <fstream>
#include <unordered_map>
#include <string>

#include "gs2.hpp"
#include "cpus/processor_type.hpp"
#include "cpus/mos65xx/TraceEntry.hpp"

using system_trace_entry_t = mos65xx::TraceEntry;

struct trace_decode_options {
    bool show_opbytes = false;
};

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

static constexpr size_t kDefaultTraceBufferCapacity = 128 * 1024; // 131,072 entries (power of 2)

struct system_trace_buffer {
    system_trace_entry_t *entries;
    size_t size;    // Always a power of 2
    size_t mask;    // size - 1
    uint64_t head;  // Monotonic count of entries written; next write slot is (head & mask)
    processor_type cpu_type;
    std::unordered_map<uint32_t, std::string> labels;
    trace_decode_options decode_opts;

    system_trace_buffer(size_t capacity, processor_type cpu_type);
    ~system_trace_buffer();

    inline void add_entry(const system_trace_entry_t &entry) {
        entries[head & mask] = entry;
        head++;
    }

    inline size_t count() const {
        return head < static_cast<uint64_t>(size) ? static_cast<size_t>(head) : size;
    }

    inline size_t head_index() const {
        return static_cast<size_t>(head & mask);
    }

    inline size_t tail_index() const {
        return head < static_cast<uint64_t>(size) ? 0 : static_cast<size_t>(head & mask);
    }

    inline system_trace_entry_t *get_entry(size_t index) {
        return &entries[index & mask];
    }

    bool save_to_file(const std::string &filename);

    void read_from_file(const std::string &filename);

    char *decode_trace_entry(system_trace_entry_t *entry);

    /** Column layout for the current cpu_type and decode_opts. */
    const trace_column_layout &get_layout() const;

    /** Header matching get_layout() columns (e.g. for the debug window). */
    void format_column_header(char *buf, size_t buflen) const;

    bool load_labels_from_file(const std::string &filename);

    void clear_labels();

    void set_cpu_type(processor_type type) { cpu_type = type; }
    const char *get_label(uint32_t address);
};
