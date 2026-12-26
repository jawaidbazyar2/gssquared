#include <SDL3/SDL.h>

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
    if (!kb_state || !kb_state->kg) return;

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
    if (kb_state && kb_state->kg) {
        kb_state->kg->start_paste(text);
    }
}

DebugFormatter *debug_keygloo(keygloo_state_t *kb_state) {
    DebugFormatter *df = new DebugFormatter();
    kb_state->kg->debug_display(df);
    return df;
}

void init_slot_keygloo(computer_t *computer, SlotType_t slot) {

    keygloo_state_t *kb_state = new keygloo_state_t;
    computer->set_module_state(MODULE_KEYGLOO, kb_state);

    kb_state->computer = computer;
    kb_state->irq_control = computer->irq_control;
    kb_state->mmu = computer->mmu;
    kb_state->reset_control = computer->reset_control;

    bool rom03 = computer->platform->id == PLATFORM_APPLE_IIGS_ROM3;

    KeyGloo *kg = new KeyGloo(kb_state->reset_control, rom03);
    kb_state->kg = kg;
    kg->set_host_context(kb_state);
    computer->mbus->send(&kg->keyboard_state);
    keyboard_events::listen(*computer->dispatch, [kb_state](const SDL_Event &event) {
        return keygloo_process_event(kb_state, event);
    });
    computer->dispatch->registerHandler(SDL_EVENT_KEY_DOWN, [kb_state](const SDL_Event &event) {
        if (event.key.key == SDLK_INSERT && event.key.mod & SDL_KMOD_SHIFT) {
            char *text = SDL_GetClipboardText();
            if (text) {
                keygloo_start_paste(kb_state, std::string(text));
                SDL_free(text);
            }
            return true;
        }
        return keygloo_process_event(kb_state, event);
    });
    computer->dispatch->registerHandler(SDL_EVENT_KEY_UP, [kb_state](const SDL_Event &event) {
        return keygloo_process_event(kb_state, event);
    });
    computer->dispatch->registerHandler(SDL_EVENT_MOUSE_MOTION, [kb_state](const SDL_Event &event) {
        return keygloo_process_event(kb_state, event);
    });
    computer->dispatch->registerHandler(SDL_EVENT_MOUSE_BUTTON_DOWN, [kb_state](const SDL_Event &event) {
        return keygloo_process_event(kb_state, event);
    });
    computer->dispatch->registerHandler(SDL_EVENT_MOUSE_BUTTON_UP, [kb_state](const SDL_Event &event) {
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
