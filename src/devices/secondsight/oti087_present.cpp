/*
 *   Draws the picture of the Oak OTI-087X in step with the beam, and gives each
 *   completed picture and its border to the monitor. SecondSightDisplay calls
 *   completed_frame(), then frame_taken() when the monitor has the rows.
 *
 *   A program can change colors, registers and video RAM (VRAM) at any time,
 *   also in the middle of a line. Pixels that the beam has passed must stay as
 *   they were, so they are drawn just before such a change. All other pixels
 *   are drawn when the beam has done the last line, and not when the monitor
 *   asks for them, because after that line a program can already draw the next
 *   picture.
 *
 *   Where a change shows depends on how far ahead of the video connector the
 *   chip uses the changed value:
 *   - A FIFO in the Oak reads the VRAM ahead of the CRTC's count
 *     (before_vram_change()).
 *   - Colors and other registers apply to the pixel that goes into the Bt481,
 *     about two characters behind the count. It looks up the color some clocks
 *     after that, but it also stores a new color only some clocks after the
 *     write (L481A_C pp. 8, 35). These two times are nearly equal.
 *   - A new pitch, panning value or split applies from the next row
 *     (next_scan_row()).
 *
 *   Sources: IBM VGA/XGA Technical Reference, May 1992, pp. 2-67, 2-94, 2-95,
 *   2-103, 2-111 and 4-4; Brooktree Bt481A L481A_C pp. 8, 35 and 36.
 */

#include "oti087.hpp"
#include <cstring>
#include <utility>

OTI087::frame_t OTI087::completed_frame() {
    last_request = now;
    return {frame_pixels.empty() ? nullptr : frame_pixels.data(), present_top, present_bottom,
            border.empty() ? border_color().value : border.front().color, border.size() > 1 ? &border : nullptr};
}

void OTI087::present_rows(int top, int bottom) {
    present_top = present_bottom < present_top ? top : std::min(present_top, top);
    present_bottom = std::max(present_bottom, bottom);
}

int OTI087::crtc_position() const {
    int const position = beam_position(), total = timing.total_width * timing.total_height;
    return !finished && position >= total - timing.total_width + blank_position() ? position - total : position;
}

int OTI087::output_delay() const {
    // output_delay_characters() goes up to the video connector, and includes
    // three dots in IBM's DAC (p. 2-111, T8). This delay ends before the DAC.
    int const dots = output_delay_characters() * char_dots() - 3;
    return dots * horizontal_multiplier() / pixel_divisor();
}

int OTI087::pixels_before(int position) const {
    if (position <= 0)
        return 0;
    int const fields = timing.interlaced ? 2 : 1;
    int const lines = timing.total_height / fields, field_rows = timing.height / fields;
    int const line = position / timing.total_width, row = line % lines;
    int const x = row < field_rows ? std::min(position % timing.total_width, timing.width) : 0;
    return (line / lines * field_rows + std::min(row, field_rows)) * timing.width + x;
}

void OTI087::begin_picture() {
    drawn = colored = rows_valid = 0;
    early_writes.clear();
    finished = render_colors_valid = false;
    bool const drawn_before = drawing;
    // Three frames are enough for a monitor that asks later than usual.
    drawing = now - last_request < 3 * timing.frame_period();
    // A cursor or a character that blinks changes only in frames with these
    // numbers.
    bool const blinks = ++frames % ((ext[0x4c] & 1) ? 4 : 16) == 0;
    changed_before = changed || blinks || !drawn_before;
    changed = false;
    if (!drawing) {
        watched = near = {0, 0};
        near_font = false;
        border.clear();
        return;
    }
    watch_all_vram();
    update_rows();
}

void OTI087::finish_picture() {
    int const width = timing.width, height = timing.height;
    // These pictures change without a write. A scan test shows the Z180's data
    // bus, and the Bt481 wakes up some time after the command.
    if (scan_test() || ramdac.asleep())
        changed = true;
    if (drawing && (changed || changed_before || frame_pixels.empty())) {
        frame_pixels.resize(width * height);
        render_colors_valid = false;
        draw_to(drawn, drawn);
        if (!finish_packed()) {
            beam_pixels.resize(width * height);
            draw_pixels({beam_pixels.data(), width, height, width}, drawn, width * height);
            std::swap(beam_pixels, frame_pixels);
            present_rows(0, height - 1);
            std::fill(packed_valid.begin(), packed_valid.end(), 0);
        }
    }
    drawn = colored = width * height;
    finished = true;
    near = {0, 0};
    near_font = false;
    present_border();
}

