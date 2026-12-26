#pragma once

#include "gs2.hpp"
#include <cstdint>
#include <string>

class computer_t;
enum class HostAccess;
std::string p8_change_host(const std::string &path, HostAccess mode, bool changing_folder);

// Use the wrapper in the controller’s loaded BazFast ROM.
void init_p8_host(computer_t *computer, SlotType_t slot, uint8_t *rom);
