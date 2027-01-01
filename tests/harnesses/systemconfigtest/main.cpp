/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   Load and dump .gs2 system config files; run fixture self-tests with --self-test.
 */

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "paths.hpp"
#include "util/ConfigDraft.hpp"
#include "util/SystemConfig.hpp"
#include "util/ConfigDraft.hpp"

uint64_t debug_level = 0;

static void print_usage(const char* prog) {
    std::cerr << "Usage: " << prog << " [--self-test] [-q] <file.gs2|*Settings.txt>\n";
    std::cerr << "  --self-test  Run built-in fixture tests\n";
    std::cerr << "  -q           Load only; exit 0 on success\n";
}

static std::filesystem::path fixture_dir() {
    static const std::filesystem::path dir =
        std::filesystem::path(__FILE__).parent_path() / "fixtures";
    return dir;
}

static std::string read_config_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static bool load_and_check(const std::filesystem::path& path, bool quiet) {
    SystemConfig config;
    std::string error;
    if (!config.load(path.string(), error)) {
        std::cerr << "FAIL load " << path << ": " << error << "\n";
        return false;
    }
    if (!quiet) {
        config.dump(std::cout);
    }
    return true;
}

#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "FAIL: " << msg << "\n"; \
            return false; \
        } \
    } while (0)

static bool test_shipped_resources() {
    for (const char *stub : {"img/atlas.png", "fonts/OpenSans-Regular.ttf", "roms/apple2e_enh/char.rom"}) {
        const auto path = Paths::resource(stub);
        std::string legacy;
        Paths::calc_base(legacy, stub);
        CHECK(path == legacy, "resource lookup differs for " << stub);
        const auto file = std::filesystem::u8path(path);
        CHECK(file.is_absolute() && std::ifstream(file, std::ios::binary).good(),
              "cannot open " << stub << " at " << path);
    }
    return true;
}

static bool test_minimal() {
    const auto path = fixture_dir() / "MinimalIIe.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "MinimalIIe load: " << error);
    CHECK(config.gs2_version() == 1, "gs2_version");
    CHECK(std::string(config.config().name) == "Blank IIe", "name");
    CHECK(config.config().platform_id == PLATFORM_APPLE_IIE_ENHANCED, "platform");
    CHECK(config.config().clock_set == CLOCK_SET_US, "default clock");
    CHECK(config.config().scanner_type == Scanner_AppleIIe, "derived scanner");
    CHECK(config.config().slot_devices[6] == DEVICE_ID_DISK_II, "disk_ii slot 6");
    CHECK(config.config().clock_mode == INVALID_CLOCK_MODE, "speed omitted");
    CHECK(config.config().display_monitor == DISPLAY_MONITOR_UNSET, "display omitted");
    CHECK(config.mounts().empty(), "no storage");
    return true;
}

static bool test_speed_display() {
    const auto path = fixture_dir() / "SpeedDisplay.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "SpeedDisplay load: " << error);
    CHECK(config.config().clock_mode == CLOCK_7_159MHZ, "speed 7.159mhz");
    CHECK(config.config().display_monitor == DISPLAY_MONITOR_RGB, "display rgb");

    const auto tmp = std::filesystem::temp_directory_path() / "gssquared_speed_display_roundtrip.gs2";
    CHECK(config.save(tmp.string(), error), "save: " << error);

    const std::string contents = read_config_file(tmp);
    CHECK(contents.find("speed = \"7.159mhz\"") != std::string::npos, "wrote speed");
    CHECK(contents.find("display = \"rgb\"") != std::string::npos, "wrote display");

    SystemConfig reloaded;
    CHECK(reloaded.load(tmp.string(), error), "reload: " << error);
    CHECK(reloaded.config().clock_mode == CLOCK_7_159MHZ, "speed roundtrip");
    CHECK(reloaded.config().display_monitor == DISPLAY_MONITOR_RGB, "display roundtrip");
    std::filesystem::remove(tmp);
    return true;
}

