/*
 *   Calculates how long the Z180 waits for the Oak OTI-087X's video RAM. The
 *   chip reads the picture from the same DRAM and also refreshes it, so this
 *   wait depends on where the beam is.
 *
 *   Nothing here runs between two accesses of the Z180. Each access first
 *   calculates which picture and refresh cycles the DRAM has done since the
 *   access before it (run()). Then it takes its own cycle and returns its wait
 *   states.
 *
 *   Lengths of the DRAM cycles come from Oak's databook (p. 56), in clocks of
 *   40 MHz. It doesn't describe how the chip shares the DRAM, but other facts
 *   show it:
 *   - The display FIFO has 16 words of 32 bits. Its level in extended register
 *     $20 goes from 0 to 15 (p. 41), and the DRAM has 32 data lines.
 *   - While the FIFO has space, the DRAM reads the next word of the picture. A
 *     Z180 access waits only for the word that it reads now. But if the FIFO
 *     has fewer words than the minimum in register $20, the DRAM first reads
 *     words until it has that many. IBM and VLSI describe this for their chips
 *     with such a minimum (US patents 5617118, Fig. 4, and 5319388).
 *   - A Z180 access waits for no more than one refresh cycle. If it waited for
 *     all refresh cycles of a line, the card would lose copies of the Apple's
 *     screen (second-sight-reference docs/07-glue-logic.md, "Copy timing
 *     budget").
 *
 *   Comments that start with "Guess:" mark what no source tells, and say how
 *   much depends on it.
 */
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

class OTI087DRAM {
public:
    static constexpr double CLOCK_HZ = 40e6;

    // Everything that the chip's registers and the Z180's clock decide. Times
    // are in clocks of the DRAM, with a fraction.
    struct Setup {
        // Raster. A line starts here with its horizontal blanking, because the
        // DRAM then starts to read the picture of that line.
        double start = 0;  // when line 0 of any one frame starts
        double line = 1;   // length of a line
        double blank = 0;  // length of the blanking at the start of a line
        double word = 8;   // how long one word lasts in the picture
        int words = 0;     // words of picture in a line
        bool paged = true; // the words of a line come from an open page. If
                           // false, each one needs a whole DRAM cycle.
        int refresh = 0;   // refresh cycles in a line
        int shown = 0;     // lines with a picture in a field
        int field = 1;     // lines in a field
        int lines = 1;     // lines in a frame, which has one or two fields
        // Accesses of the Z180
        bool read_cache = false, write_cache = false;
        bool flush = false; // a write never joins another one in the write cache
        int read_words = 1; // 2 if a read needs 64 bits
        int minimum = 0;     // FIFO words that go before a Z180 access
        int board_waits = 0; // wait states that the board adds to each access,
                             // also if the chip needs fewer
        // Bus cycles of the Z180. They start at a tick, which is half a PHI
        // (PHI is the clock of the Z180).
        double tick = 1;    // length of a tick
        double command = 0; // when the chip sees the command of a read that
                            // starts at tick 0. A write's comes one tick later.
        double ready = 0;   // how long after the command of a read the chip can
                            // answer without a wait state. After a write's
                            // command it has one tick less.
    };
    // Word of the video RAM that an address is in, and a bit for each of its
    // four bytes that a write changes
    struct Place {
        uint32_t word;
        uint8_t planes;
    };
    std::function<Place(uint32_t address, bool write)> place;