void OTI087::draw_pixels(ss_video_buffer_t surface, int from, int end) {
    int const width = timing.width;
    update_rows();
    while (from < end) {
        int const left = from % width, y = picture_row(from / width);
        // Without interlace, all whole rows go together.
        int const count = left || timing.interlaced ? 1 : std::max(1, (end - from) / width);
        int const right = std::min(width, left + end - from);
        render_part(surface, {left, right - 1, y, y + count - 1});
        from += right - left + (count - 1) * width;
    }
}

uint32_t OTI087::final_color(uint32_t pixel) {
    if (!(attribute.index & 0x20))
        return 0xff000000;
    switch (pixel >> 8) {
        case 0: return render_dac_colors[pixel];
        case ATTRIBUTE_INDEX >> 8: return render_attribute_colors[pixel & 15];
        case DAC_INDEX >> 8: return ramdac.pixel_select(pixel);
        case OVERSCAN_INDEX >> 8: return border_color();
    }
    return pixel;
}

void OTI087::draw_to(int read, int output) {
    int const width = timing.width, height = timing.height;
    ss_video_buffer_t surface{beam_pixels.data(), width, height, width};
    if (colored < std::min(drawn, output)) {
        prepare_render_colors();
        for (; colored < std::min(drawn, output); ++colored) {
            uint32_t &pixel = surface.pixel(picture_row(colored / width), colored % width);
            pixel = final_color(pixel);
        }
    }
    if (std::max(read, output) <= drawn)
        return;
    beam_pixels.resize(width * height);
    surface.pixels = beam_pixels.data();
    if (output > drawn) {
        draw_pixels(surface, drawn, output);
        drawn = colored = output;
    }
    if (read > drawn) {
        draw_indexes = true;
        draw_pixels(surface, drawn, read);
        draw_indexes = false;
        drawn = read;
    }
}

void OTI087::render_frame(ss_video_buffer_t surface) {
    draw_to(drawn, drawn);
    int const width = timing.width;
    uint32_t const *const source = (finished ? frame_pixels : beam_pixels).data();
    for (int from = 0; from < drawn; from += width) {
        int const y = picture_row(from / width);
        std::memcpy(&surface.pixel(y, 0), source + y * width, std::min(width, drawn - from) * sizeof(uint32_t));
    }
    draw_pixels(surface, drawn, width * timing.height);
}

void OTI087::before_color_change() {
    if (drawing) {
        int const position = output_position(), output = pixels_before(position);
        border_to(position);
        draw_to(output, output);
    }
    render_colors_valid = false;
    changed = true;
}

void OTI087::before_picture_change() {
    before_color_change();
    beam_spans_valid = false;
    if (finished)
        return;
    // For the FIFO, a row needs its address when the first word is read.
    update_rows();
    rows_valid = std::min(rows_valid, pixels_before(fifo_line() + timing.total_width - 1) / timing.width);
    if (drawing)
        watch_all_vram();
}

void OTI087::panning_changed() {
    if (finished)
        return;
    int const position = crtc_position(), width = timing.total_width;
    int const begun = position < 0 ? 0 : pixels_before((position / width + 1) * width - 1) / timing.width;
    for (int n = begun; n < rows_valid; ++n)
        rows[picture_row(n)].pan = attribute.pel_shift;
    drawn = std::min(drawn, begun * timing.width);
    colored = std::min(colored, drawn);
    if (!drawing || early_row * width != fifo_line() || position >= early_row * width)
        return;
    // In the blanking, the FIFO has already read the first pixels of the next
    // row, and the new panning moves them too. Draw them again from the bytes
    // that it read then: put the old bytes back, from the last write to the
    // first, and then do the writes again in their order. Before each one, draw
    // the pixels that the FIFO had read until then.
    auto const exchange = [&](early_write_t &write) { std::swap(memory[storage_address(write.address)], write.old); };
    std::for_each(early_writes.rbegin(), early_writes.rend(), exchange);
    for (early_write_t &write : early_writes) {
        draw_to(pixels_read(write.words, write.address), pixels_before(output_position()));
        exchange(write);
    }
}

