#include <SDL3/SDL.h>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include "ADBFirmwareInput.hpp"

#include "computer.hpp"

#include "devices/adb/keygloo.hpp"
#include "devices/adb/ADB_Micro.hpp"
#include "util/DebugHandlerIDs.hpp"
#include "util/applekeys.hpp"

void keygloo_update_interrupt_status(keygloo_state_t *kb_state, KeyGloo *kg ) {
    // TODO: check if mouse interrupt is enabled, and if so, assert it.
    if (kg->interrupt_status()) {
        kb_state->irq_control->set_irq(IRQ_ID_KEYGLOO, true);
    } else {
        kb_state->irq_control->set_irq(IRQ_ID_KEYGLOO, false);
    }
    if (kg->data_interrupt_status()) {
        kb_state->irq_control->set_irq(IRQ_ID_ADB_DATAREG, true);
    } else {
        kb_state->irq_control->set_irq(IRQ_ID_ADB_DATAREG, false);
    }
}

uint8_t keygloo_read_C000(void *context, uint32_t address) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    return kg->read_key_latch();
}

uint8_t keygloo_read_C010(void *context, uint32_t address) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    uint8_t value = kg->read_key_strobe();
    keygloo_update_interrupt_status(kb_state, kg);
    return value;
}

void keygloo_write_C010(void *context, uint32_t address, uint8_t value) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    kg->write_key_strobe(value);
    keygloo_update_interrupt_status(kb_state, kg);
}

uint8_t keygloo_read_C025(void *context, uint32_t address) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    return kg->read_mod_latch();
}

uint8_t keygloo_read_C024(void *context, uint32_t address) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    kg->detect_and_update_em_active();
    uint8_t data = kg->read_mouse_data();
    keygloo_update_interrupt_status(kb_state, kg); // could have IRQ after event..
    return data;
}

uint8_t keygloo_read_C026(void *context, uint32_t address) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    uint8_t data = kg->read_data_register();
    keygloo_update_interrupt_status(kb_state, kg); // could have IRQ after event..
    return data;
}

// SendInfo returns before the microcontroller updates $C000/$C025.
// Half a millisecond is an approximation between the immediate and
// settled probe samples. Use the peripheral clock even at boosted speeds.
static void schedule_keycode(keygloo_state_t *state) {
    auto *clock = state->computer->clock;
    constexpr uint64_t key_event = 0x41444211; // ADB $11
    clock->c14m.schedule_after(C14mTicks{clock->get_c14m_per_second() / 2000},
        [](uint64_t, void *context) {
            auto *state = static_cast<keygloo_state_t *>(context);
            state->kg->deliver_keycode();
            keygloo_update_interrupt_status(state, state->kg);
            if (state->kg->keycode_pending()) schedule_keycode(state);
        }, key_event, state);
}

void keygloo_write_C026(void *context, uint32_t address, uint8_t value) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    const bool pending = kg->keycode_pending();
    kg->write_cmd_register(value);
    if (!pending && kg->keycode_pending()) schedule_keycode(kb_state);
    keygloo_update_interrupt_status(kb_state, kg); // could have IRQ after event..
}

uint8_t keygloo_read_C027(void *context, uint32_t address) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    return kg->read_status_register();
}

void keygloo_write_C027(void *context, uint32_t address, uint8_t value) {
    keygloo_state_t *kb_state = (keygloo_state_t *)context;
    KeyGloo *kg = kb_state->kg;
    kg->write_status_register(value);
    keygloo_update_interrupt_status(kb_state, kg); // could have IRQ after event..
}

bool keygloo_process_event(keygloo_state_t *kb_state, const SDL_Event &event) {
    KeyGloo *kg = kb_state->kg;
    SDL_Event event_copy = event;
    kg->process_event(event_copy);
    keygloo_update_interrupt_status(kb_state, kg); // could have IRQ after event..
    return true;
}

void keygloo_send_control_panel(keygloo_state_t *kb_state) {
    if (!kb_state) return;
    if (kb_state->firmware_input) return kb_state->firmware_input->control_panel();
    if (!kb_state->kg) return;

    const auto held = kb_state->kg->live_modifiers();
    const auto open_apple = (open_apple_mod() & SDL_KMOD_LGUI) ? SDL_SCANCODE_LGUI : SDL_SCANCODE_LALT;
    auto send = [kb_state](SDL_Scancode scancode, bool down) {
        SDL_Event event = {};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = scancode;
        event.key.down = down;
        keygloo_process_event(kb_state, event);
    };

    if (!held.ctrl) send(SDL_SCANCODE_LCTRL, true);
    if (!held.open) send(open_apple, true);
    send(SDL_SCANCODE_ESCAPE, true);
    send(SDL_SCANCODE_ESCAPE, false);
    if (!held.open) send(open_apple, false);
    if (!held.ctrl) send(SDL_SCANCODE_LCTRL, false);
}

