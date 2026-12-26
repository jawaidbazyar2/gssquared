#pragma once

#include "devices/hostfst/host_common.h"
#include <algorithm>
#include <cstdint>
#include <dirent.h>
#include <map>
#include <memory>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/xattr.h>
#endif

namespace p8 {

struct Descriptor {
    int fd = -1;
    explicit Descriptor(int value = -1) : fd(value) {}
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    ~Descriptor() { reset(); }
    void reset(int value = -1) {
        if (fd >= 0) close(fd);
        fd = value;
    }
    int release() { return std::exchange(fd, -1); }
};

inline std::string fold(std::string name) {
    for (auto &c : name) if (c >= 'a' && c <= 'z') c -= 32;
    return name;
}

inline bool valid(const std::string &name) {
    return !name.empty() && name.size() <= 15 && name[0] >= 'A' && name[0] <= 'Z' &&
        name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.") == std::string::npos;
}

inline unsigned case_bits(const std::string &name) {
    unsigned bits = 0;
    for (size_t i = 0; i < name.size(); ++i)
        if (name[i] >= 'a' && name[i] <= 'z') bits |= 0x4000 >> i;
    return bits ? bits | 0x8000 : 0;
}

struct Entry {
    std::string name;
    uint8_t access = 0xc3;
    unsigned size = 0, type = 6, aux = 0;
    uint32_t created = 0, modified = 0;
    bool directory = false;

