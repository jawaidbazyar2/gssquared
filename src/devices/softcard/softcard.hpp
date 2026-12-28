/*
 *   Puts a Z-80 SoftCard (softcard_z80.hpp) in a slot of the machine.
 */

#pragma once

#include "computer.hpp"
#include "gs2.hpp"

void init_slot_softcard(computer_t *computer, SlotType_t slot);
