#include "ui/TextInput.hpp"
#include <cstdio>
#include <cstdlib>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s failed (%s)\n", __LINE__, #expr, SDL_GetError()); \
    std::exit(1); \
} } while (0)

static void exercise(SDL_Renderer *renderer) {
    UIContext ctx;
    ctx.renderer = renderer;
    // Force the fixed-width SDL debug font (8 pixels per character).
    TextRenderer font(renderer, "nonexistent-test-font.ttf", 14);
    TextInput_t field(&ctx, "one two three");
    field.set_text_renderer(&font);
    field.set_position(10, 0);
    field.size(160, 24);

    auto mouse = [&](Uint32 type, int column, int clicks = 1) {
        SDL_Event e{};
        e.type = type;
        float x = 10 + 6 + column * 8 + 1;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            e.motion.x = x;
            e.motion.y = 10;
            e.motion.state = SDL_BUTTON_LMASK;
        } else {
            e.button.x = x;
            e.button.y = 10;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.clicks = clicks;
        }
        return field.handle_mouse_event(e);
    };
    auto key = [&](SDL_Keycode code, SDL_Keymod mod = 0) {
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.key = code;
        e.key.scancode = SDL_GetScancodeFromKey(code, nullptr);
        e.key.mod = mod;
        CHECK(field.handle_mouse_event(e));
    };
    auto clipboard = [] {
        char *value = SDL_GetClipboardText();
        CHECK(value);
        std::string result(value);
        SDL_free(value);
        return result;
    };

    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 6, 2));
    key(SDLK_C, SDL_KMOD_GUI);
    CHECK(clipboard() == "two");
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 4, 2));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, 10));
    field.render();
    key(SDLK_C, SDL_KMOD_CTRL);
    CHECK(clipboard() == "two three");
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 4, 2));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, 10));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, -2));
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_UP, -2));
    CHECK(!mouse(SDL_EVENT_MOUSE_MOTION, 12));
    key(SDLK_X, SDL_KMOD_CTRL);
    CHECK(clipboard() == "one two" && field.get_text() == " three");
    key(SDLK_V, SDL_KMOD_GUI);
    CHECK(field.get_text() == "one two three");

    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 7));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, 4));
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_UP, 4));
    key(SDLK_Z);
    CHECK(field.get_text() == "one z three");
    key(SDLK_LEFT, SDL_KMOD_SHIFT);
    key(SDLK_BACKSPACE);
    CHECK(field.get_text() == "one  three");
    field.set_max_length(5);
    key(SDLK_Z);
    CHECK(field.get_text() == "one  ");
    key(SDLK_A, SDL_KMOD_CTRL);
    CHECK(SDL_SetClipboardText("\nignored"));
    key(SDLK_V, SDL_KMOD_GUI);
    CHECK(field.get_text() == "one  ");
    CHECK(SDL_SetClipboardText("a\tb\r\nignored"));
    key(SDLK_V, SDL_KMOD_CTRL);
    CHECK(field.get_text() == "ab");
    key(SDLK_LEFT, SDL_KMOD_SHIFT);
    CHECK(SDL_SetClipboardText("123456"));
    key(SDLK_V, SDL_KMOD_GUI);
    CHECK(field.get_text() == "a1234");

    field.size(37, 24);
    SDL_Rect clip{0, 0, 100, 40}, restored{};
    SDL_SetRenderClipRect(renderer, &clip);
    field.render();
    SDL_GetRenderClipRect(renderer, &restored);
    CHECK(SDL_RectsEqual(&clip, &restored));
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 0));
    key(SDLK_DELETE);
    CHECK(field.get_text() == "a134");

    field.set_edit_active(false);
    field.size(160, 24);
    field.set_selection_enabled(false);
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 1, 2));
    CHECK(!mouse(SDL_EVENT_MOUSE_MOTION, 3));
    key(SDLK_A, SDL_KMOD_GUI);
    key(SDLK_X, SDL_KMOD_GUI);
    key(SDLK_V, SDL_KMOD_CTRL);
    CHECK(field.get_text() == "a134" && clipboard() == "123456");
    key(SDLK_DELETE);
    CHECK(field.get_text() == "a34");
}

int main() {
    // Never touch the desktop clipboard, even when run outside CTest.
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(std::string(SDL_GetCurrentVideoDriver()) == "dummy");
    SDL_Surface *surface = SDL_CreateSurface(200, 48, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer);
    exercise(renderer);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    SDL_Quit();
}
