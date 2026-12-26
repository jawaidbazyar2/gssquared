#include "OnScreenKeyboard.hpp"
#include "paths.hpp"
#include "util/KeyboardEvents.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace osk {
namespace {
// Include the case margins in both the native window constraint and the drawing.
constexpr float caseWidth = iigs::width + .8f;
constexpr float caseHeight = iigs::height + .8f;
constexpr float aspect = caseWidth / caseHeight;
constexpr int minWidth = 520;
constexpr int minHeight = int(minWidth / aspect + .5f);

constexpr SDL_Color ink{50, 49, 48, 255}, paper{252, 250, 242, 255};
constexpr const char *names[] = {"US", "UK", "French", "Danish", "Spanish",
    "Italian", "German", "Swedish", "Dvorak", "French Canadian"};

void color(SDL_Renderer *r, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

void bevel(SDL_Renderer *r, SDL_FRect box, float inset, float top, float bottom,
           float radius, SDL_Color fill) {
    color(r, fill);
    box.x += inset;
    box.y += top;
    box.w -= 2 * inset;
    box.h -= top + bottom;
    // Snap adjacent scanlines to the same pixel boundary on software SDL.
    box.x = std::round(box.x);
    box.y = std::round(box.y);
    box.w = std::round(box.w);
    box.h = std::round(box.h);
    const float rad = std::round(radius);
    SDL_FRect center{box.x, box.y + rad, box.w, box.h - 2 * rad};
    SDL_RenderFillRect(r, &center);
    for (float i = 0; i < rad; ++i) {
        float dy = rad - i - .5f;
        float dx = rad - std::sqrt(rad * rad - dy * dy);
        SDL_FRect row{box.x + dx, box.y + i, box.w - 2 * dx, 1};
        SDL_RenderFillRect(r, &row);
        row.y = box.y + box.h - 1 - i;
        SDL_RenderFillRect(r, &row);
    }
}

bool sticky(uint8_t code) {
    return code == ADB_LEFT_SHIFT || code == ADB_CONTROL ||
           code == ADB_COMMAND || code == ADB_OPTION;
}

bool active(uint8_t code, adb_mod_key_t m) {
    switch (code) {
        case ADB_LEFT_SHIFT: return m.shift;
        case ADB_CAPS_LOCK: return m.caps;
        case ADB_CONTROL: return m.ctrl;
        case ADB_COMMAND: return m.open;
        case ADB_OPTION: return m.closed;
        default: return false;
    }
}

// Draw at key scale so the board doesn't depend on symbol font fallback.
void symbol(SDL_Renderer *r, uint8_t code, float x, float y, float u, SDL_Color c) {
    color(r, c);
    auto line = [&](float a, float b, float d, float e) {
        SDL_RenderLine(r, x + a*u, y + b*u, x + d*u, y + e*u);
    };
    if (code == ADB_POWER) {
        line(-.21f,0,.17f,-.21f);
        line(.17f,-.21f,.17f,.21f);
        line(.17f,.21f,-.21f,0);
    } else if (code == ADB_COMMAND) {
        for (int i : {-1,1}) {
            line(-.18f, i*.09f, .18f, i*.09f);
            line(i*.09f, -.18f, i*.09f, .18f);
            for (int j : {-1,1}) {
                float a = .09f, b = .18f;
                for (int k = 1; k <= 18; ++k) {
                    float t = k * SDL_PI_F / 12;
                    float d = .18f - .09f*std::cos(t), e = .18f + .09f*std::sin(t);
                    line(i*a, j*b, i*d, j*e);
                    a = d;
                    b = e;
                }
            }
        }
    } else {
        int dx = (code == ADB_RIGHT_ARROW) - (code == ADB_LEFT_ARROW);
        int dy = (code == ADB_DOWN_ARROW) - (code == ADB_UP_ARROW);
        line(-.22f*dx,-.22f*dy,.22f*dx,.22f*dy);
        for (int i : {-1,1})
            line(.22f*dx,.22f*dy,.06f*dx+i*.16f*dy,.06f*dy+i*.16f*dx);
    }
}

// Two overlapping lobes, a bite and a leaf. Outline for Open Apple.
void apple(SDL_Renderer *r, float x, float y, float u, bool solid, SDL_Color c) {
    color(r, c);
    for (int i = 0; i < u*.28f; ++i) {
        float t = i/(u*.28f);
        float w = u*(.06f + .105f*std::sqrt(4*t*(1-t)) - .025f*t);
        float bite = std::max(0.f, .004f - (t-.38f)*(t-.38f)*.0784f);
        float l = x-w, h = x+w-u*std::sqrt(bite);
        if (solid || !i || i+1 >= u*.28f) SDL_RenderLine(r,l,y+i,h,y+i);
        else {
            SDL_RenderPoint(r,l,y+i);
            SDL_RenderPoint(r,h,y+i);
        }
    }
    SDL_RenderLine(r,x,y-.02f*u,x+.07f*u,y-.1f*u);
}
}

BoardView BoardView::fit(int w, int h) {
    float unit = std::min(w/caseWidth, h/caseHeight);
    return {(w - (iigs::width-.06f)*unit)/2, (h - (iigs::height-.06f)*unit)/2, unit};
}

SDL_FRect BoardView::pixels(Rect rect) const {
    return {x + unit*rect.x, y + unit*rect.y, unit*rect.width, unit*rect.height};
}

const Key *BoardView::hit(float px, float py) const {
    return unit > 0 ? iigs::hit_test((px-x)/unit, (py-y)/unit) : nullptr;
}

const Key *OnScreenKeyboard::hit(float wx, float wy) const {
    float x, y;
    if (!renderer || !SDL_RenderCoordinatesFromWindow(renderer, wx, wy, &x, &y)) return nullptr;
    return view.hit(x,y);
}

bool OnScreenKeyboard::open(const std::string &preferences) {
    if (win) return true;
    if (!TTF_Init()) return false;
    prefs = preferences;
    SDL_Rect bounds{0,0,1040,353};
    bool saved = false;
    if (!prefs.empty()) {
        std::ifstream file(prefs);
        SDL_Rect b{};
        if (file >> b.x >> b.y >> b.w >> b.h && b.w >= minWidth && b.h >= minHeight &&
            b.w <= 16384 && b.h <= 16384 && std::abs(double(b.x)) < 100000 &&
            std::abs(double(b.y)) < 100000) {
            bounds = b;
            saved = true;
        }
    }
    SDL_Rect area;
    auto display = saved ? SDL_GetDisplayForRect(&bounds) : SDL_GetPrimaryDisplay();
    if (SDL_GetDisplayUsableBounds(display ? display : SDL_GetPrimaryDisplay(), &area)) {
        bounds.w = std::min(bounds.w, area.w);
        bounds.h = std::min(bounds.h, area.h);
        bounds.x = std::clamp(bounds.x, area.x, area.x + area.w - bounds.w);
        bounds.y = std::clamp(bounds.y, area.y, area.y + area.h - bounds.h);
    }
    const auto fontPath = Paths::resource("fonts/OpenSans-Regular.ttf");
    font = TTF_OpenFont(fontPath.c_str(), 24);
    if (font) win = SDL_CreateWindow("Apple IIgs Keyboard", bounds.w, bounds.h,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (win) renderer = SDL_CreateRenderer(win, nullptr);
    if (!renderer) {
        SDL_Log("Cannot open IIgs keyboard: %s", SDL_GetError());
        if (win) SDL_DestroyWindow(win);
        if (font) TTF_CloseFont(font);
        win = nullptr;
        font = nullptr;
        TTF_Quit();
        return false;
    }
    SDL_SetWindowMinimumSize(win, minWidth, minHeight);
    // SDL also fits previously saved free-form bounds before the window is shown.
    if (!SDL_SetWindowAspectRatio(win, aspect, aspect)) {
        SDL_Log("Cannot constrain IIgs keyboard size: %s", SDL_GetError());
        prefs.clear();
        close();
        return false;
    }
    if (saved) SDL_SetWindowPosition(win, bounds.x, bounds.y);
    dirty = true;
    SDL_ShowWindow(win);
    return true;
}

void OnScreenKeyboard::enableInput(std::function<void()> cleanup, std::function<uint64_t()> clock) {
    guestMillis = std::move(clock);
    reconcile = std::move(cleanup);
    keyboard_events::source = SDL_GetWindowID(win);
}

void OnScreenKeyboard::endCapture() {
    held = nullptr;
    pointer = 0;
    dirty = true;
    if (captureRequested) SDL_CaptureMouse(false);
    captureRequested = captured = false;
}

void OnScreenKeyboard::cancelInput() {
    endCapture();
    checkFocus = false;
    latched.clear();
    resetChord.clear();
    if (reconcile) reconcile();
}

bool OnScreenKeyboard::send(uint8_t code, bool down) {
    if (keyboard_events::push(SDL_GetWindowID(win), code, down)) return true;
    SDL_Log("IIgs keyboard event failed, cancelling pending input: %s", SDL_GetError());
    cancelInput();
    return false;
}

void OnScreenKeyboard::press(const SDL_MouseButtonEvent &event) {
    if (held || event.button != SDL_BUTTON_LEFT) return;
    held = hit(event.x, event.y);
    if (!held) return;
    pointer = event.which;
    dirty = true;
    captureRequested = SDL_GetMouseFocus() == win && SDL_CaptureMouse(true);
    captured = captureRequested && (SDL_GetWindowFlags(win) & SDL_WINDOW_MOUSE_CAPTURE);

    const auto code = held->code;
    if (sticky(code)) {
        for (auto *keys : {&latched, &resetChord}) {
            auto it = std::find(keys->begin(), keys->end(), code);
            if (it != keys->end()) {
                keys->erase(it);
                send(code, false);
                return;
            }
        }
        latched.push_back(code);
    }
    send(code, true);
}

void OnScreenKeyboard::release() {
    const auto code = held->code;
    endCapture();
    if (sticky(code) || !send(code, false) || code == ADB_CAPS_LOCK) return;
    if (code == ADB_POWER) {
        auto pending = [&](uint8_t key) {
            return std::find(latched.begin(), latched.end(), key) != latched.end();
        };
        if ((mods.ctrl || pending(ADB_CONTROL)) &&
            (mods.open || mods.closed || pending(ADB_COMMAND) || pending(ADB_OPTION))) {
            // ROM 03 at 1 MHz still samples the Apple switches ~405 ms after
            // reset clears. Hold only OSK-owned modifiers in guest time.
            resetChord.insert(resetChord.end(), latched.begin(), latched.end());
            latched.clear();
            releaseAt = guestMillis() + 500;
            return;
        }
    }
    // Control-Open Apple-Escape is recognized on Escape up.
    releaseModifiers(latched);
}

void OnScreenKeyboard::releaseModifiers(std::vector<uint8_t> &keys) {
    while (!keys.empty()) {
        const auto modifier = keys.back();
        keys.pop_back();
        if (!send(modifier, false)) return;
    }
}

void OnScreenKeyboard::close() {
    if (!win) return;
    if (reconcile) {
        cancelInput();
        reconcile = {};
        guestMillis = {};
        keyboard_events::source = 0;
    }
    if (!prefs.empty()) {
        SDL_Rect b;
        if (SDL_GetWindowPosition(win,&b.x,&b.y) && SDL_GetWindowSize(win,&b.w,&b.h))
            std::ofstream(prefs) << b.x << ' ' << b.y << ' ' << b.w << ' ' << b.h;
    }
    TTF_CloseFont(font);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    win = nullptr;
    renderer = nullptr;
    font = nullptr;
    TTF_Quit();
}

bool OnScreenKeyboard::consume(const SDL_Event &event) {
    if (!win) return false;
    // Let the normal input path translate the press, regardless of which
    // window has focus. refresh() sees the resulting KeyGloo snapshot.
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) return false;
    if (reconcile && event.type == SDL_EVENT_WILL_ENTER_BACKGROUND) cancelInput();
    // Focus can move between application windows within one SDL event batch.
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && (!latched.empty() || !resetChord.empty()))
        checkFocus = true;
    if (SDL_GetWindowFromEvent(&event) != win) return false;
    if (reconcile) {
        switch (event.type) {
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                press(event.button);
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (held && pointer == event.button.which && event.button.button == SDL_BUTTON_LEFT)
                    release();
                break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                if (held && !captured) cancelInput();
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if (held) cancelInput();
                break;
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_HIDDEN:
                cancelInput();
                break;
        }
    }
    if (event.type >= SDL_EVENT_USER) return false;
    if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST)
        dirty = true;
    return true;
}

