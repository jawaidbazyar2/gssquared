// Enhanced IIe and IIgs / slot 7 ProDOS 8 adapter.
#include "p8host.hpp"
#include "computer.hpp"
#include "cpu.hpp"
#include "mmus/mmu_iigs.hpp"
#include "util/SystemSettings.hpp"
#include "devices/hostfst/hostfst.hpp"
#include "p8faults.hpp"
#include "p8unit.hpp"
#include <array>
#include <algorithm>
#include <memory>
#include <unistd.h>

namespace {
constexpr uint8_t wrapper[] = {
#include "wrapper.inc"
};
constexpr unsigned entry = 0x74, params = 0x9c;
constexpr unsigned jump_operand = 0x94, call_operand = params-2;
static_assert(entry + sizeof(wrapper) <= 0xfb);
static_assert(wrapper[jump_operand-entry-1] == 0x4c && wrapper[jump_operand-entry] == 0xb7 &&
              wrapper[jump_operand-entry+1] == 0xbf, "check native JMP offset in wrapper.a65");
static_assert(wrapper[params-entry-3] == 0x20 && wrapper[params-entry-2] == 0xb7 &&
              wrapper[params-entry-1] == 0xbf, "check inline JSR offset in wrapper.a65");

unsigned word(const uint8_t *p) { return p[0] | (p[1] << 8); }
void put(uint8_t *p, unsigned n) { p[0] = n; p[1] = n >> 8; }
void put24(uint8_t *p, unsigned n) { put(p,n); p[2] = n >> 16; }

void put32(uint8_t *p, uint32_t n) { put(p, n); put(p+2, n >> 16); }

// Match the running global page, including the loader's final $BF03
// vector. Release numbers alone do not identify a safe MLI entry.
bool known_mli(const uint8_t *page) {
    if (page[0] != 0x4c || page[3] != 0x4c) return false;
    const unsigned target = word(page+1), loader = word(page+4);
    switch (page[0xff]) {
    case 0x01: // 1.1.1
        if (target != 0xbfb7 || loader != 0xfce5) return false;
        break;
    case 0x08: // 1.9
    case 0x23: // 2.0.3
        if (target != 0xbf4b || loader != (page[0xff] == 0x08 ? 0xfcec : 0xfcc8) ||
            memcmp(page+0x4b,"\x08\x78\x4c\xb7\xbf",5)) return false;
        break;
    case 0x24: // 2.4.2 and 2.4.3
        return target == 0xbfb7 && (loader == 0xfc9e || loader == 0xfc9c) &&
               !memcmp(page+0xb7,"\x08\x78\x38\x6e\x9b\xbf\x8e\x9e\xbf",9);
    default:
        return false;
    }
    return !memcmp(page+0xb7,"\x38\x6e\x9b\xbf\xad\x00\xe0\x8d\xf4\xbf",10);
}

struct Handle {
    p8::Descriptor file;
    p8::Writer writer;
    bool dirty = false;

    std::vector<uint8_t> directory;
    unsigned mark = 0, size = 0, level = 0, io_buffer = 0;
    int translation = translate_none;
    uint8_t mask = 0, newline = 0;

    int flush(p8::Faults &faults) {
        if (dirty && std::exchange(faults.fail_flush,false)) return p8::failure(EIO);
        if (dirty && fsync(file.fd)) return p8::failure();
        dirty = false;
        return 0;
    }

    int resize(int root, const p8::Faults &faults, unsigned length) {
        if (int err = writer.check(root)) return err;
        unsigned allowed = length;
        if (int err = faults.capacity(root,size,allowed)) return err;
        if (allowed != length) return 0x48;
        if (ftruncate(file.fd,length)) return p8::failure();
        size = length;
        mark = std::min(mark,size);
        dirty = true;
        return writer.changed(file.fd);
    }

    int write_data(int root, p8::Faults &faults, const uint8_t *in, unsigned count, uint8_t *transferred) {
        if (int err = writer.check(root)) return err;
        if (count > 0xffffff - mark) return 0x4d;
        unsigned end = mark+count;
        if (int err = faults.capacity(root,size,end)) return err;
        bool full = end < mark+count;
        count = end-mark;
        if (!count) return 0x48;
        std::vector<uint8_t> data(in,in+count);
        if (translation == translate_crlf) host_cr_to_lf(data.data(),count);
        if (translation == translate_merlin) host_merlin_to_text(data.data(),count);
        unsigned done = 0;
        int err = 0;
        while (done < count) {
            ssize_t n = faults.write(file.fd,data.data()+done,count-done,mark);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { err = n ? p8::failure() : 0x27; break; }
            done += n;
            mark += n;
        }
        put(transferred,done);
        if (!done) return err;
        dirty = true;
        size = std::max(size,mark);
        int status = writer.changed(file.fd);
        if (err || status) return err ? err : status;
        return full ? 0x48 : 0;
    }

