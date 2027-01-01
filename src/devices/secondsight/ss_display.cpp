#include "ss_display.hpp"
#include "ss_card.hpp"
#include "ss_signal.hpp"
#include "computer.hpp"
#include "videosystem.hpp"

SecondSightDisplay::SecondSightDisplay(computer_t *computer, SSCard &card, const SSSettings &settings)
    : computer(computer), card(card), settings(settings), video(card.video()),
      monitor(computer->video_system, "Second Sight") {
    card_picture = computer->video_system->register_card_picture(1, "Second Sight",
        [this](bool force_full_frame) { return render(force_full_frame); }, {}, {}, true);
}

SecondSightDisplay::~SecondSightDisplay() {
    computer->video_system->unregister_card_picture(card_picture);
}

// Always return true. After false, the video system draws the Apple's display
// in this window, but a monitor that gets no picture from the card must stay
// black.
bool SecondSightDisplay::render(bool force_full_frame) {
    card.catch_up(computer->clock->get_c14m());
    CardMonitor::Frame frame;
    frame.number = video.frame_number();
    // If a picture is larger than the monitor can draw, frame.pixels stays null
    // and the monitor is black.
    const auto &timing = video.display_timing();
    if (timing.width >= 1 && timing.height >= 1 && timing.width <= CardMonitor::MAX_DIMENSION &&
        timing.height <= CardMonitor::MAX_DIMENSION) {
        const auto &crtc = video.crtc_state();
        frame.signal = ss_signal::read(video);
        frame.programmed = crtc.horz_total && crtc.horz_disp_end && crtc.vert_disp_end;
        frame.field_phase = timing.interlaced ? video.odd_field_sync_phase() : 0;
        frame.odd_field = timing.interlaced && video.vpos() >= timing.total_height / 2;
        const auto picture = video.completed_frame();
        frame.pixels = picture.pixels;
        frame.top = picture.top;
        frame.bottom = picture.bottom;
        // Registers can already have the color of the next picture.
        frame.signal.border = picture.border;
        frame.border_changes = picture.border_changes;
    }
    CardMonitor::Type type = CardMonitor::APPLECOLOR_RGB;
    if (video.vga_monitor()) {
        const bool lcd = settings.monitor == CardMonitor::VGA_LCD && CardMonitor::offered(CardMonitor::VGA_LCD);
        type = lcd ? CardMonitor::VGA_LCD : CardMonitor::VGA_CRT;
    }
    if (monitor.draw(type, frame)) video.frame_taken();
    // While the main window shows the card's picture, the Apple's display is
    // not drawn and nothing reads its scan buffer, so empty the buffer here.
    if (computer->video_system->active_compose_output()->primary && !force_full_frame)
        computer->clock->get_video_scanner()->get_frame_scan()->clear();
    return true;
}
