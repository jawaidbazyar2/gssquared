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

// Only card pixels go in this monitor, even before its firmware sets a mode.
bool SecondSightDisplay::render(bool force_full_frame) {
    card.catch_up(computer->clock->get_c14m());
    CardMonitor::Frame frame;
    frame.number = video.frame_number();
    // The dimensions come from the programmed raster. An incomplete or
    // excessive mode gives no picture.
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
        frame.border_changes = picture.border_changes;
    }
    CardMonitor::Type type = CardMonitor::APPLECOLOR_RGB;
    if (video.vga_monitor()) {
        const bool lcd = settings.monitor == CardMonitor::VGA_LCD && CardMonitor::offered(CardMonitor::VGA_LCD);
        type = lcd ? CardMonitor::VGA_LCD : CardMonitor::VGA_CRT;
    }
    if (monitor.draw(type, frame)) video.frame_taken();
    // In the main window the Apple's own picture is not drawn, so nothing else
    // empties its scan.
    if (computer->video_system->active_compose_output()->primary && !force_full_frame)
        computer->clock->get_video_scanner()->get_frame_scan()->clear();
    return true;
}
