// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// AE Phasor switches 1 and 2 and the two speech sockets. The factory
// configuration allows software selection and has only socket B populated.
struct PhasorConfig {
    enum class Mode { Software, Mockingboard, EchoPlus };
    Mode mode = Mode::Software;
    bool ssi_a = false;
    bool ssi_b = true;
};