void keygloo_start_paste(keygloo_state_t *kb_state, const std::string &text) {
    if (kb_state && kb_state->firmware_input) return kb_state->firmware_input->start_paste(text);
    if (kb_state && kb_state->kg) {
        kb_state->kg->start_paste(text);
    }
}

DebugFormatter *debug_keygloo(keygloo_state_t *kb_state) {
    DebugFormatter *df = new DebugFormatter();
    kb_state->kg->debug_display(df);
    return df;
}

namespace {
template<class Handler>
void register_inputs(keygloo_state_t *state, Handler input) {
    auto &dispatch = *state->computer->dispatch;
    keyboard_events::listen(dispatch, input);
    dispatch.registerHandler(SDL_EVENT_KEY_DOWN, [state, input](const SDL_Event &event) {
        if (event.key.key == SDLK_INSERT && (event.key.mod & SDL_KMOD_SHIFT)) {
            if (char *text = SDL_GetClipboardText()) {
                keygloo_start_paste(state, text);
                SDL_free(text);
            }
            return true;
        }
        return input(event);
    });
    for (auto type : {SDL_EVENT_KEY_UP, SDL_EVENT_MOUSE_MOTION,
                      SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP})
        dispatch.registerHandler(type, input);
}

constexpr uint64_t firmware_event = 0x4144424D; // ADBM

void trace_bus(uint64_t tick, ADBBus::Event event, const ADBBus::Packet &packet) {
    using Event = ADBBus::Event;
    const char *name = "";
    switch (event) {
        case Event::Low: name = "low"; break;
        case Event::High: name = "high"; break;
        case Event::GlobalReset: name = "global reset"; break;
        case Event::DeviceReset: name = "device reset"; break;
        case Event::Flush: name = "flush"; break;
        case Event::Reserved: name = "reserved"; break;
        case Event::Listen: name = "listen"; break;
        case Event::Talk: name = "talk"; break;
        case Event::Reply: name = "reply"; break;
        case Event::ServiceRequest: name = "service request"; break;
        case Event::Payload: name = "payload"; break;
        case Event::NoResponse: name = "no response"; break;
        case Event::Malformed: name = "malformed"; break;
    }
    std::fprintf(stderr, "ADB %llu %s", static_cast<unsigned long long>(tick), name);
    if (event != Event::Low && event != Event::High && event != Event::GlobalReset &&
        event != Event::Malformed) {
        std::fprintf(stderr, " $%02X addr=%u", packet.command, packet.address());
        if (event == Event::Talk || event == Event::Listen)
            std::fprintf(stderr, " reg=%u", packet.reg());
        if (event == Event::Payload || event == Event::Reply)
            for (unsigned i = 0; i < packet.size; ++i) std::fprintf(stderr, " $%02X", packet.data[i]);
    }
    std::fputc('\n', stderr);
}

struct FirmwareDevice final : ADBMouseSync {
    keygloo_state_t *state;
    ADBFirmware firmware;
    ADBFirmwareInput input{firmware};
    bool tracing = false;

    explicit FirmwareDevice(keygloo_state_t *s) : state(s) { set_host_context(s); }
    bool motion_busy() const override {
        return input.mouse.wire_busy() || (firmware.registers().status() & 0x80);
    }
    bool inject_motion(int dx, int dy) override {
        return input.mouse.inject_relative_motion(dx, dy);
    }

    void trace_host(const char *action, uint8_t value, uint8_t status) const {
        std::fprintf(stderr, "ADB %llu host %s $%02X C027=$%02X MCU=$%04X\n",
                     static_cast<unsigned long long>(clock()->get_c14m()), action, value,
                     status, firmware.controller().regs().pc);
    }