    bool open() const { return file.fd >= 0 || !directory.empty(); }
    void clear() {
        writer = {};
        dirty = false;
        file.reset();
        directory.clear();
        mark = size = level = io_buffer = mask = newline = 0;
        translation = translate_none;
    }

    int read(uint8_t *out, unsigned count, uint8_t *transferred) {
        if (!count) return 0;
        if (mark >= size) return 0x4c;
        unsigned n = std::min(count, size - mark);
        // Stage the read so bytes past a matched newline never reach guest RAM.
        std::vector<uint8_t> data(n);
        if (file.fd < 0) {
            memcpy(data.data(), directory.data()+mark, n);
        } else {
            ssize_t actual = pread(file.fd, data.data(), n, mark);
            if (actual < 0) return 0x27;
            if (!actual) return 0x4c;
            n = actual;
            if (translation == translate_crlf) host_lf_to_cr(data.data(), n);
            if (translation == translate_merlin) host_text_to_merlin(data.data(), n);
        }
        if (mask) {
            for (unsigned i = 0; i < n; ++i) {
                if ((data[i] & mask) == newline) {
                    n = i + 1;
                    break;
                }
            }
        }
        memcpy(out, data.data(), n);
        put(transferred, n);
        mark += n;
        return 0;
    }

    void catalog(const p8::Entry &dir, const p8::Listing &files, bool volume, bool writable, unsigned total) {
        size = p8::directory_size(files.size());
        directory.assign(size, 0);
        auto *header = directory.data()+4;
        header[0] = (volume ? 0xf0 : 0xe0) | dir.name.size();
        auto name = p8::fold(dir.name);
        memcpy(header+1, name.data(), name.size());
        if (volume) put32(header+18, dir.modified);
        else header[16] = 0x75;
        put32(header+24, dir.created);
        header[30] = writable ? dir.access : 1;
        if (volume) put(header+37,total);
        header[31] = 39;
        header[32] = 13;
        put(header+33, files.size());
        unsigned n = 1;
        for (const auto &[key, item] : files) {
            auto *e = directory.data() + (n/13)*512 + 4 + (n%13)*39;
            e[0] = (item.storage()<<4) | key.size();
            memcpy(e+1, key.data(), key.size());
            e[16] = item.type;
            put(e+19, item.blocks());
            put24(e+21, item.size);
            put32(e+24, item.created);
            put(e+28, p8::case_bits(item.name));
            e[30] = writable ? item.access : 1;
            put(e+31, item.aux);
            put32(e+33, item.modified);
            ++n;
        }
    }
};

enum class Pending { None, Online, NativePrefix, All };

struct ProDOSHost {
    MMU_II *mmu;       // slot ROM and I/O, including the Mega II on a IIgs
    MMU_IIgs *fpi;     // bank zero is fast RAM on the IIgs
    uint8_t *ram;
    uint8_t rom[256];
    p8::NetworkUnit device;
    bool name_conflict = false;
    bool root_offline = false;
    p8::Descriptor root;
    std::string root_path;
    p8::Faults faults;

    // A pinned descriptor can still work after the selected directory
    // has been moved. Refuse that mount until the original is restored.
    bool online_root() const {
        struct stat pinned{}, named{};
        return !fstat(root.fd,&pinned) && !lstat(root_path.c_str(),&named) &&
            S_ISDIR(named.st_mode) && p8::same(pinned,named);
    }
    std::string prefix;
    bool writable = false;
    bool trace = getenv("GS2_P8_TRACE") != nullptr;
    int host_error = 0;
    bool set_prefix_flag = false;

    void release_prefix() {
        if (set_prefix_flag && ram[0xbf9a] == 1) ram[0xbf9a] = 0;
        set_prefix_flag = false;
        prefix.clear();
    }
    std::array<Handle,8> handles;
    bool installed = false, armed = false;
    unsigned native_entry = 0;
    unsigned sp = 0, online_buffer = 0;
    Pending pending = Pending::None;
    uint8_t action = 0, result = 0;

    ProDOSHost(MMU_II *slots, MMU_IIgs *fast)
        : mmu(slots), fpi(fast), ram(fast ? fast->get_memory_base() : slots->get_memory_base()),
          device(ram+0xbf31) {}