    // Before a value in Setup changes, call finish_write(), because a write
    // that post() stored needs the old values. Call set_up() before the next
    // access.
    void finish_write() {
        settle();
        settled = NEVER;
    }
    void set_up(Setup const &next_setup) {
        setup = next_setup;
        word_work = setup.paged ? PAGE : RANDOM;
        open_work = setup.paged ? DATA - PAGE : 0;
        setup.word = std::max<double>(word_work, setup.word);
        lines_per_clock = 1 / setup.line;
        ticks_per_clock = 1 / setup.tick;
        word_time = int64_t(setup.word * ONE);
        word_rate = int64_t(ONE / setup.word);
        tick_time = int64_t(setup.tick * ONE);
        ready_time = int64_t(setup.ready * ONE);
        phi_rate = int64_t(ONE / (2 * setup.tick));
        // A Z180 bus cycle has three PHI, and the command of a read comes one
        // tick earlier in its cycle than that of a write.
        next_access = int64_t(5 * setup.tick);
        line_end = 0;
        // While a Z180 access uses the DRAM, picture words become due that it
        // can't read. It catches up because it reads a word in word_work
        // clocks, but the picture needs one only every setup.word clocks: this
        // takes work / (1 - word_work / setup.word) clocks. Then it reads one
        // more word, so that its page is open again, and no trace of the access
        // is left.
        // This function returns that time in ticks, rounded up.
        auto const ticks = [&](int work) {
            return uint64_t((work / (1 - word_work / setup.word) + setup.word + 1) / setup.tick + 1);
        };
        int const one = DATA + PRECHARGE + RANDOM;
        int const line_start = FIFO_WORDS * word_work + REFRESH_SETUP + RANDOM * setup.refresh;
        double const border = std::max(0.0, setup.line - setup.blank - setup.words * setup.word);
        board_waits_enough = waits(tick_time) <= unsigned(setup.board_waits);
        // post() is only for writes that go into the write cache and need no
        // more than the board's wait states. With these limits on minimum and
        // word, the FIFO also always has enough words when such a write goes to
        // the DRAM.
        bool const posts = setup.write_cache && board_waits_enough &&
                           setup.minimum <= 12 && setup.word > 1.5 * word_work;
        short_gap = posts ? ticks(one + DATA) : NEVER;
        long_gap = posts ? ticks(2 * one + PRECHARGE + DATA + line_start) + uint64_t(border / setup.tick) : NEVER;
        settled = NEVER;
    }

    // Fast way for most writes. If the DRAM has caught up since the last
    // access, the write cache is empty, and a write needs only the board's wait
    // states. Its DRAM cycle can only delay an access that comes soon after it,
    // so post() just stores the write, and such an access calculates it.
    // Returns false if this write needs access().
    bool post(uint32_t address, uint64_t tick) {
        ++tick; // to the command of a write
        if (tick < settled)
            return false;
        posted = true;
        posted_address = address;
        posted_tick = tick;
        settled = tick + (tick < quiet_end ? short_gap : long_gap);
        return true;
    }

    // Wait states that a Z180 bus cycle needs if it starts at tick. This can be
    // 0 in place of a correct number that the board adds anyway.
    unsigned access(bool write, uint32_t address, uint64_t tick) {
        if (posted) {
            if (tick < settled)
                settle();
            posted = false;
            cached_word = NO_WORD;
        }
        return write ? timed_access(true, address, tick + 1) : timed_access(false, address, tick);
    }
    // Calculate the DRAM cycle of the write that post() stored.
    [[gnu::noinline]] void settle() {
        if (!posted)
            return;
        posted = false;
        timed_access(true, posted_address, posted_tick);
    }
    // Calculate the picture and refresh cycles up to this clock.
    void run_to(double clock) {
        settle();
        int64_t const now = int64_t(clock);
        if (now - line >= line_length)
            start_line(now);
        run(now);
    }
    // Raster line whose picture the DRAM reads, and how many of its words it
    // has read. In the horizontal blanking, this is already the next line.
    int row() const { return line_row; }
    int words_read() const { return words_in; }

private:
    // Lengths in clocks of the DRAM. A random cycle opens a page and closes it
    // again, and its data comes after DATA clocks. A page that stays open gives
    // each next word in PAGE clocks, and needs PRECHARGE clocks before another
    // page can open. A refresh is a random cycle, and the first one of a line
    // starts one clock later.
    static constexpr int RANDOM = 7, DATA = 4, PRECHARGE = 3, PAGE = 2, REFRESH_SETUP = 1;
    // From the DRAM's data to the Z180's bus.
    // Guess: one clock, for a register at the chip's output. Without it, an
    // average read needs 0.4 wait states less.
    static constexpr int READ_PIPELINE = 1;
    static constexpr int FIFO_WORDS = 16;
    static constexpr uint32_t NO_WORD = ~0U;
    static constexpr uint64_t NEVER = uint64_t(1) << 62;
    // Fixed-point numbers with 32 bits after the point, where ONE is 1.0. Names
    // that end in _time are times in clocks, and _rate is 1 / _time. Every
    // access calculates with them, and they are faster than double.
    static constexpr int64_t ONE = int64_t(1) << 32;
    static int64_t whole_clock(int64_t time) { return (time + ONE - 1) >> 32; }