    unsigned blocks() const {
        unsigned n = std::max(1u, (size + 511) / 512);
        return directory || n <= 1 ? n : n <= 256 ? n + 1 : n + 1 + (n + 255) / 256;
    }
    unsigned storage() const {
        if (directory) return 0x0d;
        return size <= 512 ? 1 : size <= 131072 ? 2 : 3;
    }
    int translation() const {
        if (directory) return translate_none;
        if (g_cfg_host_merlin && type == 4 && name.size() >= 3 &&
            name.compare(name.size()-2, 2, ".S") == 0) return translate_merlin;
        if (g_cfg_host_crlf && (type == 4 || type == 0xb0)) return translate_crlf;
        return translate_none;
    }
};

using Listing = std::map<std::string, Entry>;

inline bool eligible(const struct stat &st) {
    return S_ISDIR(st.st_mode) || (S_ISREG(st.st_mode) && st.st_nlink == 1);
}

// Reopen "." instead of dup() so concurrent scans never share a seek position.
// Only enumerated names can reach openat. Empty names mark case collisions.
inline int scan(int dir, Listing &entries) {
    Descriptor cursor(openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (cursor.fd < 0) return 0x27;
    std::unique_ptr<DIR, decltype(&closedir)> stream(fdopendir(cursor.fd), closedir);
    if (!stream) return 0x27;
    cursor.release();
    for (;;) {
        errno = 0;
        auto *item = readdir(stream.get());
        if (!item) return errno ? 0x27 : 0;
        auto key = fold(item->d_name);
        if (!valid(key)) continue;
        struct stat st{};
        if (fstatat(dir, item->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
            if (errno == ENOENT) continue;
            return 0x27;
        }
        if (!eligible(st)) continue;
        auto [it, inserted] = entries.try_emplace(key);
        if (!inserted) {
            it->second.name.clear();
            continue;
        }
        if (entries.size() > 65535) return 0x54;
        it->second.name = item->d_name;
        it->second.directory = S_ISDIR(st.st_mode);
        if (!it->second.directory)
            it->second.size = st.st_size > 0xffffff ? 0x1000000 : unsigned(st.st_size);
    }
}

inline int open_child(int dir, const Entry &item, Descriptor &child) {
    if (item.name.empty()) return 0x47;
    if (item.size > 0xffffff) return 0x4d;
    int flags = O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
    if (item.directory) flags |= O_DIRECTORY;
    child.reset(openat(dir, item.name.c_str(), flags));
    if (child.fd < 0) return errno == ENOENT ? 0x46 : 0x4e;
    struct stat st{};
    if (fstat(child.fd, &st) || !eligible(st) || bool(S_ISDIR(st.st_mode)) != item.directory)
        return 0x4e;
    return 0;
}

// Resolve one component at a time against already-open directories. Never
// follow a host symlink, including one substituted between scan and open.
inline int resolve(int root, const std::string &path, Descriptor &object, Entry &item) {
    item.name = "HOST";
    item.directory = true;
    if (path == "/HOST") {
        object.reset(dup(root));
        return object.fd < 0 ? 0x27 : 0;
    }
    size_t start = 6;
    for (;;) {
        size_t end = path.find('/', start);
        auto key = path.substr(start, end - start);
        if (!valid(key)) return 0x40;
        int dir = object.fd < 0 ? root : object.fd;
        Listing names;
        if (int err = scan(dir, names)) return err;
        auto found = names.find(key);
        if (found == names.end()) return end == std::string::npos ? 0x46 : 0x44;
        item = found->second;
        if (end != std::string::npos && !item.directory) return 0x44;
        Descriptor next;
        if (int err = open_child(dir, item, next)) return err;
        object.reset(next.release());
        if (end == std::string::npos) return 0;
        start = end + 1;
    }
}

// Mirror the Unix Host FST metadata rules on the pinned descriptor. Calling
// its pathname-based stat/getxattr here would reopen an untrusted path.
inline int describe(int fd, Entry &item) {
    struct stat st{};
    if (fstat(fd, &st)) return 0x27;
    item.modified = host_convert_date_time(st.st_mtime);
#ifdef __APPLE__
    item.created = host_convert_date_time(st.st_birthtime);
#else
    item.created = host_convert_date_time(st.st_ctime);
#endif
#ifdef __APPLE__
    uint8_t attributes[5];
    ssize_t len = fgetxattr(fd, "org.gssquared.prodos", attributes, 5, 0, 0);
    if (len == 5) {
        item.access = attributes[0] & 0xe7;
        uint32_t date = 0;
        for (int i = 4; i; --i) date = (date << 8) | attributes[i];
        if (date) item.created = date;
    } else if (len >= 0 || (errno != ENOATTR && errno != ENOTSUP)) return 0x27;
#endif
    if (item.directory) {
        item.type = 0x0f;
        return 0;
    }
    if (st.st_size > 0xffffff) return 0x4d;
    item.size = unsigned(st.st_size);
    file_info fi{};
    fi.file_type = 6;
    ssize_t n = -1;
#ifdef __APPLE__
    n = fgetxattr(fd, "com.apple.FinderInfo", fi.finder_info, 32, 0, 0);
#elif defined(__linux__)
    n = fgetxattr(fd, "user.com.apple.FinderInfo", fi.finder_info, 32);
#endif
    if (n == 16 || n == 32)
        host_finder_info_to_filetype(fi.finder_info, &fi.file_type, &fi.aux_type);
    else
        host_synthesize_file_xinfo(item.name.c_str(), &fi);
    item.type = fi.file_type;
    item.aux = fi.aux_type;
    return 0;
}

inline unsigned directory_size(unsigned count) {
    return 512 * ((count + 13) / 13);
}

// Only count the immediate children of listed directories for their EOF.
// Never recursively inventory the entire share.
inline int list(int dir, Listing &entries) {
    if (int err = scan(dir, entries)) return err;
    for (auto it = entries.begin(); it != entries.end();) {
        auto &item = it->second;
        if (item.name.empty() || item.size > 0xffffff) {
            it = entries.erase(it);
            continue;
        }
        Descriptor child;
        if (int err = open_child(dir, item, child)) return err;
        if (int err = describe(child.fd, item)) return err;
        if (item.directory) {
            Listing children;
            if (int err = scan(child.fd, children)) return err;
            unsigned count = 0;
            for (const auto &[key, entry] : children)
                if (!entry.name.empty() && entry.size <= 0xffffff) ++count;
            item.size = directory_size(count);
        }
        ++it;
    }
    return 0;
}

} // namespace p8