static bool test_save_omits_unset_speed_display() {
    const auto path = fixture_dir() / "MinimalIIe.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "MinimalIIe load: " << error);

    const auto tmp = std::filesystem::temp_directory_path() / "gssquared_omit_speed_display.gs2";
    CHECK(config.save(tmp.string(), error), "save: " << error);
    const std::string contents = read_config_file(tmp);
    CHECK(contents.find("speed") == std::string::npos, "did not invent speed");
    CHECK(contents.find("display") == std::string::npos, "did not invent display");
    std::filesystem::remove(tmp);
    return true;
}

static bool test_save_roundtrip() {
    const auto path = fixture_dir() / "Apple2Plus.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "load for save: " << error);

    const auto tmp = std::filesystem::temp_directory_path() / "gssquared_save_roundtrip.gs2";
    CHECK(config.save(tmp.string(), error), "save: " << error);

    SystemConfig reloaded;
    CHECK(reloaded.load(tmp.string(), error), "reload: " << error);
    CHECK(std::string(reloaded.config().name) == std::string(config.config().name), "name roundtrip");
    CHECK(reloaded.config().platform_id == config.config().platform_id, "platform roundtrip");
    CHECK(reloaded.config().slot_devices[0] == config.config().slot_devices[0], "slot0 roundtrip");
    CHECK(reloaded.config().slot_devices[5] == config.config().slot_devices[5], "slot5 roundtrip");
    CHECK(reloaded.config().slot_devices[6] == config.config().slot_devices[6], "slot6 roundtrip");
    CHECK(reloaded.mounts().size() == config.mounts().size(), "mount count roundtrip");
    std::filesystem::remove(tmp);
    return true;
}

static bool test_save_relative_paths() {
    namespace fs = std::filesystem;
    const auto tmp = fs::temp_directory_path() / "gssquared_relpath_test";
    const auto other = fs::temp_directory_path() / "gssquared_relpath_other";
    fs::create_directories(tmp / "disks");
    fs::create_directories(other);
    const auto gs2 = tmp / "Machine.gs2";
    const auto image = tmp / "disks" / "game.woz";
    const auto sibling = other / "vol.po";
    {
        std::ofstream(image.string()) << "x";
        std::ofstream(sibling.string()) << "y";
    }

    SystemConfig_t sc{};
    sc.platform_id = PLATFORM_APPLE_IIE_ENHANCED;
    sc.clock_set = CLOCK_SET_US;
    sc.scanner_type = Scanner_AppleIIe;
    sc.name = "Rel";

    disk_mount_t mount;
    mount.slot = 6;
    mount.drive = 0;
    mount.filename = image.string();

    SystemConfig config;
    config.set_from_parts(sc, {mount}, {});
    std::string error;
    CHECK(config.save(gs2.string(), error), "save same-dir relative: " << error);

    const std::string contents = read_config_file(gs2);
    CHECK(contents.find("image = \"disks/game.woz\"") != std::string::npos,
          "saved relative image, got:\n" << contents);

    SystemConfig reloaded;
    CHECK(reloaded.load(gs2.string(), error), "reload: " << error);
    CHECK(reloaded.mounts().size() == 1, "one mount");
    CHECK(fs::path(reloaded.mounts()[0].filename).filename() == "game.woz",
          "resolved image name");

    mount.filename = sibling.string();
    config.set_from_parts(sc, {mount}, {});
    CHECK(config.save(gs2.string(), error), "save parent-relative: " << error);
    const std::string contents2 = read_config_file(gs2);
    CHECK(contents2.find("image = \"../gssquared_relpath_other/vol.po\"") != std::string::npos,
          "saved ../ relative image, got:\n" << contents2);

    fs::remove_all(tmp);
    fs::remove_all(other);
    return true;
}

