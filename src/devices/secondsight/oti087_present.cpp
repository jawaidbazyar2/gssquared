/*
 *   Give Second Sight's completed Oak image to its monitor: the pixels, the
 *   rows that changed and the border colors of the frame. SecondSightDisplay
 *   calls completed_frame(), and frame_taken() when the monitor has the rows.
 *
 *   The source for raster/color behavior is the renderer's Oak OTI-087 databook
 *   and Brooktree Bt481A L481A_C references.
 */

#include "oti087.hpp"

OTI087::frame_t OTI087::completed_frame() {
    int const width = timing.width, height = timing.height;
    frame_pixels.resize(width * height);
    render_frame({frame_pixels.data(), width, height, width});
    border_changes.clear();
    // IBM VGA/XGA Technical Reference, May 1992, p. 2-94: the resolved
    // overscan color matters here. Other palette/register writes already
    // reached the active raster and need not repaint an unchanged border.
    const uint32_t border = border_color().value;
    auto color = [](const display_change_t &change) {
        const auto &state = change.registers;
        return state.dac.pixel_select(state.attribute.data[0x11]).value;
    };
    for (const auto &change : display_changes) {
        if (color(change) != border) {
            // A later change can restore the original color; retain every
            // pre-write boundary once any saved color differs from live.
            for (const auto &entry : display_changes)
                border_changes.push_back({entry.position, color(entry)});
            break;
        }
    }
    return {frame_pixels.data(), present_top, present_bottom, border_changes.empty() ? nullptr : &border_changes};
}