    Setup setup;
    double lines_per_clock = 1, ticks_per_clock = 1;
    int64_t word_time = ONE, word_rate = ONE, tick_time = ONE, ready_time = 0, phi_rate = 0;
    int64_t next_access = 0; // shortest time between two accesses, in clocks
    // Clocks for a word of the picture, and how many more if it opens a page
    int word_work = PAGE, open_work = DATA - PAGE;
    // True if the board's wait states are enough for a write when the chip is
    // ready as soon as it sees the command. That is so at the card's normal 18
    // MHz, but not at 36 MHz, which a program can select with bit 7 of the
    // Z180's CCR register.
    bool board_waits_enough = false;

    // From the tick settled on, the DRAM has caught up, and the last access has
    // no effect on a later one. That is short_gap ticks after this access. But
    // from quiet_end on, the next line can start before that, so the time is
    // long_gap, which includes the FIFO fill and the refresh of that line.
    uint64_t settled = NEVER, quiet_end = 0, short_gap = NEVER, long_gap = NEVER;
    // Write that post() stored
    bool posted = false;
    uint32_t posted_address = 0;
    uint64_t posted_tick = 0;

    // Line whose picture the DRAM reads. line is its first clock, and
    // line_length counts the clocks up to the next one.
    int line_row = 0;
    int64_t line = 0, line_length = 0;
    // Converts a tick to a time in the line without a double: known_tick is at
    // known_time. From the tick line_end on, the next line can have started.
    uint64_t known_tick = 0, line_end = 0;
    int64_t known_time = 0;
    // Work of this line. starting is true until the FIFO is full and no refresh
    // cycle is left.
    bool starting = false;
    int refresh = 0;  // refresh cycles that are left
    int words_in = 0; // words that the DRAM has read
    // A full FIFO has space for its next word at next_time, one word_time later
    // for the word after it, and for the last word of the line at last_time.
    // Both count from the start of the line.
    int64_t next_time = 0, last_time = -1;
    // State of the DRAM, and the clock at which its last cycle ends
    int64_t busy = 0;
    bool page_open = false;
    // Last read and last write of the Z180, in clocks
    int64_t read_end = 0, write_start = 0, write_end = 0;
    // Words in the read cache and in the write cache.
    // Guess: each cache has one word of 32 bits, as wide as the DRAM, and each
    // write empties the read cache. Oak doesn't give their size (p. 5). A
    // larger read cache would save waits when a program reads one address after
    // the other, but the firmware draws the Apple's screen with this cache off.
    // A cached write goes to the DRAM as soon as the DRAM is free. A larger
    // write cache would save almost nothing, because the DRAM is faster than
    // the Z180's writes.
    uint32_t cached_word = NO_WORD;
    Place written{NO_WORD, 0};

