/*
 *   Builds the image that a CRT or LCD monitor shows from a card's picture:
 *   active display, border color around it, and black where the card blanks its
 *   signal. Source: IBM VGA/XGA Technical Reference, ch. 2, CRTC blanking and
 *   Attribute $11.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

class CardMonitorRaster {
public:
    // Takes changed rows instead of a texture, for the LCD panel scaler.
    // Returns false if it didn't take them, so they stay marked as changed.
    std::function<bool(const uint32_t *pixels, int top, int bottom)> sink;
    // One direction of the scan, in pixels or lines. Counts from 0, the start
    // of the active display, to total - 1 and wraps. A monitor shows the
    // positions from start on (its window). Blanking can continue past the end
    // of the count (IBM VGA/XGA TRM pp. 2-57/58, 2-73).
    struct Axis {
        int total = 1, start = 0, count = 1, blank_start = 0, blank_count = 0;
        // LCD only: samples per line, taken with the monitor's own clock. first
        // is the sample where the window starts, and phase shifts all samples
        // by phase/64 of a sample. If samples is 0, each position is one pixel.
        int samples = 0, first = 0, phase = 0;
        bool operator==(const Axis &other) const {
            return total == other.total && start == other.start && count == other.count &&
                blank_start == other.blank_start && blank_count == other.blank_count &&
                samples == other.samples && first == other.first && phase == other.phase;
        }
        // Window with all positions that are not blanked; empty if all are.
        static Axis visible(int total, int first, int length) {
            length = std::min(total, length);
            return {total, (first + length) % total, total - length, first % total, length};
        }
        // Counter position of a window column or row. start can be negative.
        int position(int offset) const {
            if (samples)
                return int((start + (64 * int64_t(first + offset) + phase) * total / (64 * int64_t(samples))) % total);
            return ((start + offset) % total + total) % total;
        }
        // origin() is the window column or row where the active display starts,
        // step() the columns or rows per counter position.
        double origin() const {
            const double offset = (total - start % total) % total * step() - first - phase / 64.0;
            return offset < count ? offset : offset - total * step();
        }
        double step() const { return samples ? double(samples) / total : 1; }
        // position must not be negative.
        bool blank(int position) const {
            return (position + total - blank_start) % total < blank_count;
        }
    };

    // border is opaque ARGB. Without a signal, the scan is black. map_fields:
    // each field of an interlaced signal keeps its own lines, with the odd
    // field offset by its sync phase, phase of phase_total.
    void configure(Axis horizontal, Axis vertical, bool interlaced, uint32_t border, bool signal = true,
                   int phase = 1, int phase_total = 2, bool odd_field = false, bool map_fields = false) {
        const bool complex = interlaced && map_fields;
        const bool geometry_changed = !(x == horizontal) || !(y == vertical) ||
            interlaced_ != interlaced || signal_ != signal ||
            phase_ != phase || phase_total_ != phase_total || complex_ != complex;
        if (geometry_changed) { geometry_valid_ = false; chronology_dirty_ = false; }
        if (geometry_changed || border_ != border) valid = false;
        if (!geometry_changed && complex && chronology_dependent_ && odd_field_ != odd_field)
            chronology_dirty_ = true;
        x = horizontal; y = vertical;
        interlaced_ = interlaced; border_ = border; signal_ = signal;
        phase_ = phase; phase_total_ = std::max(1, phase_total); complex_ = complex; odd_field_ = odd_field;
    }

    int width() const { return x.count; }
    int height() const { return y.count; }
    const Axis &horizontal() const { return x; }
    const Axis &vertical() const { return y; }

    // Rectangles of the scan that show the active display. Border and blanking
    // stay in the texture, so changed card pixels can be copied straight into
    // these.
    struct Region { int left, top, width, height, source_x, source_y; };
    const std::vector<Region> &active_regions() const { return regions; }
    // True if changed rows of the card's picture can go straight to the
    // texture.
    bool direct_upload(int width, int height) const {
        return valid && signal_ && !split_border && !complex_ && width_ == width && height_ == height && damage_bottom < damage_top;
    }
    // Changed rows went straight to the texture. pixels() doesn't have them, so
    // the next update() rebuilds the whole scan.
    void source_uploaded() { source_stale = true; }
    // Rebuild the whole scan at the next update(), for example for a new
    // texture.
    void invalidate() { valid = false; }

    // Copy changed rows top to bottom of the card's picture into the scan; none
    // if bottom < top. source is width x height opaque ARGB pixels. A
    // BorderChange gives the border color until the beam reaches position end.
    // After the last change, the color from configure() applies.
    struct BorderChange { int end; uint32_t color; };
    void update(const uint32_t *source, int width, int height, int top, int bottom,
                const std::vector<BorderChange> *border_changes = nullptr) {
        const bool changing_border = border_changes && !border_changes->empty();
        if (changing_border || split_border) valid = false;
        split_border = changing_border;
        if (width_ != width || height_ != height) geometry_valid_ = false;
        if (source_stale || width_ != width || height_ != height) valid = false;
        if (valid && bottom < top && !chronology_dirty_) return;
        if (complex_) {
            update_fields(source, width, height, top, bottom, border_changes);
            return;
        }
        if (!valid) {
            // Only changes with the mode or border color, so most frames just
            // copy changed rows.
            build_spans(width);
            // Merge rows that are adjacent in the card's picture into
            // rectangles, even if the window wraps past the end of the count.
            regions.clear();
            for (const auto &span : spans) {
                if (span.source < 0) continue;
                for (int row = 0; row < y.count;) {
                    const int sy = y.position(row);
                    if (!signal_ || y.blank(sy) || sy >= height) { ++row; continue; }
                    const int first = row++;
                    while (row < y.count && y.position(row) == sy + row - first &&
                        y.position(row) < height && !y.blank(y.position(row))) ++row;
                    regions.push_back({span.left, first, span.count, row - first, span.source, sy});
                }
            }
        }
        width_ = width; height_ = height;
        output.resize(size_t(this->width()) * this->height());
        for (int row = 0; row < y.count; ++row) {
            const int sy = y.position(row);
            if (valid && (sy >= height || sy < top || sy > bottom)) continue;
            uint32_t *dest = output.data() + size_t(row) * x.count;
            compose_line(dest, sy, source, width, height, changing_border ? border_changes : nullptr);
            damage_top = std::min(damage_top, row);
            damage_bottom = std::max(damage_bottom, row);
        }
        valid = true;
        source_stale = false;
    }

    const uint32_t *pixels() const { return output.data(); }
    // Rows changed since uploaded(). None if bottom < top.
    int top() const { return damage_top; }
    int bottom() const { return damage_bottom; }
    // For a new texture, which needs all rows.
    void full_upload() { damage_top = 0; damage_bottom = height() - 1; }
    void uploaded() { damage_top = height(); damage_bottom = -1; }

private:
    void build_spans(int width) {
        spans.clear();
        for (int col = 0; col < x.count; ++col) {
            const int sx = x.position(col);
            const int source = !signal_ || x.blank(sx) ? -2 : sx < width ? sx : -1;
            if (!spans.empty() && ((source < 0 && spans.back().source == source) ||
                (source >= 0 && spans.back().source >= 0 &&
                 spans.back().source + spans.back().count == source))) ++spans.back().count;
            else spans.push_back({col, source, 1});
        }
    }
    void compose_line(uint32_t *dest, int sy, const uint32_t *source, int width, int height,
                      const std::vector<BorderChange> *changes) const {
        if (sy < 0 || !signal_ || y.blank(sy)) {
            std::fill_n(dest, x.count, 0xff000000);
            return;
        }
        for (const auto &span : spans) {
            if (span.source == -2) std::fill_n(dest + span.left, span.count, 0xff000000);
            else if (span.source >= 0 && sy < height)
                std::memcpy(dest + span.left, source + size_t(sy) * width + span.source, size_t(span.count) * 4);
            else if (!changes) std::fill_n(dest + span.left, span.count, border_);
            else {
                const int beam_y = interlaced_ ? (sy & 1) * (y.total / 2) + sy / 2 : sy;
                int done = 0;
                while (done < span.count) {
                    const int sx = x.position(span.left + done);
                    const int position = beam_y * x.total + sx;
                    const auto change = std::upper_bound(changes->begin(), changes->end(), position,
                        [](int p, const BorderChange &c) { return p < c.end; });
                    int part = x.samples ? 1 : std::min(span.count - done, x.total - sx);
                    if (change != changes->end()) part = std::min(part, change->end - position);
                    std::fill_n(dest + span.left + done, part, change == changes->end() ? border_ : change->color);
                    done += part;
                }
            }
        }
    }
    // Interlaced signal on a CRT. Odd field lines are not always exactly
    // halfway between even ones, so a scan row can show a line of each field.
    // This gives the host a still picture; beam movement is not modeled.
    //
    // even and odd are the frame lines for a row, -1 for none. weight is how
    // much of the row the odd line covers, in 1/phase_total. uniform: both
    // lines are blanked, or both are border.
    struct FieldRow { int even = -1, odd = -1, weight = 0, nearest_odd = -1; bool uniform = false; };
    void update_fields(const uint32_t *source, int width, int height, int top, int bottom,
                       const std::vector<BorderChange> *changes) {
        const int d = phase_total_;
        const int shift = -d - 2 * phase_;
        if (!geometry_valid_) {
            build_spans(width);
            field_rows.resize(y.count);
            chronology_dependent_ = false;
            for (int row = 0; row < y.count; ++row) {
                const int sy = y.position(row);
                auto &map = field_rows[row];
                map = {};
                if (!(sy & 1)) map.even = sy;
                // Odd field line that covers part of this row, and the size of
                // that part.
                int q = sy * d - shift;
                int k = q / d;
                if (q < 0 && q % d) --k;
                // Nearest odd field line for a row without a line. If two are
                // equally near, take the earlier one.
                const int lower = (k & 1) ? k : k - 1;
                const int nearest = q - lower * d <= (lower + 2) * d - q ? lower : lower + 2;
                map.nearest_odd = ((nearest % y.total) + y.total) % y.total;
                if (!(k & 1)) ++k;
                const int overlap = std::max(0, std::min((sy + 1) * d, (k + 1) * d + shift) -
                                                  std::max(sy * d, k * d + shift));
                if (overlap) {
                    map.odd = ((k % y.total) + y.total) % y.total;
                    map.weight = overlap;
                }
                // If both lines are blanked, or both are border, it doesn't
                // matter which field is newer, unless the border color changes
                // during the frame.
                if (map.even >= 0 && map.odd >= 0) {
                    auto uniform = [&](int line) {
                        return !signal_ || y.blank(line) ? 1 : line >= height ? 2 : 0;
                    };
                    const int a = uniform(map.even), b = uniform(map.odd);
                    map.uniform = a && a == b;
                }
                if (map.even >= 0 && map.odd >= 0) chronology_dependent_ = true;
                if (map.even < 0 && map.odd < 0) chronology_dependent_ = true;
            }
            scratch[0].resize(x.count);
            scratch[1].resize(x.count);
            geometry_valid_ = true;
        }
        width_ = width; height_ = height;
        output.resize(size_t(x.count) * y.count);
        for (int row = 0; row < y.count; ++row) {
            auto map = field_rows[row];
            const bool chronology_row =
                (map.even >= 0 && map.odd >= 0 && !(map.uniform && !changes)) ||
                (map.even < 0 && map.odd < 0);
            if (map.even < 0 && map.odd < 0) {
                // No line covers this row. Repeat a line of the newer field,
                // because a black row would show as a gap.
                const int sy = y.position(row);
                if (odd_field_) { map.odd = map.nearest_odd; map.weight = d; }
                else map.even = (sy + y.total - 1) % y.total;
            }
            if (valid && !(chronology_dirty_ && chronology_row) &&
                (map.even < top || map.even > bottom) &&
                (map.odd < top || map.odd > bottom)) continue;
            uint32_t *out = output.data() + size_t(row) * x.count;
            if (map.odd < 0 || (map.even >= 0 && !odd_field_)) {
                compose_line(out, map.even, source, width, height, changes);
            } else if (map.even < 0 || map.weight == d) {
                compose_line(out, map.odd, source, width, height, changes);
            } else {
                compose_line(scratch[0].data(), map.even, source, width, height, changes);
                compose_line(scratch[1].data(), map.odd, source, width, height, changes);
                // Newer odd line, which covers only part of the even line.
                for (int col = 0; col < x.count; ++col) {
                    const uint32_t a = scratch[1][col], b = scratch[0][col];
                    auto channel = [&](int bit) {
                        return ((((a >> bit) & 255) * map.weight + ((b >> bit) & 255) *
                            (d - map.weight) + d / 2) / d) << bit;
                    };
                    out[col] = 0xff000000 | channel(16) | channel(8) | channel(0);
                }
            }
            damage_top = std::min(damage_top, row);
            damage_bottom = std::max(damage_bottom, row);
        }
        valid = true; source_stale = false; chronology_dirty_ = false;
    }
    Axis x, y;
    int width_ = 0, height_ = 0;
    bool interlaced_ = false, valid = false, signal_ = true, source_stale = false;
    bool split_border = false;
    bool complex_ = false, odd_field_ = false, chronology_dependent_ = false, chronology_dirty_ = false;
    bool geometry_valid_ = false;
    int phase_ = 1, phase_total_ = 2;
    uint32_t border_ = 0xff000000;
    int damage_top = 0, damage_bottom = -1;
    // Run of columns. source is its first pixel in the card's picture, -1 for
    // border or -2 for black.
    struct Span { int left, source, count; };
    std::vector<Span> spans;
    std::vector<Region> regions;
    std::vector<FieldRow> field_rows;
    std::vector<uint32_t> scratch[2];
    std::vector<uint32_t> output;
};
