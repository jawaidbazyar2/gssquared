#include "paths.hpp"

#include <filesystem>
#include <iostream>

int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    if (argc < 1) return 1;
    const auto file = fs::canonical(argv[0]);
    const auto dir = file.parent_path();
    const auto folder = dir / "";
    int failures = 0;
    auto check = [&](fs::path input, fs::path expected) {
        const auto result = Paths::adapt_open_dialog_location(input.string());
        if (result != expected.make_preferred().string()) {
            std::cerr << input << " returned " << result << ", expected " << expected << '\n';
            ++failures;
        }
    };
    check({}, {});
    check(file, file);
    check(dir, folder);
    check(folder, folder);
    check(dir / "missing image.PO", folder);
    check(dir / "missing folder" / "HD2B.PO", folder);
    check(dir.root_path(), dir.root_path());
    return failures != 0;
}