    // access() for a command that is at tick, plus setup.command.
    [[gnu::always_inline]] unsigned timed_access(bool write, uint32_t address, uint64_t tick) {
        if (tick >= line_end) [[unlikely]] {
            double const clock = double(tick) * setup.tick + setup.command;
            start_line(int64_t(clock));
            known_tick = tick;
            known_time = int64_t((clock - double(line)) * ONE);
            auto const tick_at = [&](int64_t at) {
                return tick + int64_t(double(at - (known_time >> 32)) * ticks_per_clock);
            };
            line_end = tick_at(line_length - 1);
            quiet_end = tick_at(last_time < 0 ? line_length : std::min(line_length, last_time >> 32)) - short_gap;
            settled = NEVER;
        }
        // Clock in which the chip sees the command, and how far this clock has
        // gone then (a fraction of ONE)
        int64_t const time = int64_t(tick - known_tick) * tick_time + known_time;
        int64_t const at = line + (time >> 32), part = time & (ONE - 1);
        int64_t const write_less = write ? tick_time : 0; // time that only a read has
        int const length = write ? 0 : (setup.read_words - 1) * PAGE;
        bool const cached = write ? setup.write_cache : setup.read_cache && setup.read_words == 1;
        uint32_t word = NO_WORD;
        if (write && cached && at < write_start && !setup.flush) {
            // While a write in the cache still waits for the DRAM, a write to
            // other bytes of the same word joins it and needs no cycle.
            Place const next = place(address, true);
            if (next.word == written.word && !(written.planes & next.planes)) {
                written.planes |= next.planes;
                cached_word = NO_WORD;
                return waits(write_less - part);
            }
        } else if (!write && cached) {
            word = place(address, false).word;
            if (word == cached_word && at >= read_end)
                return waits(-part);
        }

        // An access can't start before the DRAM cycle of the last write ends.
        int64_t from = at;
        if (at < write_end) [[unlikely]] {
            from = write_end;
            if (from - line >= line_length) {
                int64_t const line_before = line;
                start_line(from);
                known_time -= (line - line_before) * ONE;
            }
        }
        bool caught_up = run(from);
        // This is a branch and not std::max() for speed. Most accesses find the
        // DRAM idle, and the host processor predicts that, so it doesn't wait
        // for busy before it continues.
        if (busy < from) [[likely]]
            busy = from;
        // When the DRAM has caught up, the FIFO has 11 words or more, so only a
        // larger minimum needs this test.
        if (!caught_up || setup.minimum > 11) {
            while (low(busy + (page_open ? PRECHARGE : 0))) {
                if (words_in >= FIFO_WORDS)
                    next_time += word_time;
                read_word(busy);
                caught_up = false;
            }
        }
        int64_t const start = busy + (page_open ? PRECHARGE : 0);
        page_open = false;
        busy = start + RANDOM + length;
        cached_word = word;
        int64_t ready;
        if (write) {
            ready = cached ? from : busy;
            write_start = start;
            write_end = busy;
            // place() is slow, so call it only if the next access can come
            // before this write starts. Only then can that access join it.
            written = start - at > next_access ? place(address, true) : Place{NO_WORD, 0};
        } else {
            ready = read_end = start + DATA + READ_PIPELINE + length;
        }
        // Most writes go into the empty write cache, so the chip is ready at
        // once, and waits() is not necessary.
        unsigned const count = ready == at && board_waits_enough ? 0 : waits((ready - at) * ONE + write_less - part);
        bool const quiet = from == at && tick < quiet_end;
        // If the chip is late, the DRAM cycle can also start later, but by no
        // more than the wait.
        settled = caught_up ? tick + 2 * count + (quiet ? short_gap : long_gap) : NEVER;
        return count;
    }

    // Make the line at the clock now the current one.
    [[gnu::noinline]] void start_line(int64_t now) {
        double const number = std::floor((double(now) - setup.start) * lines_per_clock);
        double const start = setup.start + number * setup.line;
        int64_t const first = int64_t(start) + 1;
        line_row = int(int64_t(number) % setup.lines);
        if (line_row < 0)
            line_row += setup.lines;
        int const words = line_row % setup.field < setup.shown ? setup.words : 0;
        // After a register change, this function is also called in the middle
        // of a line, whose words and refresh cycles then stay done.
        if (first != line) {
            // A Z180 cycle from the line before can still run. Everything else
            // of that line is done.
            busy = std::max({first, write_end, read_end + RANDOM - DATA - READ_PIPELINE});
            page_open = false;
            refresh = setup.refresh;
            words_in = 0;
        } else if (last_time < 0)
            words_in = 0;
        line = first;
        line_length = int64_t(start + setup.line) + 1 - line;
        int64_t const blank_time = int64_t((start + setup.blank - double(line)) * ONE);
        words_in = std::min(words_in, words ? words + FIFO_WORDS : 0);
        next_time = blank_time + (std::max(0, words_in - FIFO_WORDS) + 1) * word_time;
        last_time = words ? blank_time + words * word_time : -1;
        starting = refresh || (words && words_in < FIFO_WORDS);
    }

