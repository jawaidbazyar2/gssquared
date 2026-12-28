/*
 *   The monitor on the Second Sight card's video output. The card has its own
 *   screen, even when the Apple's own display shows something different.
 *
 *   video_system_t owns the windows, places the card's picture in them
 *   (Display > Card Monitor) and presents it. CardMonitor is the monitor: it
 *   locks to the card's signal and draws it. This adapter gives it that signal
 *   and the completed frame of the Oak OTI-087X video controller.
 */

#pragma once

#include <cstdint>
#include <string>
#include "display/CardMonitor.hpp"
#include "oti087.hpp"
#include "ss_settings.hpp"

struct computer_t;
class SSCard;

// Consumes Oak pixels without owning Z180 time or changing video registers.
class SecondSightDisplay {
public:
    // Borrow computer, card and settings; register the card's picture.
    SecondSightDisplay(computer_t *computer, SSCard &card, const SSSettings &settings);
    ~SecondSightDisplay();
    // Show text on the card's monitor for a few seconds, over its picture.
    void show_notice(const std::string &text) { monitor.show_notice(text); }

private:
    computer_t *computer;
    SSCard &card;
    const SSSettings &settings;
    OTI087 &video;
    CardMonitor monitor;
    uint64_t card_picture = 0;

    // Draw the card's monitor on the output that the video system composes.
    bool render(bool force_full_frame);
};