void OnScreenKeyboard::text(const std::string &label, SDL_FRect box, float size, SDL_Color c) {
    if (label.empty()) return;
    TTF_SetFontSize(font, std::max(9.f, std::round(size)));
    auto surface = TTF_RenderText_Blended(font, label.c_str(), label.size(), c);
    if (!surface) return;
    auto texture = SDL_CreateTextureFromSurface(renderer, surface);
    float scale = std::min(1.f, box.w*.93f/surface->w);
    float w = surface->w*scale, h = surface->h*scale;
    SDL_FRect dst{std::round(box.x+(box.w-w)/2),std::round(box.y+(box.h-h)/2),w,h};
    SDL_DestroySurface(surface);
    if (texture) {
        SDL_RenderTexture(renderer,texture,nullptr,&dst);
        SDL_DestroyTexture(texture);
    }
}

void OnScreenKeyboard::drawKey(const Key &key) {
    float u = view.unit;
    bool pressed = active(key.code, mods) || physical.pressed(key.code) ||
                   (held == &key && !sticky(key.code));
    bool hint = !pressed && key.code == ADB_LEFT_SHIFT && physical.suggestShift();
    const SDL_Color accent{22,111,106,255};
    const SDL_Color highlight = physical.unmatched(key.code) ? SDL_Color{145,82,22,255}
                                                            : SDL_Color{62,99,130,255};
    auto box = view.pixels(key.body);
    auto ext = view.pixels(key.extension);
    auto layer = [&](float inset, float top, float bottom, SDL_Color shade) {
        bevel(renderer,box,inset*u,top*u,bottom*u,.09f*u,shade);
        if (key.extension.width) {
            auto upper = ext;
            upper.h += (.18f + top + bottom)*u;
            bevel(renderer,upper,inset*u,top*u,bottom*u,.09f*u,shade);
        }
    };
    layer(0,0,0,{103,100,94,255});
    layer(.018f,.016f,.035f,{185,181,170,255});
    layer(.035f,.022f,.10f,hint ? accent : paper);
    layer(.065f,.047f,pressed ? .055f : .13f, pressed ? highlight :
        key.label.empty() ? SDL_Color{239,236,225,255} : SDL_Color{224,221,211,255});
    auto c = pressed ? paper : hint ? accent : ink;
    box.y -= pressed ? 0 : .05f*u;
    float x = box.x+box.w/2, y = box.y+box.h/2;
    if (key.code == ADB_COMMAND || key.code == ADB_OPTION)
        apple(renderer, box.x+.22f*u, box.y+.18f*u, u*.68f, key.code == ADB_OPTION, c);
    if (key.code == ADB_COMMAND || key.code == ADB_POWER || key.code == ADB_LEFT_ARROW ||
        key.code == ADB_RIGHT_ARROW || key.code == ADB_DOWN_ARROW || key.code == ADB_UP_ARROW) {
        symbol(renderer,key.code,x,y,u*.8f,c);
    } else if (key.code == ADB_CAPS_LOCK) {
        box.y -= .13f*u;
        text("Caps",box,.24f*u,c);
        box.y += .27f*u;
        text("Lock",box,.24f*u,c);
    } else {
        if (key.code == ADB_OPTION) box.y += .11f*u;
        box.w -= .16f*u;
        box.x += .08f*u;
        auto legend = iigs::legend(key,language,mods);
        if (auto byte = physical.annotation(key.code)) {
            // Keep the click legend visible above the character being typed.
            box.y -= .19f*u;
            text(legend,box,.24f*u,{200,226,239,255});
            box.y += .36f*u;
            text(iigs::glyph(language,byte),box,.40f*u,c);
        } else {
            text(legend,box,(key.label.empty() ? .43f : .26f)*u,c);
        }
    }
}