    ~ProDOSHost() {
        // The MMU may have gone away. Only touch host resources here.
        for (auto &h : handles)
            if (h.open() && retire(h,false)) fprintf(stderr,"P8 host: shutdown close failed\n");
    }

    // Direct guest writes bypass the CPU's bank-zero shadow logic. Mirror
    // only bytes produced by this request, never an entire display page.
    void shadow(unsigned addr, unsigned len) {
        if (!fpi) return;
        for (unsigned end = addr+len; addr < end; ) {
            unsigned next = std::min(end, (addr | 1023u)+1);
            if (fpi->shadow_is_enabled(addr))
                for (unsigned i=addr; i<next; ++i) mmu->write(i,ram[i]);
            addr = next;
        }
    }

    bool main_page(unsigned page) const {
        if (fpi) return fpi->is_iolc_shadowed() && !fpi->calc_aux_read(page<<8) &&
                        !fpi->calc_aux_write(page<<8);
        page_table_entry_t p{};
        mmu->get_page_table_entry(page,&p);
        return p.read_p == ram + page*256 && p.write_p == p.read_p;
    }
    bool buffer(unsigned addr, unsigned len) const {
        if (addr < 0x200 || addr >= 0xbf00 || len > 0xbf00-addr) return false;
        for (unsigned i = addr/256; i*256 < addr+len; ++i)
            if (!main_page(i)) return false;
        return true;
    }

    // Apple's FILER 1.0.1 builds MLI parameter lists at $00E9.
    // Allow zero-page lists without opening the stack to file transfers.
    bool parameters(unsigned addr, unsigned len) const {
        if (addr < 0x100) return addr && len <= 0x100 - addr && main_page(0);
        return buffer(addr, len);
    }

    bool owns_vector() const {
        return ram[0xbf00] == 0x4c && word(ram+0xbf01) == 0xc774;
    }

    void reset() {
        bool owned = installed && owns_vector();
        if (owned) {
            device.detach();
            release_prefix();
            put(ram+0xbf01, native_entry);
        } else {
            // The loader may already own the global page. Never restore
            // stale prefix flags or vector bytes into its new session.
            set_prefix_flag = false;
            prefix.clear();
        }
        // If a new loader owns the page, forget the old assignment
        // without editing its device table.
        device = p8::NetworkUnit(ram+0xbf31);
        name_conflict = root_offline = false;
        installed = armed = false;
        action = result = 0;
        pending = Pending::None;
        for (auto &h : handles)
            if (h.open() && retire(h,owned)) fprintf(stderr,"P8 host: reset close failed\n");
    }

    void frame() {
        if (root.fd < 0) return;
        // A reset leaves RAM intact. A subsequent disk boot can replace
        // the vector long after the first post-reset frame, even without
        // a device reset (e.g. PR#6). Watch the physical main RAM vector.
        if (installed) {
            if (owns_vector()) return;
            reset();
        }
        if (!main_page(0xbf) || mmu->f_intcxrom ||
            mmu->get_page_base_address(0xc7) != rom) return;
        // BASIC.SYSTEM can clear the prefix after boot. Wait for a
        // completed MLI call ($55) and a populated native device list.
        if (ram[0xbf9b] != 0x55 || ram[0xbf31] == 0xff || !device.valid() ||
            !known_mli(ram+0xbf00)) return;
        // Preserve the PHP/SEI trampoline on 1.9 and 2.0.3 for both
        // pass-through and combined calls. Only our private ROM changes.
        native_entry = word(ram+0xbf01);
        put(rom+jump_operand,native_entry);
        put(rom+call_operand,native_entry);
        device.attach();
        put(ram+0xbf01,0xc774);
        installed = true;
        fprintf(stderr,"P8 host: installed BazFast slot 7 wrapper at $C774, /HOST unit $%02x\n",device.unit());
    }

