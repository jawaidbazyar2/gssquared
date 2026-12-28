/*
 *   Gives the Oak's completed picture to the monitor: pixels, changed rows and
 *   border colors of the frame. SecondSightDisplay calls completed_frame(),
 *   then frame_taken() when the monitor has the rows.
 */

#include "oti087.hpp"

OTI087::frame_t OTI087::completed_frame() {
    int const width = timing.width, height = timing.height;
    frame_pixels.resize(width * height);
    render_frame({frame_pixels.data(), width, height, width});
    border_changes.clear();
    // Only the overscan color shows in the border (IBM VGA/XGA Technical
    // Reference, May 1992, p. 2-94). Other register changes in the frame are
    // already in the pixels.
    const uint32_t border = border_color().value;
    auto color = [](const display_change_t &change) {
        const auto &state = change.registers;
        return state.dac.pixel_select(state.attribute.data[0x11]).value;
    };
    for (const auto &change : display_changes) {
        if (color(change) != border) {
            // If the color was different at any time, the monitor needs the
            // color at each change, because a later change can set the current
            // color again.
            for (const auto &entry : display_changes)
                border_changes.push_back({entry.position, color(entry)});
            break;
        }
    }
    return {frame_pixels.data(), present_top, present_bottom, border_changes.empty() ? nullptr : &border_changes};
}
