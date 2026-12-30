#pragma once

#include "NClock.hpp"
#include "W6522.hpp"

// The historical high VIA is index 0, low VIA index 1. The two VIA
// interrupts share a slot line with the optional native speech request.
class ViaPair {
    InterruptController local;
    InterruptController &system;
    device_irq_id slotIrq;
    bool direct = false;
    N6522 vias[2];

    void update() {
        system.set_irq(slotIrq, direct || local.any_irq_asserted());
    }

public:
    ViaPair(NClock *clock, InterruptController &irq, uint8_t slot)
        : system(irq), slotIrq(static_cast<device_irq_id>(slot)),
          vias{{"VIA-B $80", clock, &local, slot, 0},
               {"VIA-A $00", clock, &local, slot, 1}} {
        local.register_irq_receiver([this](bool) { update(); });
    }
    ~ViaPair() {
        local.register_irq_receiver(nullptr);
        system.deassert_irq(slotIrq);
    }

    N6522 &operator[](unsigned index) { return vias[index]; }
    const N6522 &operator[](unsigned index) const { return vias[index]; }
    void setDirect(bool value) {
        direct = value;
        update();
    }
    void tick() {
        for (auto &via : vias) via.incr_cycle();
    }
    void reset() {
        for (auto &via : vias) {
            via.reset();
            via.set_ca1(true);
        }
        setDirect(false);
    }
    void debug(DebugFormatter *df) {
        for (auto &via : vias) via.debug(df);
    }
};
