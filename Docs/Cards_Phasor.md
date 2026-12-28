# Applied Engineering Phasor

The Phasor has four AY-3-8913 sound generators and two sockets for SSI-263 speech. Native programs can play twelve tone channels and use both speech chips independently. Older programs can use the card in Mockingboard or Echo+ mode.

## Set up a card

Choose **Phasor** in slot 4 in the config editor for the factory setup with one speech chip in socket B. For two voices, choose the **IIe Enhanced with Phasor** example or set `ssi_a = true` on the card in a [configuration file](ConfigFiles.md).

```toml
[[cards]]
slot = 4
card = "phasor"
ssi_a = true
```

Omit `ssi_a` for the factory setup. Set `ssi_b = false` to remove the B chip. Each card has its own socket and switch settings.

The default `mode = "software"` lets programs select the mode. Reset returns the card to Mockingboard mode. To emulate the hardware switches that lock the mode, set `mode = "mockingboard"` or `mode = "echo+"`. A locked card ignores software mode changes. Programs that need native mode require software control.

## Listen in stereo

GSSquared connects side A to the left channel and side B to the right. Each side mixes its two sound generators and its own speech socket. Echo+ sends the B pair to both outputs. To hear the original channel separation and square waves, turn off **Mono Helper** and select **Square** under **Settings → Mockingboard**.

## Slot 4 programming notes

Reading or writing a mode switch selects the mode. Address bit 3 clears the previous selection before bits 0–2 are ORed into the latch. The data byte has no effect.

| Switch | Mode | AY clock relative to the motherboard |
| --- | --- | --- |
| `$C0C8` | Mockingboard | ×1 |
| `$C0CD` | Phasor native | ×2 |
| `$C0CF` | Echo+ | ×1 |

The VIA timers and speech clocks keep running at the motherboard rate. In native mode each address select is independent.

| Native register base | Side A | Side B | Both |
| --- | --- | --- | --- |
| 6522 VIA | `$C410` | `$C480` | `$C490` |
| SSI-263 write | `$C420` | `$C440` | `$C460` |

For example, a write to `$C430` reaches both VIA A and speech socket A. A read there returns the VIA register. Read the speech sockets separately at `$C420` and `$C440` to poll D7. The other bits come from the floating bus. In native mode enabled speech requests go directly to the slot IRQ. In Mockingboard mode they go through CA1 of the corresponding VIA. Echo+ maps VIA B across the slot page and hides the speech registers.

See the [Applied Engineering manual](https://mirrors.apple2.org.za/ftp.apple.asimov.net/documentation/hardware/ae/AE%20Phasor%20-%20User%27s%20Manual%20v1.1.pdf), [AY select measurements](https://github.com/AppleWin/AppleWin/issues/1192#issuecomment-1465217617) and [mb-audit hardware diagnostics](https://github.com/tomcw/mb-audit).