    void online(unsigned addr) {
        memset(ram+addr,0,16);
        ram[addr] = device.unit() | 4;
        memcpy(ram+addr+1,"HOST",4);
        shadow(addr,16);
    }
    void tail(uint8_t native) {
        auto call = std::exchange(pending, Pending::None);
        if (call == Pending::None) return;
        result = native;
        if (call == Pending::All) {
            if (!native) result = host_error;
            return;
        }
        if (call == Pending::NativePrefix) {
            if (!native) release_prefix();
            return;
        }
        // PFI removes its entry while native ON_LINE walks DEVLST.
        // Restore it on errors too. Never write into a new loader's page.
        if (!owns_vector()) return;
        unsigned addr = online_buffer;
        if (native || !buffer(addr,256)) {
            if (!name_conflict && !root_offline) device.attach();
            return;
        }
        unsigned len = 0;
        bool duplicate = false;
        while (len<256 && ram[addr+len]) {
            auto *record = ram+addr+len;
            if ((record[0]&15)==4 && p8::fold(std::string(
                    reinterpret_cast<const char *>(record+1),4))=="HOST")
                duplicate = true;
            len += 16;
        }
        if (duplicate && !name_conflict) {
            fprintf(stderr,"P8 host: native /HOST detected, disabling host path routing\n");
            release_prefix();
        }
        name_conflict = duplicate;
        root_offline = !online_root();
        if (duplicate || root_offline) return;
        device.attach();
        if (!device.unit() || len>224) return;
        for (unsigned i=0; i<len; i+=16)
            if ((ram[addr+i]&0xf0)==device.unit()) {
                device.detach();
                return;
            }
        // Apple puts network volumes first. Preserve native error records
        // (unit with length zero) and the terminating byte.
        memmove(ram+addr+16,ram+addr,len+1);
        shadow(addr+16,len+1);
        online(addr);
    }

    // Return false for native paths. Preserve the empty SET_PREFIX request
    // so the real MLI can clear its own prefix before we relinquish ours.
    bool host_path(unsigned addr, std::string &path) const {
        if (!buffer(addr, 1) || !ram[addr] || !buffer(addr+1, ram[addr])) return false;
        path.assign(reinterpret_cast<char *>(ram+addr+1), ram[addr]);
        for (auto &c : path) c &= 0x7f;
        path = p8::fold(path);
        if (path.front() != '/') {
            if (prefix.empty()) return false;
            path = prefix + path;
        }
        return path == "/HOST" || path.compare(0, 6, "/HOST/") == 0;
    }

    // ProDOS reserves one bit per page, MSB first. Reserve only our
    // four pages, leaving native GblBuf and file control blocks alone.
    void reserve(unsigned addr, bool used) {
        for (unsigned page=addr/256; page<addr/256+4; ++page) {
            auto &bits = ram[0xbf58+page/8];
            unsigned mask = 0x80 >> (page%8);
            if (used) bits |= mask;
            else bits &= ~mask;
        }
    }

    bool available(unsigned addr, unsigned len, const Handle *current = nullptr) const {
        if (!buffer(addr,len)) return false;
        for (unsigned page=addr/256; page*256<addr+len; ++page) {
            if (current && page>=current->io_buffer/256 && page<current->io_buffer/256+4) continue;
            if (ram[0xbf58+page/8] & (0x80 >> (page%8))) return false;
            for (const auto &h : handles)
                if (h.open() && page>=h.io_buffer/256 && page<h.io_buffer/256+4) return false;
        }
        return true;
    }

    bool valid_io_buffer(unsigned addr, const Handle *current = nullptr) const {
        return addr >= 0x800 && !(addr & 255) && available(addr,1024,current);
    }

    int retire(Handle &h, bool release = true) {
        int err = h.flush(faults);
        if (h.file.fd >= 0) {
            int status = close(h.file.release());
            if (status && !err) err = p8::failure();
            if (!err && std::exchange(faults.fail_close,false)) err = p8::failure(EIO);
        }
        if (release) reserve(h.io_buffer,false);
        h.clear();
        return err;
    }

    int all(bool closing, unsigned level) {
        int first = 0;
        for (auto &h : handles) {
            if (!h.open() || h.level < level) continue;
            int err = closing ? retire(h) : h.flush(faults);
            if (!first) first = err;
        }
        return first;
    }

