#include "debugger/Monitor.hpp"
#include "debugger/DebugVideoView.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <iomanip>
#include <iostream>
#include <sstream>

void Monitor::bind(MMU *mmu, MemoryWatch *watches, BreakpointTable *breakpoints, Disassembler *disasm,
                   std::vector<std::string> *debug_displays, system_trace_buffer *trace_buffer,
                   DebugVideoViews *video_views, DebugMemory *device_memory) {
    mmu_ = mmu;
    watches_ = watches;
    breakpoints_ = breakpoints;
    disasm_ = disasm;
    debug_displays_ = debug_displays;
    trace_ = trace_buffer;
    video_views_ = video_views;
    device_memory_ = device_memory;
}

const std::vector<std::string> &Monitor::execute(const std::string &line) {
    output_.clear();
    nodes_.clear();
    parse(line);
    dump_nodes();
    dispatch();
    return output_;
}

void Monitor::addOutput(const std::vector<std::string> &lines) {
    output_.insert(output_.end(), lines.begin(), lines.end());
}

void Monitor::addOutput(const std::string &line) {
    output_.push_back(line);
}

mon_cmd_type_t Monitor::lookup_cmd(const std::string &cmd) {
    if (cmd == "set") return MON_CMD_SET;
    if (cmd == "load") return MON_CMD_LOAD;
    if (cmd == "save") return MON_CMD_SAVE;
    if (cmd == "move") return MON_CMD_MOVE;
    if (cmd == "verify") return MON_CMD_VERIFY;
    if (cmd == "watch") return MON_CMD_WATCH;
    if (cmd == "nowatch") return MON_CMD_NOWATCH;
    if (cmd == "dump") return MON_CMD_DUMP;
    if (cmd == "help") return MON_CMD_HELP;
    if (cmd == "bp") return MON_CMD_BP;
    if (cmd == "bpd") return MON_CMD_BPD;
    if (cmd == "bpr") return MON_CMD_BPR;
    if (cmd == "bpi") return MON_CMD_BPI;
    if (cmd == "nobp") return MON_CMD_NOBP;
    if (cmd == "list") return MON_CMD_LIST;
    if (cmd == "l") return MON_CMD_LIST;
    if (cmd == "map") return MON_CMD_MAP;
    if (cmd == "debug") return MON_CMD_DEBUG;
    if (cmd == "nodebug") return MON_CMD_NODEBUG;
    if (cmd == "sload") return MON_CMD_SLOAD;
    if (cmd == "sclear") return MON_CMD_SCLEAR;
    if (cmd == "slookup") return MON_CMD_SLOOKUP;
    if (cmd == "trsave") return MON_CMD_TRSAVE;
    if (cmd == "m") return MON_CMD_M;
    if (cmd == "x") return MON_CMD_X;
    if (cmd == "video") return MON_CMD_VIDEO;
    if (cmd == "novideo") return MON_CMD_NOVIDEO;
    return MON_CMD_UNKNOWN;
}

void Monitor::dump_nodes() const {
    for (const auto &node : nodes_) {
        std::cout << "node type:" << node.type << " ";
        switch (node.type) {
            case MON_NODE_TYPE_STRING:
                std::cout << "  string: " << node.val_string << std::endl;
                break;
            case MON_NODE_TYPE_NUMBER:
                std::cout << "  number: " << std::hex << node.val_number << std::dec << std::endl;
                break;
            case MON_NODE_TYPE_ADDRESS_SET:
                std::cout << "  address: " << std::hex << node.val_address << std::dec << " (SET)" << std::endl;
                break;
            case MON_NODE_TYPE_RANGE:
                std::cout << "  range: " << std::hex << node.val_range.lo << " - " << node.val_range.hi << std::dec
                          << std::endl;
                break;
            case MON_NODE_TYPE_COMMAND:
                std::cout << "  command: " << node.val_string << "(" << node.val_cmd << ")" << std::endl;
                break;
        }
    }
}

bool Monitor::is_hex(const std::string &s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); });
}

std::string Monitor::format_addr(uint32_t addr) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%02X/%04X", (addr >> 16) & 0xFF, addr & 0xFFFF);
    return std::string(buf);
}

std::string Monitor::format_range(uint32_t lo, uint32_t hi) {
    char buf[32];
    uint8_t lo_bank = (lo >> 16) & 0xFF;
    uint8_t hi_bank = (hi >> 16) & 0xFF;
    if (lo_bank == hi_bank) {
        snprintf(buf, sizeof(buf), "%02X/%04X.%04X", lo_bank, lo & 0xFFFF, hi & 0xFFFF);
    } else {
        snprintf(buf, sizeof(buf), "%02X/%04X.%02X/%04X", lo_bank, lo & 0xFFFF, hi_bank, hi & 0xFFFF);
    }
    return std::string(buf);
}

uint32_t Monitor::as_address(uint32_t v) const {
    if (v <= 0xFFFF) {
        return (static_cast<uint32_t>(last_bank_) << 16) | v;
    }
    return v;
}