bool OnScreenKeyboard::refresh(const KeyboardState &state, const char *capture) {
    if (!win) return false;
    bool deactivated = checkFocus && !SDL_GetKeyboardFocus();
    checkFocus = false;
    if (deactivated || (captured && !(SDL_GetWindowFlags(win) & SDL_WINDOW_MOUSE_CAPTURE))) {
        cancelInput();
        return true; // The supplied snapshot predates cancellation.
    }
    if (!resetChord.empty() && guestMillis() >= releaseAt) releaseModifiers(resetChord);
    if (physical.update(state)) dirty = true;
    if (!dirty && !capture) return true;
    language = state.language;
    mods = state.modifiers;
    int w, h;
    if (!SDL_GetRenderOutputSize(renderer,&w,&h) || !w || !h) return false;
    view = BoardView::fit(w,h);
    color(renderer,{202,199,189,255});
    SDL_RenderClear(renderer);
    text("Apple IIgs", view.pixels({0,.02f,2.5f,.9f}), .43f*view.unit, ink);
    text(language < std::size(names) ? names[language] : names[0],
         view.pixels({15.94f,.02f,4,.9f}), .35f*view.unit, ink);
    for (const auto &key : iigs::keys) drawKey(key);
    if (capture) {
        auto pixels = SDL_RenderReadPixels(renderer,nullptr);
        if (!pixels) return false;
        bool saved = SDL_SaveBMP(pixels,capture);
        SDL_DestroySurface(pixels);
        if (!saved) return false;
    }
    dirty = !SDL_RenderPresent(renderer);
    return !dirty;
}
}