    int mutate(uint8_t cmd, uint8_t *d, const std::string &path, int fd, p8::Entry item) {
        if (prefix.compare(0,path.size()+1,path+"/")==0) return 0x50;
        for (const auto &h : handles)
            if (h.open() && (h.writer.path == path || h.writer.path.compare(0,path.size()+1,path+"/")==0)) return 0x50;
        if (cmd == 0xc3) {
            if (item.directory && d[4]!=0x0f) return 0x4b;
            if (d[3]&0x18) return 0x4e;
            item.access = d[3] | (item.access & ~ram[0xbf95] & 0x20);
            bool change_type = item.type != d[4] || item.aux != word(d+5);
            item.type = d[4];
            item.aux = word(d+5);
            uint32_t modified = word(d+10) | (uint32_t(word(d+12))<<16);
            return p8::metadata(fd,item,modified,change_type);
        }
        p8::Parent p;
        if (int err = p.lookup(root.fd,path)) return err;
        p.leaf = item.name;
        struct stat st{};
        if (fstat(fd,&st) || !p.matches(st)) return 0x50;
        if (cmd == 0xc1) {
            if (!(item.access & 0x80)) return 0x4e;
            return unlinkat(p.dir.fd,item.name.c_str(),item.directory ? AT_REMOVEDIR : 0) ? p8::failure() : 0;
        }
        if (!(item.access & 0x40)) return 0x4e;
        std::string to;
        if (!host_path(word(d+3),to)) return 0x4e;
        auto split = to.rfind('/');
        if (to.size()>64 || !p8::valid(to.substr(split+1))) return 0x40;
        if (path.substr(0,path.rfind('/')) != to.substr(0,split)) return 0x4e;
        auto leaf = to.substr(split+1);
        if (int err = p.available(leaf)) return err;
        if (!p.matches(st)) return 0x50;
        return p8::rename_exclusive(p.dir.fd,item.name.c_str(),leaf.c_str());
    }

    int path_call(uint8_t cmd, uint8_t *d) {
        if (name_conflict) return -1;
        std::string path;
        if (!host_path(word(d+1), path)) {
            if (cmd == 0xc6 && !prefix.empty()) {
                pending = Pending::NativePrefix;
                return -2;
            }
            if (cmd == 0xc2 && host_path(word(d+3), path)) return 0x4e;
            return -1;
        }
        if (!online_root()) return 0x45;
        static constexpr uint8_t counts[] = {7,1,2,7,10,0,1,0,3};
        if (d[0] != counts[cmd-0xc0]) return 4;
        if (cmd<=0xc3 && (!writable || path=="/HOST" || path=="/HOST/")) return 0x4e;
        if (path.size() > 64) return 0x40;
        bool trailing = path.back() == '/';
        if (trailing) path.pop_back();
        if (path.back() == '/') return 0x40;

        if (cmd == 0xc0) {
            if (d[7] > 3 && d[7] != 0x0d) return 0x4b;
            p8::Entry entry;
            entry.directory = d[7]==0x0d;
            if (trailing && !entry.directory) return 0x40;
            entry.type = d[4];
            entry.aux = word(d+5);
            if (d[3]&0x18) return 0x4e;
            entry.access = d[3]|0x20;
            entry.created = word(d+8) | (uint32_t(word(d+10))<<16);
            if (faults.quota) {
                p8::Parent parent;
                if (int err = parent.lookup(root.fd,path)) return err;
                if (int err = parent.available(parent.leaf)) return err;
                unsigned used = 0;
                if (int err = faults.usage(root.fd,used,"/HOST",path.substr(0,path.rfind('/')))) return err;
                if (used >= faults.quota) return 0x48;
            }
            return p8::create(root.fd,path,entry);
        }
        p8::Descriptor object;
        p8::Entry item;
        if (int err = p8::resolve(root.fd, path, object, item)) return err;
        if ((trailing || cmd == 0xc6) && !item.directory) return 0x4b;
        if (cmd == 0xc6) {
            if (path.size() >= 64) return 0x40;
            // BASIC.SYSTEM expands relative names against the boot drive
            // when PFIXPTR is zero. Leave the native NewPfxPtr ($BF97) alone.
            if (!ram[0xbf9a]) {
                ram[0xbf9a] = 1;
                set_prefix_flag = true;
            }
            prefix = path + "/";
            return 0;
        }

        if (int err = p8::describe(object.fd, item)) return err;
        if (cmd<=0xc3) return mutate(cmd,d,path,object.fd,item);
        bool volume = path == "/HOST";
        p8::Listing files;
        if (item.directory) {
            if (int err = p8::list(object.fd, files)) return err;
            item.size = p8::directory_size(files.size());
        }
        unsigned used = item.blocks(), total = 0;
        if (volume) {
            for (const auto &[name, child] : files) used += child.blocks();
            used = std::min(used,65535u);
            total = used;
            if (faults.quota) {
                used = 0;
                if (int err = faults.usage(root.fd,used)) return err;
                total = faults.quota;
                used = std::min(used,total);
            } else if (writable) {
                struct statvfs space{};
                if (fstatvfs(root.fd,&space)) return p8::failure();
                uint64_t free = uint64_t(space.f_bavail)*space.f_frsize/512;
                // Preserve useful free-space information when visible files
                // exceed the capacity of a 16-bit ProDOS volume counter.
                if (free && used >= 65535) used = 65535 - std::min<uint64_t>(free,32768);
                total = std::min<uint64_t>(65535,free+used);
            }
        }
        if (cmd == 0xc4) {
            d[3] = writable ? item.access : 1;
            d[4] = item.type;
            put(d+5, volume ? total : item.aux);
            d[7] = volume ? 0x0f : item.storage();
            put(d+8, used);
            put32(d+10, item.modified);
            put32(d+14, item.created);
            shadow(d-ram+3,15);
            return 0;
        }
        if (!(item.access & 1)) return 0x4e;
        bool writing = writable && !item.directory && (item.access&2);
        for (const auto &other : handles)
            if (other.open() && other.writer.path == path && (writing || other.writer.access)) return 0x50;
        unsigned io = word(d+3);
        unsigned list = d-ram;
        if (!valid_io_buffer(io) || (list < io+1024 && io < list+6)) return 0x56;
        for (unsigned i = 0; i < handles.size(); ++i) {
            auto &h = handles[i];
            if (h.open()) continue;
            if (item.directory) h.catalog(item, files, volume, writable, total);
            else {
                if (writing) {
                    p8::Parent p;
                    if (int err = p.lookup(root.fd,path)) return err;
                    p8::Descriptor rw(openat(p.dir.fd,item.name.c_str(),O_RDWR|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC));
                    struct stat st{};
                    if (rw.fd < 0) {
                        if (errno != EACCES && errno != EROFS && errno != EPERM) return p8::failure();
                    } else {
                        if (fstat(object.fd,&st) || fstat(rw.fd,&h.writer.snapshot) ||
                            !p8::eligible(h.writer.snapshot) || !p8::same(st,h.writer.snapshot)) return 0x50;
                        h.writer.access = item.access;
                        h.writer.created = item.created;
                        object.reset(rw.release());
                    }
                }
                h.file.reset(object.release());
                h.size = item.size;
                h.translation = item.translation();
            }
            // Native OPEN preloads the data half of the I/O buffer. FILER
            // copies small files directly from there without issuing READ.
            if (h.size) {
                uint8_t transferred[2];
                unsigned count = std::min(h.size, 512u);
                int error = h.read(ram+io, count, transferred);
                if (!error) shadow(io,word(transferred));
                if (error || word(transferred) != count) {
                    h.clear();
                    return error ? error : 0x27;
                }
                h.mark = 0;
            }
            h.writer.path = path;
            reserve(io,true);
            h.io_buffer = io;
            h.level = ram[0xbf94];
            d[5] = 0x40+i;
            shadow(list+5,1);
            return 0;
        }
        return 0x42;
    }