bool Monitor::parse_addr_token(const std::string &tok, uint32_t *out) {
    if (tok.empty() || out == nullptr) {
        return false;
    }
    size_t slash = tok.find('/');
    if (slash != std::string::npos) {
        std::string bank_str = tok.substr(0, slash);
        std::string addr_str = tok.substr(slash + 1);
        if (!is_hex(bank_str) || !is_hex(addr_str)) {
            return false;
        }
        uint32_t bank = static_cast<uint32_t>(std::stoul(bank_str, nullptr, 16));
        uint32_t addr = static_cast<uint32_t>(std::stoul(addr_str, nullptr, 16));
        if (bank > 0xFF || addr > 0xFFFF) {
            return false;
        }
        last_bank_ = static_cast<uint8_t>(bank);
        *out = (bank << 16) | addr;
        return true;
    }
    if (!is_hex(tok)) {
        return false;
    }
    *out = static_cast<uint32_t>(std::stoul(tok, nullptr, 16));
    return true;
}

bool Monitor::parse_range_token(const std::string &tok, mon_range_t *out) {
    if (tok.empty() || out == nullptr) {
        return false;
    }
    size_t dot = tok.find('.');
    if (dot == std::string::npos) {
        return false;
    }
    std::string lo_part = tok.substr(0, dot);
    std::string hi_str = tok.substr(dot + 1);
    if (!is_hex(hi_str)) {
        return false;
    }
    uint32_t hi_off = static_cast<uint32_t>(std::stoul(hi_str, nullptr, 16));
    if (hi_off > 0xFFFF) {
        return false;
    }

    size_t slash = lo_part.find('/');
    if (slash != std::string::npos) {
        std::string bank_str = lo_part.substr(0, slash);
        std::string lo_str = lo_part.substr(slash + 1);
        if (!is_hex(bank_str) || !is_hex(lo_str)) {
            return false;
        }
        uint32_t bank = static_cast<uint32_t>(std::stoul(bank_str, nullptr, 16));
        uint32_t lo_off = static_cast<uint32_t>(std::stoul(lo_str, nullptr, 16));
        if (bank > 0xFF || lo_off > 0xFFFF) {
            return false;
        }
        last_bank_ = static_cast<uint8_t>(bank);
        out->lo = (bank << 16) | lo_off;
        out->hi = (bank << 16) | hi_off;
        return true;
    }

    if (!is_hex(lo_part)) {
        return false;
    }
    uint32_t lo_off = static_cast<uint32_t>(std::stoul(lo_part, nullptr, 16));
    if (lo_off > 0xFFFF) {
        // Absolute-style incomplete range is not supported; require 16-bit offsets.
        return false;
    }
    out->lo = (static_cast<uint32_t>(last_bank_) << 16) | lo_off;
    out->hi = (static_cast<uint32_t>(last_bank_) << 16) | hi_off;
    return true;
}

void Monitor::parse(const std::string &line) {
    std::istringstream iss(line);
    std::vector<std::string> tokens;
    std::string token;

    while (iss >> token) {
        size_t colon_pos = token.find(':');
        if (colon_pos != std::string::npos && colon_pos < token.length() - 1) {
            std::string addr_part = token.substr(0, colon_pos + 1);
            std::string value_part = token.substr(colon_pos + 1);
            tokens.push_back(addr_part);
            tokens.push_back(value_part);
        } else if (!token.empty() && token.back() == 'l') {
            std::string addr_part = token.substr(0, token.length() - 1);
            tokens.push_back("l");
            tokens.push_back(addr_part);
        } else {
            tokens.push_back(token);
        }
    }

    std::cout << "tokens: ";
    for (const auto &t : tokens) {
        std::cout << t << " ";
    }
    std::cout << std::endl;

    for (const std::string &t : tokens) {
        mon_node_entry_t node = {};

        if (t.empty()) continue;

        auto make_unknown = [&]() {
            node.type = MON_NODE_TYPE_COMMAND;
            std::string lower_t = t;
            std::transform(lower_t.begin(), lower_t.end(), lower_t.begin(), ::tolower);
            node.val_string = lower_t;
            node.val_cmd = lookup_cmd(lower_t);
        };

        // Raster coordinates are decimal and never use the sticky address bank.
        if (!nodes_.empty() && nodes_[0].type == MON_NODE_TYPE_COMMAND && nodes_[0].val_cmd == MON_CMD_BPR) {
            node.type = MON_NODE_TYPE_STRING;
            node.val_string = t;
        } else if (t.length() >= 2 && t.front() == '"' && t.back() == '"') {
            node.type = MON_NODE_TYPE_STRING;
            node.val_string = t.substr(1, t.length() - 2);
        } else if (t.back() == ':') {
            std::string addr_str = t.substr(0, t.length() - 1);
            uint32_t addr = 0;
            if (!parse_addr_token(addr_str, &addr)) {
                make_unknown();
            } else {
                node.type = MON_NODE_TYPE_ADDRESS_SET;
                // Incomplete (no BB/): fold sticky bank at parse. BB/ already full.
                node.val_address = (addr_str.find('/') != std::string::npos) ? addr : as_address(addr);
            }
        } else if (t.find('.') != std::string::npos) {
            mon_range_t range{};
            if (parse_range_token(t, &range)) {
                node.type = MON_NODE_TYPE_RANGE;
                node.val_range = range;
            } else {
                make_unknown();
            }
        } else if (t.find('/') != std::string::npos) {
            uint32_t addr = 0;
            if (parse_addr_token(t, &addr)) {
                node.type = MON_NODE_TYPE_NUMBER;
                node.val_number = addr; // already full 24-bit; sticky updated
            } else {
                make_unknown();
            }
        } else if (is_hex(t)) {
            node.type = MON_NODE_TYPE_NUMBER;
            node.val_number = static_cast<uint32_t>(std::stoul(t, nullptr, 16));
        } else {
            make_unknown();
        }

        nodes_.push_back(node);
    }
}

