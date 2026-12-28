/*
 *   Second Sight card that runs its own Z180 firmware, for an Apple IIgs or
 *   IIe. Sources are in ss_z180.cpp.
 */

#pragma once

#include "gs2.hpp"
struct computer_t;
// Put a Second Sight into slot. It is deleted by the machine's shutdown
// handler.
void init_secondsight_z180(computer_t *computer, SlotType_t slot);
