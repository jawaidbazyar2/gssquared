# Applied Engineering Phasor

Phasor provides four AY-3-8910 sound generators (12 music channels) and two
SSI-263AP speech chips. It starts in [Mockingboard](Cards_Mockingboard.md)
compatibility mode. Software can switch the card to native Phasor mode to
use all four generators, or select Echo+ mode.

## Install the card

In System Select, choose **+** or **Edit…**, select the slot your software
expects (often slot 4), choose **Phasor**, then save and launch. If the
program asks which sound card to use, select Phasor when available.

The equivalent entry in a `.gs2` profile is

```toml
[[cards]]
slot = 4
card = "phasor"
```

You can install multiple cards in different slots. The
[DualPhasor profile](../assets/gs2/DualPhasor.gs2) uses slots 4 and 7.

## Adjust the sound

**Settings → Mockingboard** controls AY timbre and Mono Helper for both
card types. Each Phasor also has its own [mixer settings](SystemConfigTOML.md#phasor-mixer)
in the profile. By default, secondary speech plays on the left and primary
speech on the right. Set `ssi_pan = [8, 8]` in the card entry to center both.

See [Phasor emulation](Phasor.md) for register decoding, timing and IRQ
routing, and the [Appletini license notice](Appletini-Phasor.LICENSE) for
speech and mixer credits.
