// Exercise the NIB importer without a ROM or a captured disk.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include "util/woz_nibblizer_525.hpp"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    media_descriptor media{};
    media.filename = "woznib-test-" + std::to_string(stamp) + ".nib";
    media.media_type = MEDIA_PRENYBBLE;
    media.write_protected = true;
    Woz_Nibblizer_525 importer;
    Woz disk;
    auto load = [&]() {
        std::ofstream file(media.filename, std::ios::binary);
        // A nonzero offset models a nibblized 2MG after header parsing.
        file << std::string(media.data_offset, '\0');
        for (int t = 0; t < 35; ++t) file << std::string(6656, char(0x80 + t));
        file.close();
        CHECK(file);
        CHECK(importer.import_block_image(disk, &media) == 0);
        CHECK(disk.image().tracks.size() == 35);
    };

    load();
    for (int q = 0; q < 139; ++q) {
        const int track = (q + 1) / 4;
        const auto *data = disk.get_track_ptr(q);
        CHECK(data && data == disk.get_track_ptr(track * 4));
        CHECK(data->bits.front() == 0x80 + track);
    }
    for (int q = 139; q < 160; ++q) CHECK(!disk.get_track_ptr(q));

    // Writable and embedded sources retain only T.00 and T.25.
    for (bool embedded : {false, true}) {
        media.write_protected = embedded;
        media.data_offset = embedded ? 64 : 0;
        load();
        CHECK(disk.get_track_ptr(132) == disk.get_track_ptr(133));
        CHECK(!disk.get_track_ptr(134) && !disk.get_track_ptr(135));
        CHECK(disk.get_track_ptr(136));
    }
    CHECK(std::remove(media.filename.c_str()) == 0);
}