bool Monitor::parse_bp_addr_len(const mon_node_entry_t &node, uint32_t *address, uint32_t *length) const {
    if (node.type == MON_NODE_TYPE_RANGE) {
        *address = node.val_range.lo;
        *length = (node.val_range.hi >= node.val_range.lo) ? (node.val_range.hi - node.val_range.lo + 1) : 1;
        return true;
    }
    if (node.type == MON_NODE_TYPE_NUMBER) {
        *address = as_address(node.val_number);
        *length = 1;
        return true;
    }
    return false;
}

bool Monitor::parse_bp_access(const mon_node_entry_t &node, uint8_t *access) {
    if (node.type != MON_NODE_TYPE_COMMAND) {
        return false;
    }
    if (node.val_string == "r") {
        *access = BP_ACCESS_R;
        return true;
    }
    if (node.val_string == "w") {
        *access = BP_ACCESS_W;
        return true;
    }
    if (node.val_string == "rw") {
        *access = BP_ACCESS_RW;
        return true;
    }
    return false;
}

void Monitor::dispatch() {
    if (nodes_.empty()) {
        addOutput("Error: no command provided");
        return;
    }

    const auto &node0 = nodes_[0];
    switch (node0.type) {
        case MON_NODE_TYPE_NUMBER:
            peek_byte();
            return;
        case MON_NODE_TYPE_ADDRESS_SET:
            poke_bytes();
            return;
        case MON_NODE_TYPE_RANGE:
            dump_range();
            return;
        case MON_NODE_TYPE_COMMAND:
            break;
        default:
            addOutput("Error: unknown command");
            return;
    }

    switch (node0.val_cmd) {
        case MON_CMD_DUMP:
            cmd_dump();
            break;
        case MON_CMD_WATCH:
            cmd_watch();
            break;
        case MON_CMD_NOWATCH:
            cmd_nowatch();
            break;
        case MON_CMD_BP:
            cmd_bp();
            break;
        case MON_CMD_BPD:
            cmd_bpd_bpi(BP_KIND_DATA);
            break;
        case MON_CMD_BPR:
            cmd_bpr();
            break;
        case MON_CMD_BPI:
            cmd_bpd_bpi(BP_KIND_IO);
            break;
        case MON_CMD_NOBP:
            cmd_nobp();
            break;
        case MON_CMD_LIST:
            cmd_list();
            break;
        case MON_CMD_M:
            cmd_mx(true);
            break;
        case MON_CMD_X:
            cmd_mx(false);
            break;
        case MON_CMD_HELP:
            cmd_help();
            break;
        case MON_CMD_SET:
            cmd_set();
            break;
        case MON_CMD_SAVE:
            cmd_save();
            break;
        case MON_CMD_LOAD:
            cmd_load();
            break;
        case MON_CMD_SLOAD:
            cmd_sload();
            break;
        case MON_CMD_SLOOKUP:
            cmd_slookup();
            break;
        case MON_CMD_SCLEAR:
            cmd_sclear();
            break;
        case MON_CMD_TRSAVE:
            cmd_trsave();
            break;
        case MON_CMD_MAP:
            cmd_map();
            break;
        case MON_CMD_MOVE:
            cmd_move();
            break;
        case MON_CMD_DEBUG:
            cmd_debug();
            break;
        case MON_CMD_NODEBUG:
            cmd_nodebug();
            break;
        case MON_CMD_VIDEO:
            cmd_video();
            break;
        case MON_CMD_NOVIDEO:
            cmd_novideo();
            break;
        case MON_CMD_VERIFY:
            break;
        case MON_CMD_UNKNOWN:
        default:
            addOutput("Error: unknown command");
            break;
    }
}

void Monitor::peek_byte() {
    uint32_t address = as_address(nodes_[0].val_number);
    addFormattedOutput("%s: %02X", format_addr(address).c_str(), mmu_->read(address));
}

void Monitor::poke_bytes() {
    uint32_t address = nodes_[0].val_address; // already bank-resolved at parse
    for (size_t i = 1; i < nodes_.size(); i++) {
        const auto &node = nodes_[i];
        if (node.type == MON_NODE_TYPE_NUMBER) {
            mmu_->write(address, static_cast<uint8_t>(node.val_number));
            address++;
        } else {
            addFormattedOutput("Error: unexpected value type: %d", node.type);
            return;
        }
    }
}

void Monitor::dump_range() {
    uint32_t address = nodes_[0].val_range.lo;
    while (address <= nodes_[0].val_range.hi) {
        std::ostringstream line;
        line << format_addr(address) << ": ";
        line << std::hex << std::uppercase << std::setfill('0');

        for (int i = 0; i < 16; i++) {
            if (address + i <= nodes_[0].val_range.hi) {
                line << std::setw(2) << (int)mmu_->read(address + i) << " ";
            } else {
                line << "   ";
            }
        }
        line << " ";

        for (int i = 0; i < 16; i++) {
            if (address + i <= nodes_[0].val_range.hi) {
                uint8_t val = mmu_->read(address + i);
                val &= 0x7F;
                if (val < 32 || val > 126) {
                    line << ".";
                } else {
                    line << (char)val;
                }
            } else {
                line << " ";
            }
        }

        addOutput(line.str());
        address += 16;
    }
    addOutput("");
}