static bool test_bram_roundtrip() {
    namespace fs = std::filesystem;
    const auto tmp = fs::temp_directory_path() / "gssquared_bram_roundtrip.gs2";

    uint8_t bram[256];
    for (int i = 0; i < 256; ++i) {
        bram[i] = static_cast<uint8_t>(255 - i);
    }

    SystemConfig_t sc{};
    sc.platform_id = PLATFORM_APPLE_IIGS;
    sc.clock_set = CLOCK_SET_US;
    sc.scanner_type = Scanner_AppleIIgs;
    sc.name = "BRAM Machine";
    sc.slot_devices[3] = DEVICE_ID_SECOND_SIGHT;
    sc.slot_devices[7] = DEVICE_ID_PD_BLOCK3;

    SystemConfig config;
    config.set_from_parts(sc, {}, {});
    config.set_bram(bram, 256);
    std::string error;
    CHECK(config.save(tmp.string(), error), "save bram: " << error);

    const std::string contents = read_config_file(tmp);
    const auto bram_at = contents.find("bram = \"");
    const auto cards_at = contents.find("[[cards]]");
    CHECK(bram_at != std::string::npos, "wrote bram field");
    CHECK(cards_at != std::string::npos, "wrote cards");
    CHECK(bram_at < cards_at, "bram must be a root key before [[cards]]");

    SystemConfig reloaded;
    CHECK(reloaded.load(tmp.string(), error), "reload bram: " << error);
    CHECK(reloaded.has_bram(), "reloaded has bram");
    CHECK(reloaded.bram_data() != nullptr, "bram pointer");
    CHECK(reloaded.bram_data()[0] == 255, "bram[0]");
    CHECK(reloaded.bram_data()[255] == 0, "bram[255]");

    fs::remove(tmp);
    return true;
}

// Two models of one card don't fit in one machine.
static bool test_card_models() {
    SystemConfig_t sc{};
    sc.platform_id = PLATFORM_APPLE_IIGS;
    sc.slot_devices[3] = DEVICE_ID_SECOND_SIGHT;
    std::string error;
    CHECK(validate_slot_devices(sc, error), "one model: " << error);
    for (const auto& choice : cards_allowed_for_slot(sc.platform_id, 4, sc.slot_devices)) {
        CHECK(choice.id != DEVICE_ID_SECOND_SIGHT_Z180, "the other model is not offered");
    }
    sc.slot_devices[4] = DEVICE_ID_SECOND_SIGHT_Z180;
    CHECK(!validate_slot_devices(sc, error), "two models are refused");
    CHECK(error == "Cards second_sight and second_sight_z180 are models of one card; choose one", error);
    sc.slot_devices[3] = DEVICE_ID_SECOND_SIGHT_Z180;
    CHECK(!validate_slot_devices(sc, error), "two cards of one model are refused");
    CHECK(error == "Multiple instances of card second_sight_z180 are not allowed", error);
    return true;
}

// A card's properties stay in its [[cards]] entry.
static bool test_card_properties() {
    namespace fs = std::filesystem;
    const auto tmp = fs::temp_directory_path() / "gssquared_card_properties.gs2";
    const std::string entry = "gs2_version = 1\nname = \"Card Machine\"\nplatform = \"apple2gs\"\n\n[[cards]]\nslot = 3\ncard = \"second_sight_z180\"\n";
    const std::string eeprom(256, '7');
    std::string error;

    std::ofstream(tmp) << entry << "firmware = \"1.5\"\nmonitor = \"vga_lcd\"\n";
    SystemConfig config;
    CHECK(config.load(tmp.string(), error), "load card properties: " << error);
    CHECK(config.warnings().empty(), "known properties give no warning");
    config.set_card_property(3, "lattice_chip", "v2.0");
    config.set_card_property(3, "eeprom", eeprom);
    CHECK(config.save(tmp.string(), error), "save card properties: " << error);
    SystemConfig reloaded;
    CHECK(reloaded.load(tmp.string(), error), "reload card properties: " << error);
    const std::map<std::string, std::string> expected = {
        {"eeprom", eeprom}, {"firmware", "1.5"}, {"lattice_chip", "v2.0"}, {"monitor", "vga_lcd"}};
    CHECK(reloaded.config().card_properties[3] == expected, "properties after save, got:\n" << read_config_file(tmp));

    ConfigDraft draft;
    draft.load_from(reloaded);
    CHECK(draft.config().card_properties[3] == expected, "the editor keeps the properties");
    draft.set_slot_device(3, DEVICE_ID_SECOND_SIGHT_Z180);
    CHECK(draft.config().card_properties[3].empty(), "a new card has no saved properties");

    std::ofstream(tmp) << entry << "firmware = \"1.6\"\n";
    SystemConfig wrong;
    CHECK(!wrong.load(tmp.string(), error), "a wrong value is refused");
    CHECK(error == "Invalid firmware on card second_sight_z180", error);

    fs::remove(tmp);
    return true;
}

