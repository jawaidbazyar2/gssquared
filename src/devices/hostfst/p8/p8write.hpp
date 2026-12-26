#pragma once
#include "p8files.hpp"
#include <sys/statvfs.h>

namespace p8 {

inline int failure(int e = errno) {
    switch (e) {
    case EEXIST: return 0x47;
    case ENOENT: return 0x46;
    case ENOSPC: case EDQUOT: return 0x48;
    case EFBIG: return 0x4d;
    case EBUSY: return 0x50;
    case ENOTEMPTY: case EACCES: case EPERM: case EROFS: case ELOOP: return 0x4e;
    default: return 0x27;
    }
}

inline bool same(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

// Keep the parent pinned for the final, single-component operation.
struct Parent {
    Descriptor dir;
    std::string leaf;

    int lookup(int root, const std::string &path) {
        auto split = path.rfind('/');
        leaf = path.substr(split+1);
        if (split < 5 || !valid(leaf)) return 0x40;
        Entry parent;
        int err = resolve(root, path.substr(0,split), dir, parent);
        if (err) return err == 0x46 ? 0x44 : err;
        if (!parent.directory) return 0x44;
        if (int e = describe(dir.fd, parent)) return e;
        return (parent.access & 2) ? 0 : 0x4e;
    }

    int available(const std::string &key) const {
        Listing names;
        if (int err = scan(dir.fd, names)) return err;
        return names.count(key) ? 0x47 : 0;
    }

    bool matches(const struct stat &expected) const {
        struct stat current{};
        return !fstatat(dir.fd, leaf.c_str(), &current, AT_SYMLINK_NOFOLLOW) &&
            eligible(current) && same(expected, current);
    }
};

inline int attributes(int fd, uint8_t access, uint32_t created) {
#ifdef __APPLE__
    uint8_t values[5] = {access};
    for (int i=1; i<=4; ++i, created >>= 8) values[i] = created;
    return fsetxattr(fd,"org.gssquared.prodos",values,sizeof values,0,0) ? failure() : 0;
#else
    return 0x4e;
#endif
}

inline int metadata(int fd, const Entry &item, uint32_t modified, bool change_type = true) {
#ifdef __APPLE__
    if (change_type && !item.directory) {
        uint8_t finder[32]{};
        ssize_t len = fgetxattr(fd,"com.apple.FinderInfo",finder,sizeof finder,0,0);
        if (len < 0 && errno != ENOATTR) return failure();
        if (host_file_type_to_finder_info(finder,item.type,item.aux)) return 0x4d;
        if (fsetxattr(fd,"com.apple.FinderInfo",finder,sizeof finder,0,0)) return failure();
    }
    if (modified) {
        const auto timestamp = host_decode_date_time(modified & 0xffff, modified >> 16);
        timespec times[2] = {{0,UTIME_OMIT},{timestamp,0}};
        if (futimens(fd,times)) return failure();
    }
    return attributes(fd,item.access,item.created);
#else
    return 0x4e;
#endif
}

inline int create(int root, const std::string &path, const Entry &item) {
    Parent p;
    if (int err = p.lookup(root,path)) return err;
    if (int err = p.available(p.leaf)) return err;
    const char *name = p.leaf.c_str();
    int flags = O_NOFOLLOW | O_CLOEXEC;
    if (item.directory) {
        if (mkdirat(p.dir.fd,name,0777)) return failure();
        flags |= O_DIRECTORY | O_RDONLY;
    } else flags |= O_CREAT | O_EXCL | O_RDWR;
    Descriptor object(openat(p.dir.fd,name,flags,0666));
    if (object.fd < 0) return failure();
    struct stat st{};
    if (fstat(object.fd,&st) || !p.matches(st)) return 0x50;
    int err = metadata(object.fd,item,item.created);
    if (close(object.release()) && !err) err = failure();
    if (err && p.matches(st))
        unlinkat(p.dir.fd,name,item.directory ? AT_REMOVEDIR : 0);
    return err;
}

inline int rename_exclusive(int dir, const char *from, const char *to) {
#ifdef __APPLE__
    return renameatx_np(dir,from,dir,to,RENAME_EXCL) ? failure() : 0;
#else
    return 0x4e;
#endif
}

// Reject a replaced, relinked or externally edited file on the next write.
struct Writer {
    std::string path;
    struct stat snapshot{};
    uint8_t access = 0;
    uint32_t created = 0;

    int check(int root) const {
        if (!(access & 2)) return 0x4e;
        Descriptor current;
        Entry entry;
        struct stat st{};
        if (resolve(root,path,current,entry) || fstat(current.fd,&st) ||
            !same(st,snapshot) || st.st_size != snapshot.st_size) return 0x50;
        if (!(st.st_mode & (S_IWUSR|S_IWGRP|S_IWOTH))) return 0x4e;
#ifdef __APPLE__
        if (st.st_ctimespec.tv_sec != snapshot.st_ctimespec.tv_sec ||
            st.st_ctimespec.tv_nsec != snapshot.st_ctimespec.tv_nsec ||
            st.st_mtimespec.tv_sec != snapshot.st_mtimespec.tv_sec ||
            st.st_mtimespec.tv_nsec != snapshot.st_mtimespec.tv_nsec) return 0x50;
#endif
        return 0;
    }

    int changed(int fd) {
        if (!(access & 0x20)) {
            if (int err = attributes(fd,access|0x20,created)) return err;
            access |= 0x20;
        }
        return fstat(fd,&snapshot) ? failure() : 0;
    }
};

} // namespace p8