    // Calculate all picture and refresh cycles that start before the clock now.
    // Returns true if the DRAM has caught up: no cycle is left that could start
    // before now.
    [[gnu::always_inline]] bool run(int64_t now) {
        if (starting && !run_start(now))
            return false;
        int64_t const end_time = std::min((now - line - 1) * ONE, last_time);
        if (next_time > end_time)
            return true;
        // more counts the words after the next one for which the FIFO also
        // has space: (end_time - next_time) / word_time. A multiplication by
        // word_rate is faster than the division. Its result can be one too
        // small, which the second line corrects.
        int64_t more = (((end_time - next_time) >> 16) * word_rate) >> 48;
        more += next_time + (more + 1) * word_time <= end_time;
        // When the last of these words starts: directly behind all others, or,
        // if the DRAM is faster than the picture, when there is space for it
        int64_t const first = std::max(busy, line + whole_clock(next_time));
        int64_t const last = std::max(first + (page_open ? 0 : open_work) + more * word_work,
                                      line + whole_clock(next_time + more * word_time));
        if (last < now) [[likely]] {
            busy = last + word_work;
            page_open = setup.paged;
            words_in += int(more) + 1;
            next_time += (more + 1) * word_time;
            return true;
        }
        // Not all of them fit before now, so do them one by one.
        for (; next_time <= end_time; next_time += word_time) {
            if (busy >= now)
                return false;
            read_word(std::max(busy, line + whole_clock(next_time)));
        }
        return true;
    }
    // First part of run(), at the start of a line: fill the FIFO, then do the
    // refresh cycles. Returns false if a part of this work is left.
    //
    // Guess: this starts together with the horizontal blanking, as in Intel's
    // 82786 (US patent 4855813), and the refresh comes last. An early fill
    // leaves the Z180 the most time. If the chip starts later, the waits stay
    // almost the same, but the next line can still show a byte, a start address
    // or a pitch that the Z180 writes early in the blanking. Here the chip has
    // already read them then, so the change shows one line later.
    [[gnu::noinline]] bool run_start(int64_t now) {
        if (words_in < FIFO_WORDS && last_time >= 0) {
            if (busy >= now)
                return false;
            int64_t const first = busy + (page_open ? 0 : open_work);
            int const count = int(std::clamp<int64_t>((now - first + word_work - 1) / word_work, 1, FIFO_WORDS - words_in));
            busy = first + count * word_work;
            page_open = setup.paged;
            words_in += count;
            if (words_in < FIFO_WORDS)
                return false;
        }
        if (refresh) {
            int64_t const first = busy + (page_open ? PRECHARGE : 0) + REFRESH_SETUP;
            if (first - REFRESH_SETUP >= now)
                return false;
            int const count = int(std::clamp<int64_t>((now - first + RANDOM - 1) / RANDOM, 1, refresh));
            busy = first + count * RANDOM;
            page_open = false;
            refresh -= count;
            if (refresh)
                return false;
        }
        starting = false;
        return true;
    }
    // Read a word of the picture from this clock on.
    void read_word(int64_t start) {
        busy = start + word_work + (page_open ? 0 : open_work);
        page_open = setup.paged;
        ++words_in;
    }
    // True if the FIFO has fewer words than the minimum at this clock.
    bool low(int64_t at) const {
        if (words_in < setup.minimum)
            return last_time >= 0;
        int64_t const time = next_time + (std::min(words_in, FIFO_WORDS) - setup.minimum) * word_time;
        return time <= std::min((at - line) * ONE, last_time);
    }

    // Wait states if the chip is ready this time after the command of a read. A
    // write has one tick less, so add tick_time for it. Each wait state is a
    // whole PHI, so this rounds up. late loses its low 12 bits, so that the
    // product, with 52 bits after the point, fits into 64 bits.
    unsigned waits(int64_t time) const {
        int64_t const late = time - ready_time;
        return late > 0 ? unsigned(((late >> 12) * phi_rate + (int64_t(1) << 52) - 1) >> 52) : 0;
    }
};