bool Monitor::device_range(std::string &space, uint32_t &start, uint32_t &end) {
    if (!device_memory_ || nodes_.size() != 3 || nodes_[1].type != MON_NODE_TYPE_STRING) {
        addOutput("Usage: dump/watch \"space\" BB/AAAA.BBBB");
        return false;
    }
    space = nodes_[1].val_string;
    const auto *entry = device_memory_->find(space);
    if (!entry) {
        addOutput("Error: no such device memory");
        return false;
    }
    if (nodes_[2].type == MON_NODE_TYPE_RANGE) {
        start = nodes_[2].val_range.lo;
        end = nodes_[2].val_range.hi;
    } else if (nodes_[2].type == MON_NODE_TYPE_NUMBER) {
        start = end = as_address(nodes_[2].val_number);
    } else {
        addOutput("Error: expected device address or range");
        return false;
    }
    if (end < start || end >= entry->size) {
        addOutput("Error: range is outside device memory");
        return false;
    }
    return true;
}

// Show a card's memory in the rows of dump_range, or list the cards' memories.
void Monitor::cmd_dump() {
    if (nodes_.size() == 1) {
        addOutput("Device memory spaces:");
        if (device_memory_)
            for (const auto &space : device_memory_->entries())
                addFormattedOutput("\"%s\" %s", space.name.c_str(), format_range(0, space.size - 1).c_str());
        return;
    }
    std::string space;
    uint32_t start, end;
    if (!device_range(space, start, end)) return;
    std::vector<uint8_t> bytes;
    if (!device_memory_->read(space, start, end - start + 1, bytes)) return;
    addOutput(space);
    for (size_t offset = 0; offset < bytes.size(); offset += 16) {
        std::ostringstream line;
        line << format_addr(start + offset) << ": " << std::hex << std::uppercase << std::setfill('0');
        for (size_t i = 0; i < 16; ++i) {
            if (offset + i < bytes.size()) line << std::setw(2) << int(bytes[offset + i]) << ' ';
            else line << "   ";
        }
        line << ' ';
        for (size_t i = offset; i < std::min(offset + 16, bytes.size()); ++i) {
            const auto c = bytes[i] & 0x7f;
            line << char(c < 32 || c > 126 ? '.' : c);
        }
        addOutput(line.str());
    }
}

void Monitor::cmd_watch() {
    if (!watches_) {
        return;
    }
    if (nodes_.size() < 2) {
        addOutput("Current memory watches:");
        for (const auto &watch : *watches_) {
            std::ostringstream line;
            line << "[" << watch.id << "] ";
            if (!watch.space.empty()) line << '"' << watch.space << "\" ";
            if (watch.end != watch.start) {
                line << format_range(watch.start, watch.end);
            } else {
                line << format_addr(watch.start);
            }
            addOutput(line.str());
        }
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type == MON_NODE_TYPE_STRING) {
        std::string space;
        uint32_t start, end;
        if (device_range(space, start, end))
            addFormattedOutput("Watch id=%u set", watches_->add(start, end, space));
        return;
    }
    uint32_t id = 0;
    if (node1.type == MON_NODE_TYPE_RANGE) {
        id = watches_->add(node1.val_range.lo, node1.val_range.hi);
    } else if (node1.type == MON_NODE_TYPE_NUMBER) {
        uint32_t address = as_address(node1.val_number);
        id = watches_->add(address, address);
    } else {
        addOutput("Error: expected range as first argument");
        return;
    }
    addFormattedOutput("Watch id=%u set", id);
}

void Monitor::cmd_nowatch() {
    if (!watches_) {
        return;
    }
    if (nodes_.size() < 2) {
        addOutput("Error: expected watch id");
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type == MON_NODE_TYPE_NUMBER) {
        if (!watches_->remove(node1.val_number)) {
            addOutput("Error: unknown watch id");
        }
    } else {
        addOutput("Error: expected watch id");
    }
}

void Monitor::cmd_bp() {
    if (!breakpoints_) {
        return;
    }
    if (nodes_.size() < 2) {
        addOutput("Current breakpoints:");
        for (const auto &e : breakpoints_->entries()) {
            if (e.kind == BP_KIND_RASTER) {
                const uint32_t v = e.address >> 16;
                const std::string line = v == BP_ANY_LINE ? "*" : std::to_string(v);
                addFormattedOutput("[%u] raster V=%s H=%u", e.id, line.c_str(), e.address & 0xFFFF);
                continue;
            }
            const char *kind_name = "?";
            if (e.kind == BP_KIND_EXEC) {
                kind_name = "exec";
            } else if (e.kind == BP_KIND_DATA) {
                kind_name = "data";
            } else if (e.kind == BP_KIND_IO) {
                kind_name = "io";
            }
            std::ostringstream line;
            line << "[" << e.id << "] " << kind_name << " ";
            if (e.length > 1) {
                line << format_range(e.address, e.address + e.length - 1);
            } else {
                line << format_addr(e.address);
            }
            if (e.kind == BP_KIND_DATA || e.kind == BP_KIND_IO) {
                if (e.access == BP_ACCESS_R) {
                    line << " r";
                } else if (e.access == BP_ACCESS_W) {
                    line << " w";
                } else if (e.access == BP_ACCESS_RW) {
                    line << " rw";
                }
            }
            addOutput(line.str());
        }
        return;
    }
    uint32_t address = 0;
    uint32_t length = 0;
    if (!parse_bp_addr_len(nodes_[1], &address, &length)) {
        addOutput("Error: expected range as first argument");
        return;
    }
    bp_entry_t e{};
    e.kind = BP_KIND_EXEC;
    e.flags = BP_FLAG_ENABLED;
    e.access = BP_ACCESS_NONE;
    e.domain = 0;
    e.address = address;
    e.length = length;
    e.addr_mask = 0xFFFFFFFF;
    e.data_mask = 0xFF;
    const char *err = nullptr;
    uint32_t id = breakpoints_->add(e, &err);
    if (!id) {
        addFormattedOutput("Error: %s", err ? err : "failed to set breakpoint");
    } else {
        addFormattedOutput("Breakpoint id=%u set", id);
    }
}

