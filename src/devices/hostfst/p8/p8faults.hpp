#pragma once
#include "p8write.hpp"
#include <charconv>

namespace p8 {

// Test controls belong to one adapter. No guest-visible switch or sentinel
// file can enable faults. Only a quota triggers recursive directory scans.
struct Faults {
    unsigned quota = 0;
    unsigned chunk = 0;
    int until_full = -1;
    bool fail_flush = false, fail_close = false;

    static bool number(const std::string &s, unsigned &n) {
        const char *end = s.data()+s.size();
        auto result = std::from_chars(s.data(),end,n);
        return result.ec == std::errc() && result.ptr == end && n <= 65535;
    }

    bool configure() {
        const char *limit = getenv("GS2_P8_HOST_QUOTA");
        if (limit && (!number(limit,quota) || !quota)) return false;
        const char *spec = getenv("GS2_P8_HOST_FAULT");
        if (!spec) return true;
        std::string s(spec);
        while (true) {
            auto comma = s.find(',');
            auto token = s.substr(0,comma);
            unsigned n = 0;
            if (token=="flush") fail_flush = true;
            else if (token=="close") fail_close = true;
            else if (token.compare(0,6,"short:")==0 && number(token.substr(6),n) && n) chunk = n;
            else if (token.compare(0,7,"enospc:")==0 && number(token.substr(7),n)) until_full = n;
            else return false;
            if (comma==std::string::npos) return true;
            s.erase(0,comma+1);
        }
    }

    ssize_t write(int fd, const uint8_t *data, unsigned len, unsigned mark) {
        if (!until_full) {
            until_full = -1;
            errno = ENOSPC;
            return -1;
        }
        if (chunk) len = std::min(len,chunk);
        if (until_full > 0) len = std::min(len,unsigned(until_full));
        ssize_t n = pwrite(fd,data,len,mark);
        if (n>0 && until_full>0) until_full -= n;
        return n;
    }

    // Count each visible directory once. Never follow links or descend
    // past the MLI pathname limit. Include a prospective CREATE's slot.
    int usage(int dir, unsigned &used, const std::string &path="/HOST",
              const std::string &parent="") const {
        Listing entries;
        if (int err = scan(dir,entries)) return err;
        unsigned count = 0;
        for (const auto &[key,item] : entries) {
            if (item.name.empty() || item.size>0xffffff) continue;
            ++count;
            if (item.directory && path.size()+1+key.size()<=64) {
                Descriptor child;
                if (int err = open_child(dir,item,child)) return err;
                if (int err = usage(child.fd,used,path+"/"+key,parent)) return err;
            } else used += item.blocks();
            if (used>quota) return 0;
        }
        used += directory_size(count+(path==parent))/512;
        return 0;
    }

    // Find the largest affordable EOF. Growth can require both a data
    // block and index blocks. Already allocated bytes remain writable.
    int capacity(int root, unsigned size, unsigned &length) const {
        if (!quota || length<=size) return 0;
        unsigned used = 0;
        if (int err = usage(root,used)) return err;
        Entry file;
        file.size = size;
        unsigned budget = file.blocks() + quota - std::min(quota,used);
        unsigned low = size, high = length;
        while (low<high) {
            file.size = (low+high+1)/2;
            if (file.blocks()<=budget) low = file.size;
            else high = file.size-1;
        }
        length = low;
        return 0;
    }
};

} // namespace p8
