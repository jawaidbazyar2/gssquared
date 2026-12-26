#pragma once

#include <cstdint>
#include <cstring>

namespace p8 {

// Model Apple PFI's PUN_ROM, PDOS_DEVICE and OL_ALL. Only DEVCNT
// and DEVLST belong here. Never install a block-device vector.
class NetworkUnit {
    uint8_t *table;  // $BF31, followed by fourteen entries
    uint8_t assigned = 0;
    uint8_t spare = 0;

    unsigned count() const { return uint8_t(table[0]+1); } // $ff means empty

    unsigned find(uint8_t unit, unsigned start=1) const {
        for (unsigned i=start; i<=count(); ++i)
            if ((table[i]&0xf0)==unit) return i;
        return 0;
    }

public:
    explicit NetworkUnit(uint8_t *list) : table(list) {}

    uint8_t unit() const { return assigned; }
    bool valid() const { return count()<=14; }

    void attach() {
        if (assigned || count()>=14) return;
        // Slot 3 drive 2 is reserved for /RAM. Empty native drives
        // still own their slot/drive even if ON_LINE reports an error.
        constexpr uint8_t candidates[] = {
            0x70,0xf0,0x60,0xe0,0x50,0xd0,0x40,0xc0,0x30,0x20,0xa0,0x10,0x90
        };
        for (auto candidate : candidates) {
            if (find(candidate)) continue;
            assigned = candidate;
            spare = table[count()+1];
            table[count()+1] = assigned | 4;
            ++table[0];
            return;
        }
    }

    void detach() {
        if (!assigned) return;
        if (valid()) {
            // Match the entire entry. A native replacement with the
            // same slot/drive must survive cleanup.
            for (unsigned i=1; i<=count(); ++i) {
                if (table[i]!=(assigned|4)) continue;
                std::memmove(table+i,table+i+1,count()-i);
                table[count()] = spare;
                --table[0];
                break;
            }
        }
        assigned = 0;
    }

    // Applications can rebuild or reorder DEVLST after boot.
    void reconcile() {
        if (!valid()) { assigned = 0; return; }
        if (assigned) {
            unsigned i = find(assigned);
            if (i && table[i]==(assigned|4) && !find(assigned,i+1)) return;
            detach();
        }
        attach();
    }
};

} // namespace p8
