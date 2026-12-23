#include "edr.hpp"

#import <Cocoa/Cocoa.h>
#include <SDL3/SDL.h>

DisplayEDR display_edr(SDL_Window *window) {
    // SDL can return potential headroom when the live limit is 1.0.
    // Use the screen actually containing the window, including after a move.
    if (@available(macOS 10.15, *)) {
        NSWindow *native = (__bridge NSWindow *)SDL_GetPointerProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
        NSScreen *screen = native.screen;
        if (screen) {
            return {float(screen.maximumExtendedDynamicRangeColorComponentValue),
                    float(screen.maximumPotentialExtendedDynamicRangeColorComponentValue)};
        }
    }
    return {};
}
