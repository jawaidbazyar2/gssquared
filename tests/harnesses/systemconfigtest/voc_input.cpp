#include "devices/voc/VocInput.hpp"
#include "ui/SerialPortsOSD.hpp"
#include "devices/hostfst/hostfst.hpp"
#include <cstdio>
#include <cstdlib>

// The shared Connections panel also links the unrelated Host Folder action.
std::string hostfst_apply_access(HostOS, HostAccess) { std::abort(); }

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

int main() {
    VocInput input;
    input.rebuild({});
    CHECK(input.selected() && !input.selected()->id);
    input.rebuild({{7, "Built-in"}, {9, "Capture"}, {12, "Capture"}});
    CHECK(input.selected()->id == 7);
    CHECK(input.sources[3].label != input.sources[4].label);
    input.select = [&](const std::string &key) { input.selection = key; };

    // Drive the Connections picker without a physical camera or serial ports.
    UIContext ctx{};
    SerialPortsOSD_t panel(&ctx, {});
    panel.set_position(0, 0);
    panel.size(260, 575);
    auto click = [&](float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.x = 100;
        event.button.y = y;
        panel.handle_mouse_event(event);
    };
    click(42);
    CHECK(!panel.has_overlay());
    panel.set_video_input(&input);
    click(42);
    CHECK(panel.has_overlay());
    SDL_Event escape{};
    escape.type = SDL_EVENT_KEY_DOWN;
    escape.key.key = SDLK_ESCAPE;
    CHECK(panel.handle_overlay_event(escape));
    CHECK(!panel.has_overlay() && input.selection.empty());

    // Five centered rows, 30 pixels apart, below the sheet header.
    click(42);
    click(331);
    CHECK(!panel.has_overlay() && input.selected() && input.selected()->id == 9);
    input.rebuild({{21, "Built-in"}});
    CHECK(!input.selected());
    input.rebuild({{23, "Capture"}, {21, "Built-in"}});
    CHECK(input.selected() && input.selected()->id == 23);
    click(42);
    click(286);
    CHECK(input.selection == "off" && !input.selected()->id);
    click(42);
    click(256);
    CHECK(input.selection.empty() && input.selected()->id == 23);
    // A long list scrolls inside the panel and shrinks on hot unplug.
    std::vector<std::pair<uint32_t, std::string>> devices;
    for (uint32_t id = 1; id <= 20; ++id)
        devices.emplace_back(id, "Camera " + std::to_string(id));
    input.rebuild(devices);
    click(42);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = -1;
    for (int i = 0; i < 25; ++i) CHECK(panel.handle_overlay_event(wheel));
    click(535);
    CHECK(input.selected() && input.selected()->id == 20);
    click(42);
    CHECK(panel.handle_overlay_event(wheel));
    input.rebuild({});
    panel.update();
    click(315);
    CHECK(input.selection == "off");
    // In a crowded panel, a clipped card cannot be clicked until scrolled into view.
    std::vector<connection_port_spec_t> ports(10);
    for (auto &port : ports) {
        port.kind = connection_port_kind_t::SERIAL;
        port.device = connection_device_type_t::SERIAL;
    }
    panel.rebuild(ports);
    click(710);
    CHECK(!panel.has_overlay());
    wheel.wheel.mouse_x = 100;
    wheel.wheel.mouse_y = 300;
    wheel.wheel.y = -10;
    CHECK(panel.handle_mouse_event(wheel));
    click(550);
    CHECK(panel.has_overlay());
    panel.dismiss_overlay();
    panel.rebuild({});
    click(42);
    CHECK(panel.has_overlay());
    return 0;
}