static bool test_apple2plus() {
    const auto path = fixture_dir() / "Apple2Plus.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "Apple2Plus load: " << error);
    CHECK(config.config().platform_id == PLATFORM_APPLE_II_PLUS, "platform");
    CHECK(config.config().slot_devices[0] == DEVICE_ID_LANGUAGE_CARD, "lang card");
    CHECK(config.config().slot_devices[5] == DEVICE_ID_PD_BLOCK3, "bazfast3");
    CHECK(config.mounts().size() == 3, "three storage rows");
    CHECK(config.mounts()[0].drive == 0, "drive 1-based to 0-based");
    CHECK(config.mounts()[0].filename.find("ProDOS_32MB.po") != std::string::npos,
          "relative image path resolved");
    return true;
}

static bool test_platforms() {
    struct case_t {
        const char* file;
        PlatformId_t platform;
    };
    static const case_t cases[] = {
        {"platform_apple2.gs2", PLATFORM_APPLE_II},
        {"platform_apple2plus.gs2", PLATFORM_APPLE_II_PLUS},
        {"platform_apple2e.gs2", PLATFORM_APPLE_IIE},
        {"platform_apple2e_enhanced.gs2", PLATFORM_APPLE_IIE_ENHANCED},
        {"platform_apple2e_65816.gs2", PLATFORM_APPLE_IIE_65816},
        {"platform_apple2gs.gs2", PLATFORM_APPLE_IIGS},
    };
    for (const auto& c : cases) {
        SystemConfig config;
        std::string error;
        const auto path = fixture_dir() / c.file;
        CHECK(config.load(path.string(), error), c.file << ": " << error);
        CHECK(config.config().platform_id == c.platform, c.file << " platform id");
    }
    return true;
}

static bool test_clock_scanner() {
    const auto path = fixture_dir() / "IIe_PAL.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "IIe_PAL load: " << error);
    CHECK(config.config().clock_set == CLOCK_SET_PAL, "pal clock");
    CHECK(config.config().scanner_type == Scanner_AppleIIePAL, "pal scanner");
    return true;
}

static bool test_aliases() {
    const auto path = fixture_dir() / "aliases.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "aliases load: " << error);
    CHECK(config.config().slot_devices[5] == DEVICE_ID_PD_BLOCK3, "smartport alias");
    SystemConfig disabled_config;
    error.clear();
    CHECK(!disabled_config.load((fixture_dir() / "aliases_disabled.gs2").string(), error),
          "disabled pdblock2 alias must be rejected");
    CHECK(error.find("prodos_block2") != std::string::npos &&
          error.find("not allowed") != std::string::npos, "pdblock2 alias policy: " << error);
    return true;
}