    NClockIIgs *clock() const { return static_cast<NClockIIgs *>(state->computer->clock); }
    void sync() {
        auto *scanner = clock()->get_video_scanner();
        firmware.set_vbl(scanner && scanner->is_vbl(), clock()->get_c14m());
    }
    void start_reset_window() {
        // ROM 03 sends a second Sync about 13 frames after release and
        // continues configuring ADB through roughly frame 26.
        clock()->limit_acceleration_for_frames(32);
    }
    void update_reset() {
        // Assertion synchronously calls the motherboard warm-reset handlers.
        // Only publish between CPU batches. During MMIO the 65816 still
        // owns live registers and would overwrite the reset state on exit.
        const bool asserted = firmware.reset_asserted();
        if (state->reset_control->get_reset(RST_ID_KEYMICRO) == asserted) return;
        if (!asserted) start_reset_window();
        if (tracing) trace_host("/RESET", asserted ? 0 : 1, firmware.registers().status());
        state->reset_control->assert_reset(RST_ID_KEYMICRO, asserted);
    }
    void update_irq() {
        const auto &glu = firmware.registers();
        state->irq_control->set_irq(IRQ_ID_KEYGLOO, glu.input_irq());
        state->irq_control->set_irq(IRQ_ID_ADB_DATAREG, glu.data_irq());
    }
    void schedule() {
        clock()->c14m.schedule_after(C14mTicks{clock()->get_c14m_per_scanline()},
            [](uint64_t, void *context) {
                auto *device = static_cast<FirmwareDevice *>(context);
                device->sync();
                device->update_reset();
                device->update_irq();
                device->schedule();
            }, firmware_event, this);
    }
    static uint8_t read(void *context, uint32_t address) {
        auto *device = static_cast<FirmwareDevice *>(context);
        device->sync();
        const auto status = device->tracing ? device->firmware.registers().status() : 0;
        auto value = device->firmware.read(address, device->clock()->get_c14m());
        if (device->tracing && address == 0xC026 && (status & 0x20))
            device->trace_host("read C026", value, status);
        device->update_irq();
        return value;
    }
    static void write(void *context, uint32_t address, uint8_t value) {
        auto *device = static_cast<FirmwareDevice *>(context);
        device->sync();
        if (device->tracing && address == 0xC026)
            device->trace_host("write C026", value, device->firmware.registers().status());
        device->firmware.write(address, value, device->clock()->get_c14m());
        device->update_irq();
    }
};

void init_firmware(keygloo_state_t *state, bool rom03) {
    ResourceFile file(rom03 ? "roms/cards/keyglu/rom03-adb-341s0632-2.bin"
                            : "roms/cards/keyglu/rom01-adb-341s0345.bin", READ_ONLY);
    std::unique_ptr<uint8_t[]> bytes(file.load());
    auto *device = new FirmwareDevice{state};
    if (!device->firmware.load(bytes.get(), file.size(), device->clock()->get_c14m())) {
        delete device;
        throw std::runtime_error("Invalid ADB firmware size");
    }

    state->firmware_input = &device->input;
    const char *trace = SDL_getenv("GS2_ADB_TRACE");
    const bool full_trace = trace && SDL_strcmp(trace, "1") == 0;
    device->tracing = full_trace || (trace && SDL_strcmp(trace, "host") == 0);
    if (full_trace) device->firmware.set_trace(trace_bus);

    auto *computer = state->computer;
    computer->mbus->send(&device->input.keyboard_state);
    auto input = [device](const SDL_Event &event) {
        device->sync();
        SDL_Event copy = event;
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
            keyboard_events::accepts(event))
            device->input.key_event(copy);
        else if (!device->handle_mouse_event(event))
            device->input.mouse.wire_event(copy);
        device->update_irq();
        return true;
    };
    register_inputs(state, input);
    computer->device_frame_dispatcher->registerHandler([device]() {
        device->sync();
        device->input.frame();
        device->mouse_frame();
        device->update_irq();
        return true;
    });

    for (int i = 0xC000; i <= 0xC00F; ++i)
        state->mmu->set_C0XX_read_handler(i, {FirmwareDevice::read, device});
    for (auto addr : {0xC010, 0xC024, 0xC025, 0xC026, 0xC027})
        state->mmu->set_C0XX_read_handler(addr, {FirmwareDevice::read, device});
    for (auto addr : {0xC010, 0xC026, 0xC027})
        state->mmu->set_C0XX_write_handler(addr, {FirmwareDevice::write, device});