    int dispatch(uint8_t cmd, unsigned addr) {
        if (cmd==0x65) {
            if (!parameters(addr,7) || ram[addr]!=4) return -1;
            if (int err = all(true,0)) return err;
            release_prefix();
            return -1;
        }
        if (!parameters(addr,2)) return -1;
        uint8_t *d = ram+addr;
        if (cmd==0x80 || cmd==0x81 || cmd==0xc5) {
            unsigned unit = d[1]&0xf0;
            if (unit && unit!=device.unit()) return -1;
            if (cmd!=0xc5) {
                if (d[0]!=3) return 4;
                return unit ? 0x88 : 0x28;
            }
            if (d[0]!=2) return 4;
            if (!parameters(addr,4)) return 0x56;
            unsigned out = word(d+2);
            if (unit ? !available(out,16) : !buffer(out,256)) return 0x56;
            if (!unit) {
                // A caller can set characteristic bits even for unit zero.
                // Pass the original list through to native ProDOS.
                device.detach();
                pending = Pending::Online;
                online_buffer = out;
                return -2;
            }
            if (!online_root()) return 0x45;
            online(out);
            return 0;
        }
        if (cmd<0xc0 || cmd>0xd3) return -1;
        if (cmd<=0xc4 || cmd==0xc6 || cmd==0xc8) {
            static constexpr uint8_t lengths[] = {12,3,5,14,18,0,3,0,6};
            if (!parameters(addr,lengths[cmd-0xc0])) return 0x56;
            return path_call(cmd,d);
        }
        if (cmd == 0xc7) {
            if (prefix.empty()) return -1;
            if (d[0] != 1) return 4;
            if (!parameters(addr, 3)) return 0x56;
            unsigned out = word(d+1);
            if (!buffer(out, prefix.size()+1)) return 0x56;
            ram[out] = prefix.size();
            memcpy(ram+out+1, prefix.data(), prefix.size());
            shadow(out,prefix.size()+1);
            return 0;
        }
        if ((cmd==0xcc || cmd==0xcd) && !d[1] && d[0]==1) {
            host_error = all(cmd==0xcc,ram[0xbf94]);
            pending = Pending::All;
            return -2;
        }
        if (d[1]<0x40 || d[1]>=0x48) return -1;
        auto &h = handles[d[1]-0x40];
        auto transfer_error = [&](int error) {
            if ((cmd==0xca || cmd==0xcb) && d[0]==4 && parameters(addr,8)) {
                put(d+6,0);
                shadow(addr+6,2);
            }
            return error;
        };
        if (!h.open()) return transfer_error(0x43);
        if (cmd==0xcc || cmd==0xcd) {
            if (d[0]!=1) return 4;
            return cmd==0xcc ? retire(h) : h.flush(faults);
        }
        if (!online_root()) return transfer_error(0x45);
        if (cmd == 0xc9) {
            if (d[0] != 3) return 4;
            if (!parameters(addr, 4)) return 0x56;
            h.mask = d[2];
            h.newline = d[3];
            return 0;
        }
        if (cmd == 0xd2 || cmd == 0xd3) {
            if (d[0] != 2) return 4;
            if (!parameters(addr, 4)) return 0x56;
            if (cmd == 0xd2) {
                if (!valid_io_buffer(word(d+2), &h)) return 0x56;
                unsigned next = word(d+2);
                if (addr < next+1024 && next < addr+4) return 0x56;
                memmove(ram+next,ram+h.io_buffer,1024);
                shadow(next,1024);
                reserve(h.io_buffer,false);
                reserve(next,true);
                h.io_buffer = next;
            } else {
                put(d+2, h.io_buffer);
                shadow(addr+2,2);
            }
            return 0;
        }
        if (!parameters(addr, 5)) return 0x56;
        if (cmd>=0xce && cmd<=0xd1) {
            if (d[0]!=2) return 4;
            if (cmd==0xd0) return h.resize(root.fd,faults,word(d+2) | (d[4]<<16));
            if (cmd==0xce) {
                unsigned mark = word(d+2) | (d[4]<<16);
                if (mark>h.size) return 0x4d;
                h.mark = mark;
            } else {
                put24(d+2,cmd==0xcf ? h.mark : h.size);
                shadow(addr+2,3);
            }
            return 0;
        }
        if (cmd!=0xca && cmd!=0xcb) return 0x4e;
        if (d[0]!=4) return 4;
        if (!parameters(addr,8)) return 0x56;
        unsigned out = word(d+2), count = word(d+4);
        // A parameter list inside the transfer would change the input
        // before the write or overwrite the reported count on a read.
        if (count && addr < out+count && out < addr+8) return 0x56;
        put(d+6,0);
        shadow(addr+6,2);
        if (cmd==0xcb && !h.writer.access) return 0x4e;
        if (!count) return 0;
        if (!buffer(out,count)) return 0x56;
        int error;
        if (cmd==0xcb) {
            error = h.write_data(root.fd,faults,ram+out,count,d+6);
        } else {
            if (!available(out,count)) return 0x56;
            error = h.read(ram+out, count, d+6);
            shadow(out,word(d+6));
        }
        shadow(addr+6,2);
        return error;
    }

