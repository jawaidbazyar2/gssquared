// Synthetic WOZ 2.1 loader and drive tests. No ROMs or disk captures required.
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include "devices/floppy/Floppy_woz.hpp"
#include "devices/iwm/IWMWriteShift.hpp"

uint64_t debug_level = 0;
void SoundEffect::play(uint64_t, SoundChannel) {} // No audio backend in this test.
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)

// Keep the gap examples in exact microseconds, independently of machine timing.
class MicrosecondClock : public NClockII {
public:
    MicrosecondClock() { current.vid_cycles_per_second = 1'000'000; }
};

class TestDrive : public Floppy_woz {
public:
    explicit TestDrive(NClockII &source) : Floppy_woz(nullptr, &source, nullptr) {}
    uint64_t now = 0;
    int slot = 0;
    uint64_t get_current_time() override { return now; }
    int current_tmap_index() const override { return slot; }
    int get_track() override { return slot; }
    int get_side() override { return 0; }
    void set_phase(uint8_t, uint8_t) override {}
    void play_sound(uint64_t) override {}
    void debug(DebugFormatter *) override {}
    uint8_t read_sense() override { return write_protect; }
    void seek(int index) { slot = index; update_track_ptr(); }
    uint64_t position() const { return head_position; }
    uint64_t advance(unsigned cycles, bool sync_write = false) {
        now += cycles;
        return fast_forward(sync_write);
    }
    const woz_track_t &track() const { return *cur_track_ptr; }
};

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string path = "wozflux-test-" + std::to_string(stamp) + ".woz";
    std::vector<uint8_t> b(6 * 512 + 168);
    auto put = [&](size_t offset, unsigned value) {
        b[offset] = value;
        b[offset+1] = value >> 8;
    };
    auto save = [&]() {
        std::ofstream file(path, std::ios::binary);
        CHECK(file.write(reinterpret_cast<const char *>(b.data()), b.size()));
    };
    memcpy(b.data(), WOZ2_MAGIC, 8);
    memcpy(&b[12], "INFO", 4);
    put(16, 60);
    b[20] = 3;
    b[21] = 1;
    b[59] = 32;
    put(66, 6);
    put(68, 2);
    memcpy(&b[80], "TMAP", 4);
    put(84, 160);
    std::fill_n(&b[88], 160, 255);
    b[89] = b[90] = 0;
    memcpy(&b[248], "TRKS", 4);
    put(252, 6 * 512 - 256);
    put(256, 3); put(258, 1); put(260, 8);
    b[1536] = 0xaa;
    put(264, 4); put(266, 2); put(268, 1000);
    std::fill_n(&b[2048], 1000, 36);
    const int map = 6 * 512;
    memcpy(&b[map], "FLUX", 4);
    put(map + 4, 160);
    std::fill_n(&b[map+8], 160, 255);
    b[map+8] = b[map+9] = 1;
    save();

    media_descriptor media{};
    media.media_type = MEDIA_WOZ;
    media.filename = path;
    MicrosecondClock microseconds;
    TestDrive drive(microseconds);
    CHECK(drive.mount(0, &media));
    CHECK(drive.get_write_protect() && !drive.writeback());
    CHECK(drive.track().bits.size() == 1000);
    CHECK(drive.advance(100) == 0);
    drive.set_enable(true);
    CHECK(drive.advance(4) == 0);
    drive.seek(1); // Both maps populated, same flux TRK.
    CHECK(drive.advance(1) == 1 && drive.read_pulse() == 1);
    CHECK(drive.advance(4) == 1 && drive.read_pulse() == 1);
    CHECK(drive.advance(2241) == 32);
    for (int i = 0; i < 32; ++i) drive.write_pulse(0);
    CHECK(drive.track().bits[0] == 36 && drive.position() == 18000);
    drive.seek(3); // Empty slot between flux and bitstream.
    drive.seek(2);
    CHECK(drive.position() == 4 * 128);
    drive.write_pulse(0);
    CHECK(drive.track().bits[0] == 0xaa);
    CHECK(drive.status().is_write_protected && !drive.status().is_modified);
    drive.seek(0);
    CHECK(drive.advance(2250) == 32 && drive.position() == 0);
    for (int i = 0; i < 32; ++i) CHECK(drive.read_pulse() == 1);
    CHECK(drive.advance(9) == 2);
    CHECK(drive.read_pulse() == 1 && drive.read_pulse() == 1);

    // A 63-tick read window can fall entirely between polls at 1 MHz.
    // On an NTSC IIe eight cycles span 62 or 63 ticks. PAL can span 64.
    for (auto region : {CLOCK_SET_US, CLOCK_SET_PAL}) {
        NClockII source(region);
        TestDrive timed(source);
        CHECK(timed.mount(0, &media));
        timed.set_enable(true);
        for (unsigned i = 1; i <= 100; ++i) {
            const auto before = timed.position();
            auto cells = timed.advance(8);
            while (cells--) CHECK(timed.read_pulse() == 1);
            if (region == CLOCK_SET_US) CHECK(timed.position() - before <= 63);
            CHECK(timed.position() == i * 64'000'000ULL / source.get_vid_cycles_per_second());
        }
        // One base-clock second, including the polls above and many wraps.
        CHECK(timed.advance(source.get_vid_cycles_per_second() - 800) == 32);
        CHECK(timed.position() == 8'000'000 % 36'000);
    }

    // Synthetic D5 AA AD. The AA completes at tick 513, and the second
    // bit of AD replaces it at tick 576. A flat 8 ticks/cycle skips AA
    // when the bootloader polls at cycles 64 and 72 (ticks 512 and 576).
    const uint8_t marker[] = {34, 32, 64, 64, 64, 35, 61, 65, 62, 64, 62, 61, 34, 60};
    put(268, sizeof marker);
    memcpy(&b[2048], marker, sizeof marker);
    save();
    NClockII ntsc;
    TestDrive reader(ntsc);
    CHECK(reader.mount(0, &media));
    reader.set_enable(true);
    CHECK(reader.advance(64) == 15);
    for (int i = 0; i < 15; ++i) reader.tick_no_write();
    CHECK(reader.advance(8) == 2);
    CHECK(reader.read_pulse() == 0); // final bit of AA
    CHECK(reader.read_pulse() == 1); // first bit of AD, AA still latched

    b[89] = b[90] = 255; // all flux
    put(268, 6);
    const uint8_t gaps[] = {32, 64, 96, 255, 255, 10};
    memcpy(&b[2048], gaps, sizeof gaps);
    save();
    CHECK(drive.mount(0, &media));
    CHECK(drive.track().transitions.back() == 712);
    for (int bit : {1, 0, 1, 0, 0, 1}) {
        CHECK(drive.advance(4) == 1 && drive.read_pulse() == bit);
    }
    CHECK(drive.advance(64) == 15);
    for (int i = 0; i < 15; ++i) drive.tick_no_write();
    CHECK(drive.advance(1) == 1 && drive.read_pulse() == 1);
    CHECK(drive.advance(4) == 1 && drive.read_pulse() == 1);
    Woz image;
    CHECK(image.load(path) == 0 && image.save(path) != 0);
    CHECK(image.load(path) == 0);
    b[21] = 2; b[59] = 0; // 3.5-inch fallback is 16 ticks per cell.
    save();
    CHECK(drive.mount(0, &media));
    CHECK(drive.advance(2) == 1 && drive.read_pulse() == 0);
    CHECK(drive.advance(2) == 1 && drive.read_pulse() == 1);
    b[21] = 1; b[59] = 32;
    put(268, 1025); save();
    CHECK(image.load(path) != 0);
    put(268, 6);
    b[2053] = 255; save();
    CHECK(image.load(path) != 0);
    b[2053] = 10;
    b[map] = 'X'; save();
    CHECK(image.load(path) != 0);
    put(66, 0); put(68, 0); b[88] = 0; save();
    CHECK(image.load(path) == 0 && !image.image().has_flux);
    CHECK(image.save(path) == 0 && image.load(path) == 0);
    CHECK(image.get_track_ptr(0)->bits[0] == 0xaa);
    media.write_protected = false;
    CHECK(drive.mount(0, &media) && !drive.get_write_protect());
    CHECK(drive.advance(4) == 1);
    drive.write_pulse(0);
    CHECK(drive.status().is_modified && drive.writeback());
    CHECK(image.load(path) == 0 && image.get_track_ptr(0)->bits[0] == 0x2a);

    // Real base clocks, including Border Zone's 28-tick cells. Carry
    // fractions across short polls and compare to a single long advance.
    for (auto region : {CLOCK_SET_US, CLOCK_SET_PAL}) {
        struct TestClock : NClockII {
            using NClockII::NClockII;
            using NClockII::add_c14m;
        };
        TestClock source(region);
        const auto rate = source.get_vid_cycles_per_second();
        for (unsigned timing : {16, 28, 32}) {
            b[21] = timing == 16 ? 2 : 1;
            b[59] = timing;
            save();
            TestDrive polled(source), bulk(source);
            CHECK(polled.mount(0, &media) && bulk.mount(0, &media));
            polled.set_enable(true);
            bulk.set_enable(true);
            for (unsigned cycle = 1; cycle <= rate; ++cycle) {
                auto cells = polled.advance(1);
                while (cells--) polled.tick_no_write();
                CHECK(polled.position() == cycle * 8'000'000ULL * 128 / (rate * timing));
            }
            bulk.advance(rate);
            CHECK(bulk.position() == polled.position());
            if (timing == 16) {
                // This track wraps every eight bits. A long gap must retain
                // byte phase, leave the gap untouched and latch underrun.
                IWMWriteShift writer;
                auto tick = [&](unsigned ticks) {
                    source.add_c14m(ticks);
                    writer.advance(polled, polled.fast_forward(false, 28));
                };
                CHECK(polled.mount(0, &media));
                CHECK(writer.handshake() == 0xff);
                writer.load(0x55);
                CHECK(writer.handshake() == 0x7f);
                tick(27);
                CHECK(writer.handshake() == 0x7f);
                tick(1);
                CHECK(writer.handshake() == 0xff);
                writer.load(0x11);
                writer.load(0xd5); // last pending store wins
                tick(27 * 28); // 16 data bits, then 12 empty cells
                CHECK(writer.handshake() == 0xbf);
                CHECK(polled.track().bits[0] == 0xd5);
                writer.load(0xab);
                tick(4 * 28);
                CHECK(writer.handshake() == 0x3f);
                tick(28);
                CHECK(writer.handshake() == 0xbf);
                tick(7 * 28);
                CHECK(polled.track().bits[0] == 0xab);
                writer = {};
                CHECK(writer.handshake() == 0xff);
                tick(101 * 28);
                CHECK(writer.handshake() == 0xbf);
                CHECK(polled.track().bits[0] == 0xab);
            }
            if (timing == 32) {
                // A Disk II byte must finish before the next CPU load,
                // even at a fractional starting phase. This track is 8 bits.
                CHECK(polled.mount(0, &media));
                CHECK(polled.advance(1) == 0);
                for (int i = 7; i >= 0; --i) {
                    CHECK(polled.advance(4, true) == 1);
                    polled.write_pulse((0xd5 >> i) & 1);
                }
                CHECK(polled.track().bits[0] == 0xd5);
                CHECK(polled.advance(3) == 0);
                CHECK(polled.advance(1) == 1 && polled.read_pulse() == 1);
            }
        }
    }
    b[21] = 1;
    b[59] = 32;

    // Exercise WOZ1 loading and conversion to a WOZ2 bitstream.
    b.resize(256 + WOZ1_TRACK_RECORD_SIZE);
    memcpy(b.data(), WOZ1_MAGIC, 8);
    b[20] = 1;
    put(252, WOZ1_TRACK_RECORD_SIZE);
    std::fill(b.begin() + 256, b.end(), 0);
    b[256] = 0xa5;
    put(256 + WOZ1_BITSTREAM_SIZE, 1);
    put(258 + WOZ1_BITSTREAM_SIZE, 8);
    save();
    CHECK(image.load(path) == 0 && image.image().file_version == 1);
    CHECK(image.save(path) == 0 && image.load(path) == 0);
    CHECK(image.get_track_ptr(0)->bits[0] == 0xa5);
    std::remove(path.c_str());
}