static bool test_phasor_card_identity() {
    const auto path = fixture_dir() / "Phasor.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "Phasor load: " << error);
    CHECK(config.config().slot_devices[4] == DEVICE_ID_PHASOR,
          "phasor maps to the Phasor device id");
    const PhasorConfig& defaults = config.config().phasor[4];
    CHECK(defaults.ssi_volume_db == 0 && defaults.ssi_pan[0] == 0 && defaults.ssi_pan[1] == 15,
          "existing Phasor configurations retain firmware speech defaults");

    CHECK(!defaults.soft_limiter && defaults.warmth == 0, "neutral Phasor defaults");
    for (int i = 0; i < 12; ++i)
        CHECK(defaults.ay_pan[i] == (i / 3 % 2 ? 0 : 15), "Phasor pan follows VIA address");
    const auto choices = cards_allowed_for_slot(PLATFORM_APPLE_IIE_ENHANCED, 4);
    int matching_choices = 0;
    for (const auto& choice : choices) {
        if (choice.id != DEVICE_ID_PHASOR) continue;
        ++matching_choices;
        CHECK(std::string(choice.toml_name) == "phasor", "picker canonical token");
        CHECK(std::string(choice.display_name) == "Phasor", "picker display name");
    }
    CHECK(matching_choices == 1, "picker has exactly one Phasor choice");

    const auto tmp = std::filesystem::temp_directory_path() / "gs2_phasor_roundtrip.gs2";
    CHECK(config.save(tmp.string(), error), "save Phasor: " << error);
    const std::string text = read_config_file(tmp);
    CHECK(text.find("card = \"phasor\"") != std::string::npos,
          "save uses canonical phasor token");
    CHECK(text.find("card = \"mockingboard\"") == std::string::npos,
          "save does not emit Mockingboard token");

    SystemConfig reloaded;
    CHECK(reloaded.load(tmp.string(), error), "reload Phasor: " << error);
    CHECK(reloaded.config().slot_devices[4] == DEVICE_ID_PHASOR,
          "phasor roundtrip device id");
    const std::string custom = read_config_file(path) +
        "\n[[cards]]\nslot = 5\ncard = \"phasor\"\n"
        "ssi_volume_db = -5\nssi_pan = [15, 8]\n"
        "ay_pan = [0,1,2,3,4,5,6,7,8,9,10,15]\n"
        "warmth = 8\nsoft_limiter = true\nbass = 8\nmid = -8\ntreble = 2\nvolume = -4\n";
    std::ofstream(tmp) << custom;
    CHECK(config.load(tmp.string(), error), "load independent Phasor mixers: " << error);
    CHECK(config.warnings().empty(), "all mixer properties recognized");
    ConfigDraft draft;
    draft.load_from(config);
    SystemConfig edited;
    edited.set_from_parts(draft.config(), draft.mounts(), draft.connections());
    CHECK(edited.save(tmp.string(), error) && reloaded.load(tmp.string(), error),
          "editor save and reload: " << error);
    const PhasorConfig& mixer = reloaded.config().phasor[5];
    CHECK(reloaded.config().phasor[4].ssi_volume_db == 0 && mixer.ssi_volume_db == -5 &&
          mixer.ssi_pan[0] == 15 && mixer.ssi_pan[1] == 8, "independent speech gain/pans");
    for (int i = 0; i < 12; ++i)
        CHECK(mixer.ay_pan[i] == (i == 11 ? 15 : i), "AY pan order");
    CHECK(mixer.warmth == 8 && mixer.soft_limiter && !reloaded.config().phasor[4].soft_limiter &&
          reloaded.config().phasor[4].warmth == 0, "optional processing is per slot");
    CHECK(mixer.bass == 8 && mixer.mid == -8 && mixer.treble == 2 && mixer.volume == -4,
          "card tone settings survive editor save");
    draft.set_slot_device(5, DEVICE_ID_MOCKINGBOARD);
    draft.set_slot_device(5, DEVICE_ID_PHASOR);
    CHECK(draft.config().phasor[5].ssi_pan == defaults.ssi_pan,
          "replacing a card restores its defaults");

    for (const auto* field : {"ssi_pan = [0]", "ssi_pan = [0, 16]", "ay_pan = [0, 1]",
                              "warmth = -1", "warmth = 9", "soft_limiter = 1",
                              "ssi_volume_db = -6", "volume = 9", "bass = 1.5"}) {
        std::ofstream(tmp) << read_config_file(path) << '\n' << field << '\n';
        CHECK(!config.load(tmp.string(), error), "invalid mixer field accepted: " << field);
    }
    std::filesystem::remove(tmp);
    return true;
}

static bool test_dual_mockingboard() {
    const auto path = fixture_dir() / "DualMock.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "DualMock load: " << error);
    CHECK(config.config().slot_devices[4] == DEVICE_ID_MOCKINGBOARD, "mb slot 4");
    CHECK(config.config().slot_devices[7] == DEVICE_ID_MOCKINGBOARD, "mb slot 7");
    return true;
}

static bool test_storage_multivolume() {
    const auto path = fixture_dir() / "BazFastVolumes.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "BazFastVolumes load: " << error);
    CHECK(config.mounts().size() == 3, "three volumes");
    CHECK(config.mounts()[1].drive == 1, "drive 2 -> index 1");
    return true;
}

static bool test_parallel_output() {
    const auto path = fixture_dir() / "ParallelOutput.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "ParallelOutput load: " << error);
    CHECK(config.card_extras().size() == 1, "one card extra");
    CHECK(config.card_extras()[0].parallel_output == "printouts/session.txt", "parallel path");
    return true;
}