    void head() {
        action = 0;
        if (!armed) return;
        armed = false;
        if (!main_page(1) || !main_page(0xbf) || word(ram+0xbf01)!=0xc774) return;
        auto &lo = ram[0x100+((sp+1)&255)];
        auto &hi = ram[0x100+((sp+2)&255)];
        unsigned ret = lo | (hi<<8);
        if (!buffer(ret+1,3)) return;
        uint8_t cmd = ram[ret+1];
        unsigned addr = word(ram+ret+2);
        if (pending==Pending::None && !name_conflict) {
            if (root_offline) root_offline = !online_root();
            if (!root_offline) device.reconcile();
        }
        int rc = pending != Pending::None ? 0x50 : dispatch(cmd,addr);
        if (trace) fprintf(stderr,"P8 MLI $%02x list $%04x result %d\n",cmd,addr,rc);
        if (rc>=0) ram[0xbf95] = 0; // ExitMLI clears BUBit after every call.
        if (rc==-1) return;
        // RTS adds one. Both handled and combined paths skip the inline bytes.
        lo = ret+3;
        hi = (ret+3)>>8;
        if (rc==-2) {
            rom[params] = cmd;
            put(rom+params+1,addr);
            action = 2;
        } else {
            if (!rc && device.unit()) ram[0xbf30] = device.unit();
            result = rc;
            action = 1;
        }
    }

