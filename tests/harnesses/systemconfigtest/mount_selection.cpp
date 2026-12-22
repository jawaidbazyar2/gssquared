#include "util/mount.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;

struct TestDrive : StorageDevice {
    storage_key_t icon;
    std::vector<std::string> files;
    int calls = 0;

    bool mount(storage_key_t key, std::vector<media_descriptor *> media) override {
        ++calls;
        icon = key;
        for (auto *image : media) {
            files.push_back(image->filename);
            delete image;
        }
        return true;
    }
    bool unmount(storage_key_t key) override {
        if (!(key == icon)) return false;
        files.clear();
        return true;
    }
    bool writeback(storage_key_t) override { return true; }
    drive_status_t status(storage_key_t) override { return {}; }
};

int main() {
    const auto dir = fs::temp_directory_path() /
        ("gs2-mount-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    const auto first = (dir / "hd1B.PO").string();
    const auto second = (dir / "HD2B.po").string();
    const auto map = (dir / "images.pmap").string();
    for (const auto &path : {first, second}) {
        std::ofstream(path, std::ios::binary).seekp(1024 * 1024 - 1).put(0);
    }
    std::ofstream(map) << "HD2B.po\nhd1B.PO\n";

    TestDrive drive;
    Mounts mounts;
    storage_key_t key;
    key.slot = 7;
    key.drive = 3;
    mounts.register_storage_device(key, &drive, DRIVE_TYPE_PRODOS_BLOCK);
    const bool ok =
        !mounts.mount_selection(key, {}) &&
        !mounts.mount_selection(key, {first, (dir / "missing.po").string()}) &&
        drive.calls == 0 &&
        mounts.mount_selection(key, {second, first}) &&
        drive.calls == 1 && drive.icon == key &&
        drive.files == std::vector<std::string>{first, second} &&
        mounts.unmount_media(key, DISCARD) && drive.files.empty() &&
        mounts.mount_media({key.slot, key.drive, map}) &&
        drive.calls == 2 && drive.files.size() == 2 &&
        fs::equivalent(drive.files[0], second) && fs::equivalent(drive.files[1], first);
    fs::remove_all(dir);
    if (!ok) std::cerr << "Unexpected image group after " << drive.calls << " mount calls\n";
    return !ok;
}