static bool test_clipboard_connection() {
    const auto path = fixture_dir() / "ClipboardConn.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "ClipboardConn load: " << error);
    CHECK(config.connections().size() == 1, "one connection");
    CHECK(config.connections()[0].slot.has_value(), "has slot");
    CHECK(*config.connections()[0].slot == 1, "slot 1");
    CHECK(config.connections()[0].device == "clipboard", "device clipboard");
    return true;
}

static bool test_connections() {
    const auto path = fixture_dir() / "MyGS.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "MyGS load: " << error);
    CHECK(config.connections().size() == 2, "two connections");
    // Legacy port a/b normalize to firmware slots 1/2.
    CHECK(config.connections()[0].slot.has_value(), "SCC A has slot");
    CHECK(*config.connections()[0].slot == 1, "SCC A → slot 1");
    CHECK(config.connections()[0].port == "a", "port a");
    CHECK(config.connections()[0].device == "file", "device file");
    CHECK(config.connections()[1].slot.has_value(), "SCC B has slot");
    CHECK(*config.connections()[1].slot == 2, "SCC B → slot 2");
    CHECK(config.connections()[1].device == "modem", "device modem");
    return true;
}

static bool test_connections_save_roundtrip() {
    const auto path = fixture_dir() / "MyGS.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "MyGS load: " << error);

    const auto tmp = std::filesystem::temp_directory_path() / "gs2_conn_roundtrip.gs2";
    CHECK(config.save(tmp.string(), error), "save: " << error);

    SystemConfig reloaded;
    CHECK(reloaded.load(tmp.string(), error), "reload: " << error);
    CHECK(reloaded.connections().size() == 2, "roundtrip two connections");
    CHECK(reloaded.connections()[0].slot.has_value() && *reloaded.connections()[0].slot == 1,
          "roundtrip slot 1");
    CHECK(reloaded.connections()[1].slot.has_value() && *reloaded.connections()[1].slot == 2,
          "roundtrip slot 2");
    std::filesystem::remove(tmp);
    return true;
}

static bool test_load_fails(const char* file, const char* expect_substr) {
    SystemConfig config;
    std::string error;
    const auto path = fixture_dir() / file;
    if (config.load(path.string(), error)) {
        std::cerr << "FAIL: expected load failure for " << file << "\n";
        return false;
    }
    if (std::string(error).find(expect_substr) == std::string::npos) {
        std::cerr << "FAIL: " << file << " error expected to contain '" << expect_substr
                  << "', got: " << error << "\n";
        return false;
    }
    return true;
}

static bool test_errors() {
    CHECK(test_load_fails("bad_version.gs2", "gs2_version"), "bad version");
    CHECK(test_load_fails("dup_slot.gs2", "Duplicate"), "duplicate slot");
    CHECK(test_load_fails("videx_on_gs.gs2", "not allowed"), "videx on gs");
    CHECK(test_load_fails("voc_on_iie.gs2", "not allowed"), "voc on iie");
    CHECK(test_load_fails("voc_wrong_slot.gs2", "not allowed"), "voc wrong slot");
    CHECK(test_load_fails("pal_on_gs.gs2", "pal"), "pal on gs");
    CHECK(test_load_fails("dup_storage.gs2", "Duplicate storage"), "dup storage");
    CHECK(test_load_fails("bad_settings_name.txt", "Not a .gs2 or Settings.txt"), "bad settings name");
    CHECK(test_load_fails("bad_speed.gs2", "speed"), "bad speed");
    CHECK(test_load_fails("bad_display.gs2", "display"), "bad display");
    return true;
}

static bool test_voc() {
    const auto path = fixture_dir() / "voc_on_gs.gs2";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "voc_on_gs load: " << error);
    CHECK(config.config().platform_id == PLATFORM_APPLE_IIGS, "voc platform");
    CHECK(config.config().slot_devices[3] == DEVICE_ID_VOC, "voc slot 3");
    return true;
}