    computer->register_debug_display_handler("adb", DH_ADB, [device]() {
        auto *df = new DebugFormatter();
        const auto &cpu = device->firmware.controller();
        const auto &r = cpu.regs();
        df->addLine("M740 PC:%04X A:%02X X:%02X Y:%02X S:%02X P:%02X", r.pc, r.a, r.x, r.y, r.s, r.p);
        df->addLine("Cycles: %llu  C027: %02X", (unsigned long long)cpu.cycles(), device->firmware.registers().status());
        const auto &bus = device->firmware.adb_bus();
        const auto &stats = bus.stats();
        df->addLine("ADB line: %s  resets: %u  commands: %u  last: $%02X",
                    bus.high() ? "high" : "low", stats.resets, stats.commands, stats.last_command);
        df->addLine("Replies: %u  service requests: %u", stats.replies, stats.requests);
        df->addLine("No response: %u  malformed: %u", stats.timeouts, stats.errors);
        return df;
    });
    computer->register_reset_handler([device](bool cold) {
        device->input.start_paste({});
        device->firmware.reset(cold, device->clock()->get_c14m());
        if (cold) device->update_reset();
        if (!device->firmware.reset_asserted()) device->start_reset_window();
        device->update_irq();
        device->schedule();
        return true;
    });
    computer->register_shutdown_handler([device]() {
        device->clock()->c14m.cancel(firmware_event);
        device->restore_em_host_cursor();
        delete device->state;
        delete device;
        return true;
    });
    device->start_reset_window();
    device->schedule();
}
} // namespace

void init_slot_keygloo(computer_t *computer, SlotType_t slot) {

    keygloo_state_t *kb_state = new keygloo_state_t;
    computer->set_module_state(MODULE_KEYGLOO, kb_state);

    kb_state->computer = computer;
    kb_state->irq_control = computer->irq_control;
    kb_state->mmu = computer->mmu;
    kb_state->reset_control = computer->reset_control;

    bool rom03 = computer->platform->id == PLATFORM_APPLE_IIGS_ROM3;

    const char *use_firmware = SDL_getenv("GS2_ADB_FIRMWARE");
    if (!use_firmware || SDL_strcmp(use_firmware, "0") != 0) {
        init_firmware(kb_state, rom03);
        return;
    }

    KeyGloo *kg = new KeyGloo(kb_state->reset_control, rom03);
    kb_state->kg = kg;
    kg->set_host_context(kb_state);
    computer->mbus->send(&kg->keyboard_state);
    register_inputs(kb_state, [kb_state](const SDL_Event &event) {
        return keygloo_process_event(kb_state, event);
    });

    for (int i = 0xC000; i <= 0xC00F; i++) { // should mirror C000 like //e
        computer->mmu->set_C0XX_read_handler(i, { keygloo_read_C000, kb_state });
    }
    computer->mmu->set_C0XX_read_handler(0xC010, { keygloo_read_C010, kb_state });
    computer->mmu->set_C0XX_write_handler(0xC010, { keygloo_write_C010, kb_state });
    computer->mmu->set_C0XX_read_handler(0xC025, { keygloo_read_C025, kb_state });
    computer->mmu->set_C0XX_read_handler(0xC024, { keygloo_read_C024, kb_state });
    computer->mmu->set_C0XX_read_handler(0xC026, { keygloo_read_C026, kb_state });
    computer->mmu->set_C0XX_write_handler(0xC026, { keygloo_write_C026, kb_state });
    computer->mmu->set_C0XX_read_handler(0xC027, { keygloo_read_C027, kb_state });
    computer->mmu->set_C0XX_write_handler(0xC027, { keygloo_write_C027, kb_state });

    computer->device_frame_dispatcher->registerHandler([kb_state]() {
        kb_state->kg->frame_handler();
        keygloo_update_interrupt_status(kb_state, kb_state->kg);
        return true;
    });
    computer->register_debug_display_handler(
        "adb",
        DH_ADB, // unique ID for this, need to have in a header.
        [kb_state]() -> DebugFormatter * {
            return debug_keygloo(kb_state);
        }
    );

    computer->register_shutdown_handler([kb_state]() {
        delete kb_state->kg;
        delete kb_state;
        return true;
    });

    computer->register_reset_handler([kb_state](bool cold_start) {
        if (cold_start) {
            kb_state->kg->zero_0x51();
        }
        kb_state->kg->reset();
        keygloo_update_interrupt_status(kb_state, kb_state->kg);
        return true;
    });

}
