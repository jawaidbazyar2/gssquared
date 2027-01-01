#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

// Shared by the debugger's trace pane and monitor. Offline readers own a separate copy.
struct TraceDisplayOptions {
    bool show_opbytes = false;
    std::unordered_map<uint32_t, std::string> labels;

    bool load_labels_from_file(const std::string &filename);
    const char *get_label(uint32_t address) const;
};