static bool test_settings_choplifter() {
    const auto path = fixture_dir() / "Choplifter Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "Choplifter load: " << error);
    CHECK(config.is_settings_source(), "settings source flag");
    CHECK(config.gs2_version() == 0, "no gs2_version");
    CHECK(std::string(config.config().name) == "Choplifter", "profile.name");
    CHECK(config.config().platform_id == PLATFORM_APPLE_IIGS, "machine A2GS");
    CHECK(config.config().slot_devices[7] == DEVICE_ID_PD_BLOCK3, "bazfast3 slot 7");
    CHECK(config.mounts().size() == 3, "three disk mounts");
    bool found_zaxxon = false;
    for (const auto& mount : config.mounts()) {
        if (mount.filename.find("zaxxon.dsk") != std::string::npos) {
            found_zaxxon = true;
            CHECK(mount.slot == 7, "smartport on slot 7");
        }
    }
    CHECK(found_zaxxon, "smartport path");
    CHECK(config.config().clock_mode == CLOCK_2_8MHZ, "machine.speed 2800000");
    CHECK(config.config().display_monitor == DISPLAY_MONITOR_GREEN, "video.mode MONO");
    return true;
}

static bool test_settings_global() {
    const auto path = fixture_dir() / "Global Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "Global load: " << error);
    CHECK(config.config().platform_id == PLATFORM_APPLE_II_PLUS, "machine APPLE2PLUS");
    CHECK(std::string(config.config().name) == "Global Defaults", "profile.name");
    CHECK(config.config().slot_devices[7] == DEVICE_ID_PD_BLOCK3, "default bazfast3 slot 7");
    return true;
}

static bool test_settings_no_machine_default() {
    const auto path = fixture_dir() / "NoMachine Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "NoMachine load: " << error);
    CHECK(config.config().platform_id == PLATFORM_APPLE_IIE_ENHANCED, "default APPLE2E_ENHANCED");
    bool saw_default_warning = false;
    for (const auto& warning : config.warnings()) {
        if (warning.find("APPLE2E_ENHANCED") != std::string::npos) {
            saw_default_warning = true;
        }
    }
    CHECK(saw_default_warning, "default machine warning");
    return true;
}

static bool test_settings_slot7_not_overridden() {
    const auto path = fixture_dir() / "Slot7Occupied Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "Slot7Occupied load: " << error);
    CHECK(config.config().slot_devices[7] == DEVICE_ID_MOCKINGBOARD, "slot7 keeps specified card");
    bool saw_default_warning = false;
    for (const auto& warning : config.warnings()) {
        if (warning.find("Default smartport") != std::string::npos) {
            saw_default_warning = true;
        }
    }
    CHECK(!saw_default_warning, "no default bazfast when slot7 specified");
    return true;
}

static bool test_settings_machine_multi() {
    const auto path = fixture_dir() / "MultiMachine Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "MultiMachine load: " << error);
    CHECK(config.config().platform_id == PLATFORM_APPLE_II_PLUS, "first supported machine");
    bool warned_apple2c = false;
    for (const auto& warning : config.warnings()) {
        if (warning.find("APPLE2C") != std::string::npos) {
            warned_apple2c = true;
        }
    }
    CHECK(warned_apple2c, "warn about APPLE2C");
    return true;
}

static bool test_settings_machine_unsupported() {
    const auto path = fixture_dir() / "UnsupportedMachine Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(!config.load(path.string(), error), "unsupported machine should fail");
    CHECK(error.find("supported") != std::string::npos, "supported machine error");
    return true;
}

static bool test_settings_filename_gate() {
    SystemConfig config;
    std::string error;
    const auto path = fixture_dir() / "bad_settings_name.txt";
    CHECK(!config.load(path.string(), error), "wrong filename should fail");
    CHECK(error.find("Not a .gs2 or Settings.txt") != std::string::npos, "filename gate error");
    return true;
}

static bool test_detect_config_kind() {
    using Kind = ConfigFileKind;
    CHECK(detect_config_file_kind("Apple2Plus.gs2") == Kind::Gs2, "detect .gs2");
    CHECK(detect_config_file_kind("Choplifter Settings.txt") == Kind::Settings, "detect Settings.txt");
    CHECK(detect_config_file_kind("choplifter settings.TXT") == Kind::Settings, "detect settings icase");
    CHECK(detect_config_file_kind("Profiles.txt") == Kind::Profiles, "detect Profiles.txt");
    CHECK(detect_config_file_kind("bad.txt") == Kind::Unknown, "detect unknown");
    CHECK(detect_config_file_kind("Demo.gs2pack") == Kind::Pack, "detect .gs2pack");
    CHECK(detect_config_file_kind("Demo.GS2PACK") == Kind::Pack, "detect .gs2pack icase");
    return true;
}

