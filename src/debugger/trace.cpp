#include "debugger/trace.hpp"
#include "debugger/TraceDisplayOptions.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>

bool save_trace(const system_trace_buffer &trace, const std::string &filename) {
    printf("Saving trace to file: %s\n", filename.c_str());
    std::ofstream file(filename, std::ios::binary);
    if (!file.is_open()) {
        fprintf(stderr, "Warning: Could not open trace file for writing: %s\n", filename.c_str());
        return false;
    }
    trace.visit_spans(0, trace.count(), [&](const system_trace_entry_t *entries, size_t count) {
        file.write(reinterpret_cast<const char *>(entries),
                   static_cast<std::streamsize>(count * sizeof(*entries)));
    });
    file.close();
    return static_cast<bool>(file);
}

bool TraceDisplayOptions::load_labels_from_file(const std::string &filename) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        fprintf(stderr, "Warning: Could not open label file: %s\n", filename.c_str());
        return false;
    }

    std::string line;
    int line_count = 0;
    while (std::getline(file, line)) {
        line_count++;

        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }

        std::istringstream iss(line);
        std::string prefix;
        std::string addr_str;
        std::string label;

        if (!(iss >> prefix >> addr_str >> label)) {
            continue;
        }

        if (prefix != "al") {
            continue;
        }

        uint32_t address = 0;
        try {
            address = std::stoul(addr_str, nullptr, 16);
        } catch (...) {
            fprintf(stderr, "Warning: Invalid address '%s' on line %d\n", addr_str.c_str(), line_count);
            continue;
        }

        if (!label.empty() && label[0] == '.') {
            label = label.substr(1);
        }
        size_t pos = label.find("_0");
        if (pos != std::string::npos) {
            label = label.substr(0, pos);
        }

        labels[address] = label;
        if ((address >= 0xFF'C000) && (address < 0xFF'FFFF)) {
            labels[address & 0xFFFF] = label;
        }
    }

    file.close();
    printf("Loaded %zu labels from %s\n", labels.size(), filename.c_str());
    return true;
}

const char *TraceDisplayOptions::get_label(uint32_t address) const {
    auto it = labels.find(address);
    if (it != labels.end()) {
        return it->second.c_str();
    }
    return nullptr;
}
