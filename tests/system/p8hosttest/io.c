// macOS regression fixture. Only the CLI's disposable share is subject to
// simulated capacity limits or failed writes. No emulator code links this file.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define INTERPOSE(name) \
    static const struct { const void *test, *original; } pair_##name \
    __attribute__((used, section("__DATA,__interpose"))) = { test_##name, name }

static int matches(int fd, const char *expected) {
    char path[PATH_MAX];
    int saved = errno;
    int match = !fcntl(fd, F_GETPATH, path) && !strcmp(path, expected);
    errno = saved;
    return match;
}

static int fail(int code) {
    errno = code;
    return -1;
}

#if CAPACITY
// The fixture has only small files, one single-block subdirectory and
// symlinks (invisible to ProDOS). Model the root and sapling index costs.
static int available(int creating) {
    DIR *dir = opendir(SHARE);
    if (!dir) return -1;
    int count = creating, blocks = creating;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.' || entry->d_type == DT_LNK) continue;
        struct stat st;
        if (fstatat(dirfd(dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
            closedir(dir);
            return -1;
        }
        ++count;
        blocks += S_ISDIR(st.st_mode) || st.st_size <= 512 ? 1 : 1 + (st.st_size + 511)/512;
    }
    closedir(dir);
    return CAPACITY - blocks - (1 + count/13);
}

static int test_fstatvfs(int fd, struct statvfs *space) {
    int rc = fstatvfs(fd, space);
    if (!rc && matches(fd, SHARE)) {
        int left = available(0);
        space->f_frsize = 512;
        space->f_bavail = left > 0 ? left : 0;
    }
    return rc;
}
INTERPOSE(fstatvfs);

static int test_openat(int fd, const char *path, int flags, ...) {
    if (!(flags & O_CREAT)) return openat(fd, path, flags);
    if (matches(fd, SHARE) && available(1) < 0) return fail(ENOSPC);
    va_list args;
    va_start(args, flags);
    int mode = va_arg(args, int);
    va_end(args);
    return openat(fd, path, flags, mode);
}
INTERPOSE(openat);

static off_t limit(int fd) {
    struct stat st;
    if (fstat(fd, &st)) return 0;
    int blocks = st.st_size <= 512 ? 1 : 1 + (st.st_size + 511)/512;
    blocks += available(0);
    return blocks <= 2 ? 512 : (blocks-1)*512;
}

static int test_ftruncate(int fd, off_t size) {
    if (matches(fd, SHARE "/TARGET") && size > limit(fd)) return fail(ENOSPC);
    return ftruncate(fd, size);
}
INTERPOSE(ftruncate);

static ssize_t test_pwrite(int fd, const void *data, size_t count, off_t offset) {
    if (matches(fd, SHARE "/TARGET")) {
        off_t remaining = limit(fd) - offset;
        if (remaining <= 0) return fail(ENOSPC);
        if (count > (size_t)remaining) count = remaining;
    }
    return pwrite(fd, data, count, offset);
}
#else
// The fault scenario has one writer. Fail each operation once, allowing retry.
static int full, flushed, closed;

static ssize_t test_pwrite(int fd, const void *data, size_t count, off_t offset) {
    if (matches(fd, SHARE "/TARGET")) {
        if (!full && offset >= 7) {
            full = 1;
            return fail(ENOSPC);
        }
        if (count > 3) count = 3;
        if (!full && offset + count > 7) count = 7 - offset;
    }
    return pwrite(fd, data, count, offset);
}

static int test_fsync(int fd) {
    if (matches(fd, SHARE "/TARGET") && !flushed) {
        flushed = 1;
        return fail(EIO);
    }
    return fsync(fd);
}
INTERPOSE(fsync);

static int test_close(int fd) {
    int target = matches(fd, SHARE "/TARGET") && flushed && !closed &&
                 (fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDWR;
    int rc = close(fd);
    if (!rc && target) {
        closed = 1;
        return fail(EIO);
    }
    return rc;
}
INTERPOSE(close);
#endif
INTERPOSE(pwrite);
