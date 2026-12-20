#pragma once

#include "gs2.hpp"
#include <cstdint>
#include <string>

class computer_t;
enum class HostAccess;
std::string p8_change_host(const std::string &path, HostAccess mode, bool changing_folder);

// Install the optional ProDOS adapter over the supplied BazFast ROM.
void init_p8_host(computer_t *computer, SlotType_t slot, const uint8_t *rom);