void Monitor::cmd_bpr() {
    if (!breakpoints_) return;
    auto decimal = [](const std::string &s, uint32_t &out) {
        const char *end = s.data() + s.size();
        const auto result = std::from_chars(s.data(), end, out);
        return result.ec == std::errc{} && result.ptr == end && out < BP_ANY_LINE;
    };
    uint32_t v = BP_ANY_LINE, h = 0;
    if (nodes_.size() < 2 || nodes_.size() > 3 ||
        (nodes_[1].val_string == "*" ? nodes_.size() != 3 : !decimal(nodes_[1].val_string, v)) ||
        (nodes_.size() == 3 && !decimal(nodes_[2].val_string, h))) {
        addOutput("Usage: bpr V [H] or bpr * H (decimal)");
        return;
    }
    bp_entry_t e{};
    e.kind = BP_KIND_RASTER;
    e.flags = BP_FLAG_ENABLED;
    e.address = raster_position(v, h);
    e.length = 1;
    const char *err = nullptr;
    uint32_t id = breakpoints_->add(e, &err);
    if (id) addFormattedOutput("Breakpoint id=%u set", id);
    else addFormattedOutput("Error: %s", err ? err : "failed to set breakpoint");
}

void Monitor::cmd_bpd_bpi(uint8_t kind) {
    if (!breakpoints_) {
        return;
    }
    if (nodes_.size() < 3) {
        addOutput("Error: expected address/range and access (r|w|rw)");
        return;
    }
    uint32_t address = 0;
    uint32_t length = 0;
    uint8_t access = BP_ACCESS_NONE;
    if (!parse_bp_addr_len(nodes_[1], &address, &length)) {
        addOutput("Error: expected range as first argument");
        return;
    }
    if (!parse_bp_access(nodes_[2], &access)) {
        addOutput("Error: expected access r|w|rw");
        return;
    }
    bp_entry_t e{};
    e.kind = kind;
    e.flags = BP_FLAG_ENABLED;
    e.access = access;
    e.domain = 0;
    e.address = address;
    e.length = length;
    e.addr_mask = 0xFFFFFFFF;
    e.data_mask = 0xFF;
    const char *err = nullptr;
    uint32_t id = breakpoints_->add(e, &err);
    if (!id) {
        addFormattedOutput("Error: %s", err ? err : "failed to set breakpoint");
    } else {
        addFormattedOutput("Breakpoint id=%u set", id);
    }
}

void Monitor::cmd_nobp() {
    if (!breakpoints_) {
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type == MON_NODE_TYPE_NUMBER) {
        if (!breakpoints_->clear_id(node1.val_number)) {
            uint32_t address = as_address(node1.val_number);
            bool removed = false;
            for (const auto &e : breakpoints_->entries()) {
                if (e.kind == BP_KIND_EXEC && e.address == address) {
                    breakpoints_->clear_id(e.id);
                    removed = true;
                    break;
                }
            }
            if (!removed) {
                addOutput("Error: unknown breakpoint id/address");
            }
        }
    } else {
        addOutput("Error: expected address as first argument");
    }
}

bool Monitor::parse_reg_width(uint32_t n, bool *is_8bit) {
    if (!is_8bit) {
        return false;
    }
    if (n == 8) {
        *is_8bit = true;
        return true;
    }
    // Monitor numbers are hex: "10" → 0x10, "16" → 0x16; both mean 16-bit width.
    if (n == 0x10 || n == 0x16) {
        *is_8bit = false;
        return true;
    }
    return false;
}

void Monitor::cmd_mx(bool is_m) {
    const char *name = is_m ? "M" : "X";
    bool &flag = is_m ? m_8bit_ : x_8bit_;

    if (nodes_.size() == 1) {
        addFormattedOutput("%s = %d", name, flag ? 8 : 16);
        return;
    }
    if (nodes_.size() != 2 || nodes_[1].type != MON_NODE_TYPE_NUMBER) {
        addFormattedOutput("Error: usage: %s 8|16", is_m ? "m" : "x");
        return;
    }
    bool is_8 = true;
    if (!parse_reg_width(nodes_[1].val_number, &is_8)) {
        addFormattedOutput("Error: width must be 8 or 16 (got %X)", nodes_[1].val_number);
        return;
    }
    flag = is_8;
    addFormattedOutput("%s = %d", name, flag ? 8 : 16);
}

