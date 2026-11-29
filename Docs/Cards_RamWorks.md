# RamWorks

RamWorks is an Applied Engineering-style **auxiliary memory** card for the Apple //e. It replaces the 64K on the auxiliary slot with **8 MB** (128 banks of 64K). Software that knows the card can use the extra banks as a RAM disk. The picture on screen always comes from the first auxiliary bank.

It is **not** the Apple II Memory Expansion Card (“Slinky”). Slinky is a different card, in slots 1–7, with its own address registers. You can install both.

## How to enable it

### In the config editor

1. Open **+** or **Edit…** from System Select.
2. Set the platform to **Apple //e**, **Enhanced //e**, or **//e 65816**.
3. Click the **Aux** slot (slot 0 on a //e — the editor labels it Aux) and pick **RamWorks**.
4. Save and launch.

The card is always 8 MB. There is no size picker.

RamWorks is not offered on II, II+, or IIgs. Those machines do not have a //e auxiliary slot.

### In a `.gs2` file

```toml
[[cards]]
slot = 0
card = "ramworks"
```

## Using it

Boot software that expects RamWorks (or a compatible AE auxiliary card) and writes the bank number to `$C073`. Bank 0 is the ordinary 64K auxiliary memory the //e already has; banks 1–127 are the extra RAM.

GSSquared always maps **video** from bank 0, matching the real card: changing the bank does not change what you see on the composite/RGB screen. Programs that draw 80-column or double-hi-res keep the bank at 0 while they draw.

## Appletini slot 7

On the Apple //e and enhanced //e, the slot-7 Appletini supplies the F1.3.11
16 MB memory configuration when the machine has neither a separate RamWorks
card nor a Slinky card. This gives 256 physical banks of 64 KiB. MAIN uses
the first bank. The remaining 255 banks are AUX 0 through AUX 254.

Write a logical AUX bank number to `$C071` or `$C073`. Writing `$FF` keeps
the current bank. Reset selects AUX 0. The video scanner always reads base AUX.

Slot 7 also implements SmartPort copy/fill API 1.0. Call STATUS on unit 0,
selector `$80`, for the 32-byte `AMEM` capability block. Its highest AUX bank
is 254. CONTROL on the same unit and selector executes up to 16 copy/fill
descriptors covering `$0200` through `$BFFF` in each bank. The addresses are
physical and the selected CPU bank stays in place. Set the PRIVATE flag for
writes to MAIN or base AUX. With the Appletini expansion disabled on the //e,
MAIN and base AUX remain available and extended-AUX requests return `$60`.

## Related

- [Creating Custom System Configs](ConfigEditor.md)
- [Writing Config Files Manually](ConfigFiles.md)
- Slinky-style expansion is a separate `mem_expansion` card in slots 1–7
