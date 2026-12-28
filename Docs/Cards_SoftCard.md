# Z-80 SoftCard

The Z-80 SoftCard puts a **Z80** processor in an Apple II, so that the Apple can run **CP/M** and its programs. The card has no memory of its own: the Z80 uses the memory, the disk drives, the keyboard and the screen of the Apple. Only one of the two processors runs at a time, and each one starts the other.

## How to enable it

### In the config editor

1. Open **+** or **Edit…** from System Select.
2. Click a slot from 1 to 7 and pick **Z-80 SoftCard**. Slot 4 is the usual one.
3. Save and launch.

On a IIgs, open the Control Panel and set the slot of the card to **Your Card**.

### In a `.gs2` file

```toml
[[cards]]
slot = 4
card = "softcard"
```

## Speed

The original card runs its Z80 at **2 MHz**. Choose **Settings → Z-80 SoftCard** for **4 MHz** or **7 MHz**. The change applies at once, and the machine keeps it. In a `.gs2` file:

```toml
[[cards]]
slot = 4
card = "softcard"
speed = "7mhz"
```

The Z80 uses the memory of the Apple through the 1 MHz bus at each speed. At 2 MHz its clock fits the bus and it never waits. At 4 and 7 MHz it waits only when it needs the bus, and its work inside the processor is faster. A BASIC program that draws a curve takes 1:56 at 2 MHz, 1:40 at 4 MHz and 1:04 at 7 MHz.

These are the speeds of a machine at 1 MHz. On a II, II+ or //e, **F9** changes the speed of the whole machine, and the Z80 follows it. On a IIgs, the slots always have the 1 MHz bus.

4 and 7 MHz work as the Turbo mode of a present-day card, the [GGLabs GZ/80](https://gglabs.us/node/2098). In these modes a real card gives the 6502 no refresh cycles, so it needs a 65C02 or a 65816. GSSquared accepts each speed on each machine.

## Using it

Boot a CP/M disk for the SoftCard from a Disk II in slot 6. On a II or II+, 56K and 60K versions of CP/M need a language card in slot 0. A 44K version runs without one.

GSSquared does not come with a CP/M disk. The four switches on the card are in the **off** position, which is what CP/M expects.

## Debugger

While the Z80 has the bus, each step of the debugger is one Z80 instruction. The `softcard` panel shows the registers and the next instructions. In the Monitor:

| Command | Shows |
| --- | --- |
| `list "softcard" 0100` | The Z80 instructions from an address |
| `dump "softcard" 00/0100.01FF` | The memory at Z80 addresses |
| `watch "softcard" 00/0100.013F` | The same in the Watch pane, live |

The addresses are the ones of the Z80. `E000` to `EFFF` is the I/O of the Apple and shows as `00`, because a read there can change the machine. See [Using the Debugger](UsingTheDebugger.md#card-memory).

## Related

- [Creating Custom System Configs](ConfigEditor.md)
- [Writing Config Files Manually](ConfigFiles.md)
