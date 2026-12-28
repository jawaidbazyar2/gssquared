/*
 *   Second Sight in the debugger: panels for the board, Z180, Oak OTI-087X and
 *   Bt481, and the card's memories for the Monitor's dump and watch commands.
 *   Nothing here changes the state of the card. Before it asks for a panel, the
 *   caller runs the card up to the current time (SSCard::catch_up). It deletes
 *   the DebugFormatter after use.
 */

#pragma once

#include <functional>

class DebugFormatter;
class DebugMemory;
class SSCard;

// firmware: name of the firmware in the EPROM.
DebugFormatter *secondsight_debug_board(SSCard &card, const char *firmware, bool int0_pullup);
DebugFormatter *secondsight_debug_z180(SSCard &card);
DebugFormatter *secondsight_debug_oti087(SSCard &card);
DebugFormatter *secondsight_debug_bt481(SSCard &card);

// Add the card's memories by name: "ssram", 128 KiB of SRAM; "ssvram", 1 MiB of
// video RAM; "z180", the 64 KiB that a Z180 program sees. Each read calls card,
// which must run the card up to the current time and return it.
void secondsight_debug_memory(std::function<SSCard &()> card, DebugMemory &memory);
