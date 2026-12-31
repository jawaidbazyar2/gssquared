"""Resume a stock NTSC 8-bit machine for complete frames before live capture."""


def resume_scanout(ctx, client, breakpoints):
    for bp in breakpoints:
        client.bp_clear(bp)

    def cycles():
        return int.from_bytes(client.get_regs()[:8], "little")

    target = cycles() + 3 * 65 * 262
    client.continue_()
    ctx.wait_for(lambda: cycles() >= target, "NTSC live scanout", interval=0.02)


def capture_scanner(ctx, client, name):
    """Save the undimmed raster at this stop, preserving the debugger settings."""
    previous = client.get_scanner()
    client.set_scanner(True, dimming=False)
    try:
        ctx.screenshot("scanner-" + name)
    finally:
        client.set_scanner(previous.enabled, dimming=previous.dimming)