// Address and row state go on from one row to the next, with the registers of
// that time. So a change during the frame moves only the rows after it.
void OTI087::update_rows() {
    if (rows_valid == timing.height)
        return;
    int const field_rows = timing.height / (timing.interlaced ? 2 : 1);
    rows.resize(timing.height);
    for (; rows_valid < timing.height; ++rows_valid) {
        scan_row_t &row = rows[picture_row(rows_valid)];
        if (int const line = rows_valid % field_rows) {
            row = rows[picture_row(rows_valid - 1)];
            next_scan_row(row, line - 1);
        } else {
            // An odd field starts one row later.
            unsigned const field = rows_valid / field_rows;
            row = {crtc.start_addr + field * crtc.offset * 2, crtc.preset_row_scan, 0, 0, 0};
        }
        row.pan = attribute.pel_shift;
    }
    if (!drawing || finished)
        return;
    near_font = !packed() && !gc.alpha_dis;
    if (near_font || scan_test() || (ext[0x4c] & 1)) {
        watched = {0, VRAM_SIZE};
        return;
    }
    uint32_t low = ~0U, high = 0;
    for (int number = drawn / timing.width; number < timing.height; ++number) {
        uint32_t const address = rows[picture_row(number)].address;
        low = std::min(low, address);
        high = std::max(high, address);
    }
    watched = shown_range(low, high);
}

OTI087::range_t OTI087::shown_range(uint32_t low, uint32_t high) const {
    uint32_t first, end;
    if (packed()) {
        first = low * 8;
        end = high * 8 + (timing.width + 7) * ramdac.bytes_per_pixel();
    } else {
        low += crtc.byte_panning;
        high += crtc.byte_panning + ((crtc.horz_disp_end + 2) >> count_shift());
        // display_address() can move the high bits of the count, or bits of the
        // row in the character, to other places. Then the order stays only if
        // these bits are the same in the whole range.
        bool const byte_mode = crtc.word_mode && !crtc.dw;
        if (!crtc.map13 || !crtc.map14 || sequencer.address_mask != ~0U || (!byte_mode && (low ^ high) >> 12))
            return {0, VRAM_SIZE};
        first = display_address(low, 0) * 4;
        end = (display_address(high, 0) + 1) * 4;
    }
    return {first, end - first};
}

OTI087::range_t OTI087::shown_rows(int first, int last) const {
    scan_row_t const &top = rows[picture_row(first)], &bottom = rows[picture_row(last)];
    // shown_range() works only if the addresses go up from the first row to the
    // last. A cursor has its own address, and a scan test shows no VRAM.
    bool const one_field = !timing.interlaced || first / (timing.height / 2) == last / (timing.height / 2);
    if (!one_field || top.splits != bottom.splits || top.address > bottom.address || (ext[0x4c] & 1) || scan_test())
        return {0, VRAM_SIZE};
    return shown_range(top.address, bottom.address);
}

void OTI087::watch_all_vram() {
    watched = near = {0, VRAM_SIZE};
    near_row = timing.height - 1;
}

double OTI087::follow_beam() {
    double const frame_end = next_picture - now;
    if (!drawing || finished)
        return frame_end;
    update_rows();
    // With eight rows, this call is rare, and near is still small.
    int const width = timing.width, ahead = 8, line = fifo_line();
    near_row = std::min(pixels_before(line) / width + ahead, timing.height - 1);
    near = shown_rows(std::min(drawn / width, near_row), near_row);
    // near has one row more than this time needs: the FIFO reads a row already
    // in the blanking before it, and a write can stay in the write cache before
    // it goes to the DRAM.
    int const end = line + ahead * timing.total_width;
    return std::min(frame_end, (end - crtc_position()) * pixel_time);
}

int OTI087::fifo_line() const {
    int const position = crtc_position(), width = timing.total_width;
    if (position < 0)
        return 0;
    return (position / width + (position % width >= blank_position())) * width;
}

int OTI087::pixels_read(int words, uint32_t address) const {
    int const line = dram.row() * timing.total_width;
    int const row = std::min(pixels_before(line) / timing.width, timing.height - 1);
    int x;
    if (packed())
        x = words * 4 / ramdac.bytes_per_pixel();
    else
        x = (words - font_byte(address)) * char_dots() * horizontal_multiplier() / pixel_divisor();
    // Panning moves the pixels to the left.
    x -= int(horizontal_pan(rows[picture_row(row)]));
    return pixels_before(line + std::clamp(x, 0, timing.total_width - 1));
}

void OTI087::before_vram_change(uint32_t address) {
    if (bus_time)
        advance(bus_time());
    if (finished || !drawing)
        return;
    update_rows();
    dram.settle();
    int const position = crtc_position(), width = timing.width, line = dram.row() * timing.total_width;
    // At the end of a frame: the beam is already in the blanking before line 0,
    // but the DRAM did this write before that, when it still worked for a line
    // of the old frame. That picture is complete.
    if (position < 0 && line)
        return;
    // In the blanking before this row: panning_changed() needs the old byte.
    if (position < line) {
        if (early_row != dram.row())
            early_writes.clear();
        early_row = dram.row();
        early_writes.push_back({address, memory[storage_address(address)], dram.words_read()});
    }
    int const row = std::min(pixels_before(line) / width, timing.height - 1);
    int const read = pixels_read(dram.words_read(), address);
    if (read <= drawn || (!font_byte(address) && !shown_rows(std::min(drawn / width, row), row).contains(address)))
        return;
    draw_to(read, pixels_before(output_position()));
    near = shown_rows(std::min(drawn / width, near_row), near_row);
}

