#include <cstdint>
#include <fstream>
#include <sstream>

#include "util/HexDecode.hpp"
#include "debugger/trace.hpp"

static size_t round_up_pow2(size_t n) {
    if (n <= 1) return 1;
    size_t p = 1;
    while (p < n) {
        p <<= 1;
    }
    return p;
}

system_trace_buffer::system_trace_buffer(size_t capacity, processor_type cpu_type) {
    size = round_up_pow2(capacity);
    mask = size - 1;
    entries = new system_trace_entry_t[size];
    head = 0;
    set_cpu_type(cpu_type);
}

system_trace_buffer::~system_trace_buffer() {
    if (entries != nullptr) {
        delete[] entries;
    }
}

bool system_trace_buffer::save_to_file(const std::string &filename) {
    size_t n = count();
    size_t start = tail_index();
    printf("Saving trace to file: %s\n", filename.c_str());
    printf("Head: %zu, Tail: %zu, Count: %zu, Size: %zu\n", head_index(), start, n, size);
    std::ofstream file(filename, std::ios::binary);
    if (!file.is_open()) {
        fprintf(stderr, "Warning: Could not open trace file for writing: %s\n", filename.c_str());
        return false;
    }
    if (n > 0) {
        size_t first = n < (size - start) ? n : (size - start);
        file.write(reinterpret_cast<const char *>(&entries[start]),
                   static_cast<std::streamsize>(first * sizeof(system_trace_entry_t)));
        size_t second = n - first;
        if (second > 0) {
            file.write(reinterpret_cast<const char *>(&entries[0]),
                       static_cast<std::streamsize>(second * sizeof(system_trace_entry_t)));
        }
    }
    file.close();
    return static_cast<bool>(file);
}

void system_trace_buffer::read_from_file(const std::string &filename) {
    std::ifstream file(filename, std::ios::binary);
    file.read(reinterpret_cast<char *>(entries),
              static_cast<std::streamsize>(sizeof(system_trace_entry_t) * size));
    size_t read_entries = static_cast<size_t>(file.gcount()) / sizeof(system_trace_entry_t);
    head = read_entries;
    file.close();
}

bool system_trace_buffer::load_labels_from_file(const std::string &filename) {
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

const char *system_trace_buffer::get_label(uint32_t address) {
    auto it = labels.find(address);
    if (it != labels.end()) {
        return it->second.c_str();
    }
    return nullptr;
}

void system_trace_buffer::clear_labels() {
    labels.clear();
}
