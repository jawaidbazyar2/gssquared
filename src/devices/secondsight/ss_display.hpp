/*
 *   Gives Second Sight's video signal and completed frame to its monitor. Both
 *   come from the card's Oak OTI-087X video controller. CardMonitor locks to
 *   the signal and draws the picture. video_system_t shows it in the main
 *   window or in a window of its own (Display > Card Monitor).
 */

#pragma once

#include <cstdint>
#include <string>
#include "display/CardMonitor.hpp"
#include "oti087.hpp"
#include "ss_settings.hpp"

struct computer_t;
class SSCard;

class SecondSightDisplay {
public:
    SecondSightDisplay(computer_t *computer, SSCard &card, const SSSettings &settings);
    ~SecondSightDisplay();
    // Show text over the picture on the card's monitor for a few seconds.
    void show_notice(const std::string &text) { monitor.show_notice(text); }

private:
    computer_t *computer;
    SSCard &card;
    const SSSettings &settings;
    OTI087 &video;
    CardMonitor monitor;
    uint64_t card_picture = 0;

    // Picture handler for video_system_t: draws the monitor in the window that
    // the video system composes at the time of the call.
    bool render(bool force_full_frame);
};