void OTI087::hold_output() {
    int const position = output_position(), number = pixels_before(position), width = timing.width;
    bool const inside = pixels_before(position + 1) != number;
    // Behind the last pixel of a row, the border gets the color of that pixel.
    // At all other places outside the picture, the color stays the same.
    bool const behind = !inside && position > 0 && pixels_before(position - 1) != number;
    if (!drawing || finished || (!inside && !behind))
        return;
    border_to(position);
    int const end = inside ? std::min(number + HELD_PIXELS, (number / width + 1) * width) : number;
    draw_to(end, end);
    auto pixel = [&](int n) { return beam_pixels.begin() + picture_row(n / width) * width + n % width; };
    uint32_t const held = behind || number % width ? *pixel(number - 1) : border_color().value;
    if (behind)
        new_border.push_back({position + HELD_PIXELS, held});
    std::fill_n(pixel(number), end - number, held);
    // draw_to() can have calculated the colors before the change that comes
    // now.
    render_colors_valid = false;
    changed = true;
}

uint8_t OTI087::output_pixel(int x, int y) {
    if (!sequencer_shows())
        return 0;
    if (x < 0) {
        x += timing.total_width;
        y = (y ? y : timing.total_height) - 1;
    }
    int const width = timing.width, line = y;
    if (timing.interlaced)
        y = y % (timing.total_height / 2) * 2 + y / (timing.total_height / 2);
    bool const inside = x < width && y < timing.height;
    // Guess: zeros in the blanking, as on an EGA, whose monitor is connected to
    // these outputs. Only the diagnostic bits of Input Status 1 show this.
    if (blanked(x, y))
        return 0;
    if (!inside || !(attribute.index & 0x20))
        return attribute.data[0x11];
    update_rows();
    // Before drawn, beam_pixels has what the FIFO read.
    bool const read = drawn && !finished && pixels_before(line * timing.total_width + x) < drawn;
    if (!read && simple_pixels())
        return pixel_index(y, x);
    if (!read) {
        // These pixels of beam_pixels are free.
        beam_pixels.resize(width * timing.height);
        draw_indexes = true;
        render_part({beam_pixels.data(), width, timing.height, width}, {x, x, y, y});
        draw_indexes = false;
    }
    uint32_t const pixel = beam_pixels[y * width + x];
    switch (pixel >> 8) {
        case 0: return pixel & (packed() ? 255 : (attribute.data[0x12] & 15) * 17);
        case ATTRIBUTE_INDEX >> 8: return attribute_index(pixel);
        case DAC_INDEX >> 8: return pixel;
        case OVERSCAN_INDEX >> 8: return attribute.data[0x11];
    }
    // Direct color: the first byte of the pixel.
    return packed() ? pixel_index(y, x) : 0;
}

// Overscan color of the current time (IBM p. 2-94).
void OTI087::border_to(int position) {
    int const end = timing.total_width * timing.total_height;
    uint32_t const color = border_color().value;
    auto add = [&](int to) {
        if (!new_border.empty() && new_border.back().color == color && new_border.back().end <= to)
            new_border.back().end = to;
        else
            new_border.push_back({to, color});
    };
    // In the first pixels of a frame, the output is still in the frame before.
    if (position < 0)
        position += end;
    if (position < (new_border.empty() ? border_start : new_border.back().end))
        add(end);
    add(position);
}

// Put the new parts in their places in border. Other parts stay, as on the
// screen of a real monitor.
void OTI087::present_border() {
    if (!drawing)
        return;
    int const end = timing.total_width * timing.total_height;
    border_to(output_position());
    if (border.empty())
        border = {{end, new_border.front().color}};
    for (auto const &part : new_border) {
        int const start = border_start % end;
        std::vector<BorderChange> next;
        auto add = [&](int to, uint32_t color) {
            if (!next.empty() && next.back().color == color)
                next.back().end = to;
            else
                next.push_back({to, color});
        };
        int from = 0;
        for (auto const &old : border) {
            if (from < start)
                add(std::min(start, old.end), old.color);
            from = old.end;
        }
        add(part.end, part.color);
        for (auto const &old : border)
            if (old.end > part.end)
                add(old.end, old.color);
        border = std::move(next);
        border_start = part.end;
    }
    new_border.clear();
}