    // Bitsy Bye can spend the entire frame in internal ROM
    // waiting for input. Retry when the MMU maps slot ROM back in,
    // before the application can issue another MLI call.
    static void slots_visible(void *context, uint32_t, uint8_t) {
        auto &s = *static_cast<ProDOSHost *>(context);
        if (!s.installed) s.frame();
    }

    static void write_io(void *context, uint32_t addr, uint8_t data) {
        auto &s = *static_cast<ProDOSHost *>(context);
        if (!s.installed) return;
        switch (addr&15) {
        case 8: s.sp = data; s.armed = true; break;
        case 9: s.head(); break;
        case 10: s.tail(data); break;
        }
    }
    static uint8_t read_io(void *context, uint32_t addr) {
        auto &s = *static_cast<ProDOSHost *>(context);
        switch (addr&15) {
        case 11: return s.result;
        case 12: return s.action;
        case 13: return s.native_entry & 0xff;
        case 14: return s.native_entry >> 8;
        default: return 0x10 | (s.installed ? 4 : 0) | (s.root.fd < 0 ? 0 : s.writable ? 2 : 1);
        }
    }
};
std::weak_ptr<ProDOSHost> current_host;
}

std::string p8_change_host(const std::string &path, HostAccess mode, bool changing_folder) {
    auto s = current_host.lock();
    if (!s) return {};
    const bool detach = changing_folder || mode == HostAccess::Off;
    if (detach && (s->pending != Pending::None || s->armed))
        return "ProDOS call in progress. Try again";
    for (const auto &handle : s->handles) {
        if (!handle.open()) continue;
        if (detach) return "Close open ProDOS Host files first";
        if (mode == HostAccess::ReadOnly && handle.writer.access)
            return "Close writable ProDOS Host files first";
    }
    if (mode == HostAccess::Off) {
        s->reset();
        s->root.reset();
        return {};
    }
    if (changing_folder || s->root.fd < 0) {
        p8::Descriptor next(open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (next.fd < 0) return "ProDOS Host Folder unavailable";
        s->release_prefix();
        s->root_path = path;
        s->root.reset(next.release());
        s->root_offline = false;
    }
#ifdef __APPLE__
    s->writable = mode == HostAccess::ReadWrite;
#else
    s->writable = false;
#endif
    return {};
}

void init_p8_host(computer_t *computer, SlotType_t slot, const uint8_t *rom) {
    const auto platform = computer->platform->id;
    const bool gs = platform_is_iigs(platform);
    if (slot != SLOT_7 || (!gs && platform != PLATFORM_APPLE_IIE_ENHANCED)) return;
    auto *fast = gs ? static_cast<MMU_IIgs *>(computer->cpu->mmu) : nullptr;
    auto s = std::make_shared<ProDOSHost>(computer->mmu,fast);
    if (!s->faults.configure()) {
        fprintf(stderr,"P8 host: invalid quota or fault setting, leaving adapter off\n");
        return;
    }
    current_host = s;
    const auto mode = hostfst_access(HostOS::ProDOS8);
    if (mode != HostAccess::Off && (!hostfst_prepare_dir() ||
        !p8_change_host(hostfst_resolved_dir(),mode,false).empty()))
        fprintf(stderr,"P8 host: select an accessible Host Folder first\n");
    memcpy(s->rom,rom,256);
    memcpy(s->rom+entry,wrapper,sizeof(wrapper));
    s->mmu->set_slot_rom(slot,s->rom,"P8_HOST_ROM");
    s->mmu->set_C0XX_write_handler(0xc006,{ProDOSHost::slots_visible,s.get()});
    if (gs) s->mmu->set_C0XX_write_handler(0xc068,{ProDOSHost::slots_visible,s.get()});
    for (int i=0xc0f8; i<=0xc0fa; ++i) s->mmu->set_C0XX_write_handler(i,{ProDOSHost::write_io,s.get()});
    for (int i=0xc0fb; i<=0xc0ff; ++i) s->mmu->set_C0XX_read_handler(i,{ProDOSHost::read_io,s.get()});
    computer->device_frame_dispatcher->registerHandler([s]() { s->frame(); return true; });
    computer->register_reset_handler([s](bool) { s->reset(); return true; });
}
