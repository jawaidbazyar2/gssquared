#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// SDL camera IDs last only until disconnect. Persist the name and its
// occurrence among identically named devices, keeping IDs for live selection.
struct VocInput {
    struct Source {
        uint32_t id;
        std::string key;
        std::string label;
    };

    std::vector<Source> sources;
    std::string selection;
    std::function<void(const std::string &)> select;
    std::function<std::string()> status;

    void rebuild(const std::vector<std::pair<uint32_t, std::string>> &devices) {
        sources = {{devices.empty() ? 0 : devices.front().first, "",
                    devices.empty() ? "Automatic" : "Automatic: " + devices.front().second},
                   {0, "off", "Off"}};
        std::unordered_map<std::string, int> occurrences;
        for (const auto &[id, name] : devices) {
            const int number = ++occurrences[name];
            auto suffix = number == 1 ? "" : " (" + std::to_string(number) + ")";
            sources.push_back({id, std::to_string(number) + ":" + name, name + suffix});
        }
    }

    const Source *selected() const {
        for (const auto &source : sources)
            if (source.key == selection) return &source;
        return nullptr;
    }
};
