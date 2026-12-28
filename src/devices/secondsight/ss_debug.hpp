/*
 *   The Second Sight card in the debugger: panels for the board and its three
 *   chips, and the card's memories for the Monitor's dump and watch commands.
 *   Nothing here changes the card. The caller first runs the card up to the
 *   present time (SSCard::catch_up) and owns each formatter that it gets.
 */

#pragma once

#include <functional>

class DebugFormatter;
class DebugMemory;
class SSCard;

// firmware is the name of the installed EPROM.
DebugFormatter *secondsight_debug_board(SSCard &card, const char *firmware, bool int0_pullup);
DebugFormatter *secondsight_debug_z180(SSCard &card);
DebugFormatter *secondsight_debug_oti087(SSCard &card);
DebugFormatter *secondsight_debug_bt481(SSCard &card);

// Add the 128 KiB SRAM as "ssram" and the 1 MiB of video RAM as "ssvram".
// card returns the card at the present time.
void secondsight_debug_memory(std::function<SSCard &()> card, DebugMemory &memory);