// Show the instructions of a card's processor.
void Monitor::list_device() {
    const auto *space = device_memory_ ? device_memory_->find(nodes_[1].val_string) : nullptr;
    if (!space || !space->list) {
        addOutput("Error: no such processor memory");
        return;
    }
    uint16_t &address = list_address_[space->name];
    if (nodes_.size() > 2) {
        if (nodes_[2].type != MON_NODE_TYPE_NUMBER || nodes_[2].val_number >= space->size) {
            addOutput("Usage: list \"space\" AAAA");
            return;
        }
        address = uint16_t(nodes_[2].val_number);
    }
    addOutput(space->name);
    addOutput(space->list(address, 30));
}

void Monitor::cmd_list() {
    if (nodes_.size() > 1 && nodes_[1].type == MON_NODE_TYPE_STRING) {
        list_device();
        return;
    }
    if (!disasm_) {
        return;
    }
    if (nodes_.size() == 2) {
        const auto &node1 = nodes_[1];
        if (node1.type == MON_NODE_TYPE_NUMBER) {
            disasm_->setAddress(as_address(node1.val_number));
        }
    }
    disasm_->set_mx(m_8bit_, x_8bit_);
    addFormattedOutput("M=%d X=%d", m_8bit_ ? 8 : 16, x_8bit_ ? 8 : 16);
    if (trace_) {
        // Shift columns so PC starts at 0 (monitor has no register columns).
        const trace_column_layout &src = trace_->get_layout();
        trace_column_layout mon = src;
        const int base = src.pc;
        mon.pc = 0;
        mon.opbytes = src.opbytes - base;
        mon.opcode = src.opcode - base;
        mon.operand = src.operand - base;
        mon.eaddr = src.eaddr - base;
        mon.dir = src.dir - base;
        mon.data = src.data - base;
        mon.label = src.label - base;
        disasm_->set_format(mon, trace_->decode_opts.show_opbytes);
    }
    addOutput(disasm_->disassemble(30));
}

void Monitor::cmd_help() {
    addOutput("Addresses: BB/AAAA or BB/AAAA.ZZZZ (bank sticky across commands)");
    addOutput("  Incomplete AAAA / AAAA.ZZZZ reuse last BB; 5+ hex digits = absolute");
    addOutput("watch range_lo.range_hi      - watch memory range");
    addOutput("dump                         - list device memories");
    addOutput("dump \"space\" BB/AAAA.BBBB    - dump device memory");
    addOutput("watch \"space\" BB/AAAA.BBBB   - watch device memory");
    addOutput("watch                        - list watches");
    addOutput("nowatch id                   - remove watch");
    addOutput("bp range_lo.range_hi         - set exec breakpoint");
    addOutput("bpd addr|lo.hi r|w|rw        - data breakpoint");
    addOutput("bpr V [H] or bpr * H         - raster breakpoint (decimal)");
    addOutput("bpi addr|lo.hi r|w|rw        - I/O breakpoint ($C0xx)");
    addOutput("bp                           - list breakpoints");
    addOutput("nobp address                 - remove breakpoint");
    addOutput("set address value [value...] - set memory values");
    addOutput("address:value [value...]     - set memory values");
    addOutput("list (l) address             - disassemble instructions from address");
    addOutput("list (l)                     - continue disassembly");
    addOutput("list \"space\" [AAAA]          - disassemble a card processor's memory");
    addOutput("m 8|16                       - set assumed M width for list (default 8)");
    addOutput("x 8|16                       - set assumed X width for list (default 8)");
    addOutput("m / x                        - show assumed M / X width");
    addOutput("load \"filename\" address      - load memory from file");
    addOutput("save \"filename\" lo.hi        - save memory range to file");
    addOutput("trsave \"filename\"            - save trace buffer to file");
    addOutput("move lo.hi address           - move memory from lo to hi to address");
    addOutput("debug \"displayname\"        - add debug display");
    addOutput("nodebug \"displayname\"      - remove debug display");
    addOutput("video preset|mode [addr] [render] - add Video pane thumbnail");
    addOutput("  presets: text1 text2 80text1 80text2 gr1 gr2 hgr1 hgr2 dhgr1 dhgr2 shr");
    addOutput("  modes: text40 text80 lores40 lores80 lores_7m hires hires_ns dhgr shr");
    addOutput("  render: mono ntsc rgb");
    addOutput("video                        - list video views");
    addOutput("novideo id                   - remove video view");
    addOutput("help                         - this help");
}

void Monitor::cmd_set() {
    const auto &node1 = nodes_[1];
    uint32_t address = as_address(node1.val_number);
    for (size_t i = 2; i < nodes_.size(); i++) {
        const auto &node = nodes_[i];
        if (node.type == MON_NODE_TYPE_NUMBER) {
            mmu_->write(address, static_cast<uint8_t>(node.val_number));
            address++;
        } else {
            addFormattedOutput("Error: unexpected value type: %d", node.type);
            return;
        }
    }
}

