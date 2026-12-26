"""Stock-emulator followups to the private floppy survey."""
import hashlib
import os
import time


def await_text(ctx, c, *needles):
    from gs2debug import ProtocolError

    def ready():
        try:
            video = c.video_text()
        except ProtocolError:
            return False  # The guest may still be in graphics mode.
        text = "".join(chr(v & 127) for v in video.chars)
        return all(n in text for n in needles)
    ctx.wait_for(ready, " + ".join(needles), interval=0.2)
    ctx.event("text-found", phrases=list(needles))


def swap(ctx, c):
    ctx.screenshot("before-swap")
    for action in ("unmount", "mount"):
        result = c.unmount(6, 0) if action == "unmount" else c.mount(6, 0, str(ctx.inputs["second"]))
        ctx.event(action, slot=6, unit=0, result=result)
        if result != 0:
            raise ValueError(f"disk {action} failed: {result}")
    c.tap_key(40)  # Return


def drive(c):
    # Docs/DebugProtocol.md, Disk II STATE_GET v1, drive zero.
    data = c.state_get(9)
    if len(data) != 60 or int.from_bytes(data[:4], "little") != 1:
        raise ValueError("unknown Disk II state format")
    return dict(cycles=int.from_bytes(data[20:28], "little"), motor=data[5],
                track=int.from_bytes(data[28:30], "little", signed=True) / 4, mounted=data[38])


def benchmark(ctx, c):
    previous, peak, first_off = None, 0, None
    while True:
        state = drive(c)
        if not state["mounted"]:
            raise ValueError("Disk II drive 1 has no media")
        peak = max(peak, state["track"])
        if previous and previous["motor"] and not state["motor"]:
            ctx.event("motor-off", prior_cycles=previous["cycles"], cycles=state["cycles"])
            if first_off is None:
                first_off = state["cycles"]
        if state["cycles"] >= 24_000_000:
            ctx.event("benchmark", first_off=first_off, peak_track=peak, last_cycles=state["cycles"])
            return
        previous = state
        time.sleep(min(0.1, ctx.remaining()))


def wings(ctx, c):
    # Anchor the follow.py schedule to guest cycles so slower hosts do
    # not swap side A during an active read. Screens still need review.
    def sample(label, target, idle=False):
        def ready():
            state = drive(c)
            if state["cycles"] >= target and (not idle or not state["motor"]):
                return state
        state = ctx.wait_for(ready, f"Wings of Fury {label}", interval=0.1)
        ctx.event("drive", name=label, **state)
        return state["cycles"]

    intro = sample("intro", 26_500_000)
    ctx.screenshot("intro")
    c.tap_key(44)  # Space
    change = sample("before-swap", intro + 10_400_000, idle=True)
    swap(ctx, c)
    side_b = sample("side-b", change + 18_700_000)
    ctx.screenshot("side-b")
    sample("result", side_b + 15_400_000)


def secondary(ctx, c, scenario):
    if scenario == "wings":
        wings(ctx, c)
    elif scenario == "border":
        await_text(ctx, c, "Insert Side 2", "Press [RETURN]")
        swap(ctx, c)
        await_text(ctx, c, "BORDER ZONE", "Which chapter would you like to play")
        ctx.screenshot("chapters")
        c.tap_key(30)  # 1
        await_text(ctx, c, "Your Compartment")
        ctx.observe("chapter", "Your Compartment")
    else:
        await_text(ctx, c, "DOS VERSION 3.3", "]")
        ctx.screenshot("dos33")
        c.paste_text("BRUN BOOT13\r")
        await_text(ctx, c, "SLOT TO BOOT FROM")
        swap(ctx, c)
        await_text(ctx, c, "MASTER DISKETTE VERSION 3.2", ">")
        ctx.observe("prompt", "DOS 3.2")


def protection(ctx, c, scenario):
    from gs2debug import MEM_MAIN
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    flux = scenario == "flux"
    success, failure = (0x08FC, 0x093F) if flux else (0x4635, 0x48A9)
    time.sleep(1.5 if flux else 3)
    bps = {c.bp_set(kind=BP_KIND_EXEC, address=pc): pc for pc in (success, failure)}
    stop = c.wait_stopped(timeout=min(60, ctx.remaining()))
    if stop.reason != STOP_BP_EXEC or bps.get(stop.bp_id) != stop.pc:
        raise ValueError("unexpected protection stop")
    ctx.observe("branch", f"${stop.pc:04X}")
    if flux and stop.pc == success:
        payload = b"".join(c.read_mem(MEM_MAIN, i, 512) for i in range(0x2000, 0x5C00, 512))
        if len(payload) != 15360:
            raise ValueError("truncated ProDOS readback")
        ctx.observe("payload", hashlib.sha256(payload).hexdigest(), length=len(payload))
    elif flux:
        ctx.unresolved("payload", "SKIP", "loader failed before payload entry")
    else:
        ctx.event("latch", samples=c.read_mem(MEM_MAIN, 0x415B, 10).hex(),
                  count=c.read_mem(MEM_MAIN, 0x4165, 1)[0])
    ctx.screenshot("branch")
    c.bp_clear_all()
    c.continue_()
    if flux and stop.pc == success:
        await_text(ctx, c, "PRODOS USER'S DISK")
        ctx.observe("menu", "PRODOS USER'S DISK")
    elif flux:
        ctx.unresolved("menu", "SKIP", "loader failed before menu")
    else:
        time.sleep(17)


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    slot = ctx.manifest["slot"]
    model = {2: "apple2e", 3: "apple2e_enh", 5: "apple2gs"}[ctx.platform]
    rom = ctx.build / "resources" / "roms" / model / "main.rom"
    ctx.data["settings"] = dict(slot=slot, renderer="software", video_driver="dummy")
    ctx.event("review", title=ctx.manifest["title"], milestone=ctx.manifest["milestone"])
    with ctx.emulator("-s", f"-ds{slot}d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected guest profile")
        scenario = ctx.manifest["scenario"]
        if scenario in ("flux", "beach"):
            protection(ctx, c, scenario)
        elif scenario == "bench":
            benchmark(ctx, c)
        elif scenario in ("boot", "iwm"):
            start = time.monotonic()
            schedule = (8, 24, 48, 65, 78, 90) if slot == 5 else (8, 24, 48)
            if scenario == "iwm":
                schedule = (15, 37)
            # Keep the wall-clock samples and add guest-time checkpoints
            # beyond the two original lab menu captures (183M and 193M).
            extended = slot == 5 and scenario == "boot"
            for t in schedule:
                time.sleep(max(0, start + t - time.monotonic()))
                name = "result" if t == schedule[-1] and not extended else f"at-{t}s"
                ctx.event("sample", name=name, elapsed=time.monotonic()-start,
                          cycles=int.from_bytes(c.get_regs()[:8], "little"))
                if name != "result":
                    ctx.screenshot(name)
            if extended:
                ctx.data["settings"]["intro_key"] = "space-after-210m"
                for target in (210, 240, 270):
                    def checkpoint():
                        cycles = int.from_bytes(c.get_regs()[:8], "little")
                        return cycles if cycles >= target * 1_000_000 else None
                    cycles = ctx.wait_for(checkpoint, f"{target}M guest cycles", interval=.2)
                    name = "result" if target == 270 else f"cycles-{target}m"
                    ctx.event("sample", name=name, elapsed=time.monotonic()-start, cycles=cycles)
                    if name != "result":
                        ctx.screenshot(name)
                    if target == 210:
                        ctx.event("intro", action_key="Space", cycles=cycles)
                        c.tap_key(44, hold_s=.1)
        else:
            secondary(ctx, c, scenario)
