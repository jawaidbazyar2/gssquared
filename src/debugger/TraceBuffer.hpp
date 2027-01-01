#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <new>

// One fixed-size ring per CPU. Only the producer needs to know the write index.
template<class Entry>
class TraceBuffer {
public:
    explicit TraceBuffer(size_t capacity) {
        while (size < capacity) {
            if (size > SIZE_MAX / 2) throw std::bad_array_new_length();
            size *= 2;
        }
        mask = size - 1;
        entries = new Entry[size];
    }
    ~TraceBuffer() { delete[] entries; }
    TraceBuffer(const TraceBuffer &) = delete;
    TraceBuffer &operator=(const TraceBuffer &) = delete;

    // CPU hot path. Keep the masked store and counter increment inline.
    void add_entry(const Entry &entry) {
        entries[head & mask] = entry;
        head++;
    }

    size_t capacity() const { return size; }
    size_t count() const { return head < size ? static_cast<size_t>(head) : size; }
    uint64_t total_written() const { return head; }

    // Readers index retained entries from oldest to newest.
    const Entry &operator[](size_t index) const {
        assert(index < count());
        return entries[(head - count() + index) & mask];
    }

    // A chronological range crosses the physical end of the ring at most once.
    template<class Visitor>
    void visit_spans(size_t start, size_t length, Visitor visit) const {
        assert(start <= count() && length <= count() - start);
        if (!length) return;
        const Entry *first = &(*this)[start];
        const size_t n = std::min(length, static_cast<size_t>(entries + size - first));
        visit(first, n);
        if (n < length) visit(static_cast<const Entry *>(entries), length - n);
    }

private:
    Entry *entries;
    size_t size = 1;
    size_t mask;
    uint64_t head = 0;
};