void Monitor::cmd_save() {
    const auto &node1 = nodes_[1];
    std::string filename;
    if (node1.type == MON_NODE_TYPE_STRING) {
        filename = node1.val_string;
    } else {
        addOutput("Error: expected string 'filename' as first argument");
        return;
    }
    const auto &node2 = nodes_[2];
    if (node2.type == MON_NODE_TYPE_RANGE) {
        FILE *file = fopen(filename.c_str(), "wb");
        if (file) {
            for (uint32_t i = node2.val_range.lo; i <= node2.val_range.hi; i++) {
                uint8_t val = mmu_->read(i);
                fwrite(&val, 1, 1, file);
            }
            fclose(file);
            addFormattedOutput("Saved %d bytes to %s", node2.val_range.hi - node2.val_range.lo + 1, filename.c_str());
        } else {
            addFormattedOutput("Error: could not open file: %s", filename.c_str());
        }
    } else {
        addOutput("Error: expected range as second argument");
    }
}

void Monitor::cmd_load() {
    const auto &node1 = nodes_[1];
    std::string filename;
    if (node1.type == MON_NODE_TYPE_STRING) {
        filename = node1.val_string;
    } else {
        addOutput("Error: expected string 'filename' as first argument");
        return;
    }
    const auto &node2 = nodes_[2];
    if (node2.type == MON_NODE_TYPE_NUMBER) {
        uint32_t address = as_address(node2.val_number);
        FILE *file = fopen(filename.c_str(), "rb");
        int i = 0;
        if (file) {
            while (!feof(file)) {
                uint8_t val = 0;
                fread(&val, 1, 1, file);
                mmu_->write(address + i, val);
                i++;
            }
            fclose(file);
            addFormattedOutput("Loaded %d bytes from %s to %s - %s", i, filename.c_str(),
                               format_addr(address).c_str(), format_addr(address + i - 1).c_str());
        } else {
            addFormattedOutput("Error: could not open file: %s", filename.c_str());
        }
    }
}

void Monitor::cmd_sload() {
    if (trace_ == nullptr) {
        addOutput("Error: trace buffer not set");
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type != MON_NODE_TYPE_STRING) {
        addOutput("Error: expected string 'filename' as first argument");
        return;
    }
    std::string filename = node1.val_string;
    if (!trace_->load_labels_from_file(filename)) {
        addFormattedOutput("Error: could not load symbol table from file: %s", filename.c_str());
        return;
    }
    addFormattedOutput("Loaded symbol table from %s", filename.c_str());
}

void Monitor::cmd_slookup() {
    const auto &node1 = nodes_[1];
    if (node1.type != MON_NODE_TYPE_NUMBER) {
        addOutput("Error: expected number as first argument");
        return;
    }
    uint32_t address = as_address(node1.val_number);
    addFormattedOutput("%s: %s", format_addr(address).c_str(), trace_->get_label(address));
}

void Monitor::cmd_sclear() {
    trace_->clear_labels();
    addOutput("Cleared symbol table");
}

void Monitor::cmd_trsave() {
    if (trace_ == nullptr) {
        addOutput("Error: trace buffer not set");
        return;
    }
    if (nodes_.size() < 2) {
        addOutput("Usage: trsave \"filename\"");
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type != MON_NODE_TYPE_STRING || node1.val_string.empty()) {
        addOutput("Error: expected string 'filename' as first argument");
        return;
    }
    const std::string &filename = node1.val_string;
    if (!trace_->save_to_file(filename)) {
        addFormattedOutput("Error: could not save trace to file: %s", filename.c_str());
        return;
    }
    addFormattedOutput("Saved %zu trace entries to %s", trace_->count(), filename.c_str());
}

void Monitor::cmd_map() {
    if (nodes_.size() == 1) {
        int pages[] = {0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9,
                       0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD0, 0xE0};
        addFormattedOutput("Page %10s | %10s", "read", "write");
        for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
            addFormattedOutput("$%02X: %10s | %10s", pages[i], mmu_->get_read_d(pages[i]), mmu_->get_write_d(pages[i]));
        }
    } else {
        const auto &node1 = nodes_[1];
        addFormattedOutput("Page %10s | %10s", "read", "write");

        int pg_lo = 0, pg_hi = 0;
        if (node1.type == MON_NODE_TYPE_NUMBER) {
            pg_lo = node1.val_number;
            pg_hi = node1.val_number;
        } else if (node1.type == MON_NODE_TYPE_RANGE) {
            pg_lo = node1.val_range.lo;
            pg_hi = node1.val_range.hi;
        } else {
            addOutput("Error: expected number or range as first argument");
            return;
        }
        for (int i = pg_lo; i <= pg_hi; i++) {
            addFormattedOutput("$%02X: %10s | %10s", i, mmu_->get_read_d(i), mmu_->get_write_d(i));
        }
    }
}

void Monitor::cmd_move() {
    if (nodes_.size() < 3) {
        addOutput("Usage: move lo.hi address");
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type != MON_NODE_TYPE_RANGE) {
        addOutput("Error: expected range as first argument");
        return;
    }
    const auto &node2 = nodes_[2];
    if (node2.type != MON_NODE_TYPE_NUMBER) {
        addOutput("Error: expected address as second argument");
        return;
    }
    uint32_t dest = as_address(node2.val_number);
    for (uint32_t i = node1.val_range.lo; i <= node1.val_range.hi; i++) {
        mmu_->write(dest + (i - node1.val_range.lo), mmu_->read(i));
    }
    addFormattedOutput("Moved %d bytes from %s to %s", node1.val_range.hi - node1.val_range.lo + 1,
                       format_addr(node1.val_range.lo).c_str(), format_addr(dest).c_str());
}