static bool test_settings_duplicate_key() {
    const auto path = fixture_dir() / "DuplicateMachine Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "DuplicateMachine load: " << error);
    CHECK(config.config().platform_id == PLATFORM_APPLE_IIGS, "last machine wins");
    return true;
}

static bool test_settings_unknown_keys_warn() {
    const auto path = fixture_dir() / "Foo Settings.txt";
    SystemConfig config;
    std::string error;
    CHECK(config.load(path.string(), error), "Foo Settings load: " << error);
    CHECK(config.config().slot_devices[6] == DEVICE_ID_DISK_II, "slot6 disk_ii");
    bool saw_unknown = false;
    for (const auto& warning : config.warnings()) {
        if (warning.find("Unknown settings key") != std::string::npos) {
            saw_unknown = true;
        }
    }
    CHECK(saw_unknown, "unknown key warning");
    return true;
}

static bool run_self_tests() {
    struct test_fn {
        const char* name;
        bool (*fn)();
    };
    static const test_fn tests[] = {
        {"shipped_resources", test_shipped_resources},
        {"minimal", test_minimal},
        {"card_models", test_card_models},
        {"card_properties", test_card_properties},
        {"apple2plus", test_apple2plus},
        {"platforms", test_platforms},
        {"clock_scanner", test_clock_scanner},
        {"speed_display", test_speed_display},
        {"save_omits_unset_speed_display", test_save_omits_unset_speed_display},
        {"aliases", test_aliases},
        {"phasor_card_identity", test_phasor_card_identity},
        {"dual_mockingboard", test_dual_mockingboard},
        {"storage_multivolume", test_storage_multivolume},
        {"parallel_output", test_parallel_output},
        {"clipboard_connection", test_clipboard_connection},
        {"connections", test_connections},
        {"connections_save_roundtrip", test_connections_save_roundtrip},
        {"errors", test_errors},
        {"voc", test_voc},
        {"settings_choplifter", test_settings_choplifter},
        {"settings_global", test_settings_global},
        {"settings_no_machine_default", test_settings_no_machine_default},
        {"settings_slot7_not_overridden", test_settings_slot7_not_overridden},
        {"settings_machine_multi", test_settings_machine_multi},
        {"settings_machine_unsupported", test_settings_machine_unsupported},
        {"settings_filename_gate", test_settings_filename_gate},
        {"detect_config_kind", test_detect_config_kind},
        {"settings_duplicate_key", test_settings_duplicate_key},
        {"settings_unknown_keys_warn", test_settings_unknown_keys_warn},
        {"save_roundtrip", test_save_roundtrip},
        {"save_relative_paths", test_save_relative_paths},
        {"bram_roundtrip", test_bram_roundtrip},
    };

    int passed = 0;
    for (const auto& test : tests) {
        std::cout << "Running " << test.name << "...\n";
        if (test.fn()) {
            std::cout << "  PASS\n";
            passed++;
        } else {
            std::cout << "  FAIL\n";
        }
    }
    std::cout << passed << "/" << (int)(sizeof(tests) / sizeof(tests[0])) << " tests passed\n";
    return passed == (int)(sizeof(tests) / sizeof(tests[0]));
}

int main(int argc, char* argv[]) {
    Paths::initialize();

    if (argc >= 2 && std::string(argv[1]) == "--self-test") {
        return run_self_tests() ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    bool quiet = false;
    int argi = 1;
    if (argc >= 2 && std::string(argv[1]) == "-q") {
        quiet = true;
        argi = 2;
    }

    if (argi >= argc) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const std::string path = argv[argi];
    SystemConfig config;
    std::string error;
    if (!config.load(path, error)) {
        std::cerr << error << "\n";
        return EXIT_FAILURE;
    }

    if (!quiet) {
        config.dump(std::cout);
    }
    return EXIT_SUCCESS;
}
