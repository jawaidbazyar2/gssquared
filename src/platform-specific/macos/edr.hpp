#pragma once

struct SDL_Window;

// Both limits are relative to desktop white. Query on the SDL main thread.
struct DisplayEDR {
    float current = 1.0f;
    float potential = 1.0f;
};

DisplayEDR display_edr(SDL_Window *window);