void Monitor::cmd_debug() {
    if (!watches_ || !debug_displays_) {
        return;
    }
    if (nodes_.size() == 1) {
        addOutput("Current debug displays:");
        for (auto &display : *debug_displays_) {
            addOutput(display);
        }
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type != MON_NODE_TYPE_STRING) {
        addOutput("Error: expected string as second argument");
        return;
    }
    debug_displays_->push_back(node1.val_string);
    addFormattedOutput("Added debug display: %s", node1.val_string.c_str());
}

void Monitor::cmd_nodebug() {
    if (!watches_ || !debug_displays_) {
        return;
    }
    const auto &node1 = nodes_[1];
    if (node1.type != MON_NODE_TYPE_STRING) {
        addOutput("Error: expected string as second argument");
        return;
    }
    debug_displays_->erase(std::remove(debug_displays_->begin(), debug_displays_->end(), node1.val_string),
                           debug_displays_->end());
}

static video_decode_mode_t parse_decode_mode(const std::string &s) {
    std::string n = s;
    std::transform(n.begin(), n.end(), n.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (n == "text40") return video_decode_mode_t::TEXT40;
    if (n == "text80") return video_decode_mode_t::TEXT80;
    if (n == "lores40") return video_decode_mode_t::LORES40;
    if (n == "lores_7m") return video_decode_mode_t::LORES_7M;
    if (n == "lores80") return video_decode_mode_t::LORES80;
    if (n == "hires") return video_decode_mode_t::HIRES;
    if (n == "hires_ns" || n == "hires_noshift") return video_decode_mode_t::HIRES_NOSHIFT;
    if (n == "dhgr") return video_decode_mode_t::DHGR;
    if (n == "shr") return video_decode_mode_t::SHR;
    return video_decode_mode_t::HIRES;
}

static bool is_decode_mode_token(const std::string &s) {
    std::string n = s;
    std::transform(n.begin(), n.end(), n.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return n == "text40" || n == "text80" || n == "lores40" || n == "lores80" ||
           n == "lores_7m" || n == "hires" ||
           n == "hires_ns" || n == "hires_noshift" || n == "dhgr" || n == "shr";
}

static video_render_mode_t parse_render_mode(const std::string &s) {
    std::string n = s;
    std::transform(n.begin(), n.end(), n.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (n == "mono") return video_render_mode_t::MONO;
    if (n == "ntsc") return video_render_mode_t::NTSC;
    return video_render_mode_t::RGB;
}

void Monitor::cmd_video() {
    if (!video_views_) {
        addOutput("Error: video views unavailable");
        return;
    }
    if (nodes_.size() == 1) {
        addOutput("Current video views:");
        for (const auto &v : *video_views_) {
            addFormattedOutput("[%u] %s %s %s", v.id, DebugVideoView::decode_name(v.decode),
                               format_addr(v.address).c_str(), DebugVideoView::render_name(v.render));
        }
        return;
    }

    // video <preset>
    // video <mode> [addr] [render]
    std::string token;
    if (nodes_[1].type == MON_NODE_TYPE_STRING) {
        token = nodes_[1].val_string;
    } else if (nodes_[1].type == MON_NODE_TYPE_COMMAND) {
        token = nodes_[1].val_string;
    } else {
        addOutput("Usage: video preset | video mode [addr] [mono|ntsc|rgb]");
        return;
    }

    DebugVideoView scratch;
    if (scratch.apply_preset(token)) {
        uint32_t id = video_views_->add_preset(token);
        if (id) {
            addFormattedOutput("Added video view [%u] preset %s", id, token.c_str());
        } else {
            addOutput("Error: unknown preset");
        }
        return;
    }

    if (!is_decode_mode_token(token)) {
        addOutput("Error: unknown preset or mode");
        return;
    }

    video_decode_mode_t dec = parse_decode_mode(token);
    uint32_t addr = 0x2000;
    video_render_mode_t ren = video_render_mode_t::RGB;

    size_t i = 2;
    if (i < nodes_.size() && nodes_[i].type == MON_NODE_TYPE_NUMBER) {
        addr = as_address(nodes_[i].val_number);
        i++;
    }
    if (i < nodes_.size()) {
        std::string rtok;
        if (nodes_[i].type == MON_NODE_TYPE_STRING || nodes_[i].type == MON_NODE_TYPE_COMMAND) {
            rtok = nodes_[i].val_string;
            ren = parse_render_mode(rtok);
        }
    }

    uint32_t id = video_views_->add(dec, addr, ren);
    addFormattedOutput("Added video view [%u] %s %s %s", id, DebugVideoView::decode_name(dec),
                       format_addr(addr).c_str(), DebugVideoView::render_name(ren));
}

void Monitor::cmd_novideo() {
    if (!video_views_) {
        addOutput("Error: video views unavailable");
        return;
    }
    if (nodes_.size() < 2 || nodes_[1].type != MON_NODE_TYPE_NUMBER) {
        addOutput("Error: expected video view id");
        return;
    }
    uint32_t id = nodes_[1].val_number;
    if (!video_views_->remove(id)) {
        addOutput("Error: unknown video view id");
        return;
    }
    addFormattedOutput("Removed video view [%u]", id);
}
