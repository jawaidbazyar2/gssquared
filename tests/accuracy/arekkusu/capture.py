"""Archive informational MemState screens without interpreting card behavior."""
from accuracy.arekkusu.memstate.run import lines, program

# Menu key and eight stable entry bytes from the corresponding .B file.
PROGRAMS = {
    "switches": ("1", "08782c57c02c52c0"),
    "clrrom": ("3", "4c7b6108782c57c0"),
    "slotrom": ("4", "4c256108782c57c0"),
    "intc8rom": ("5", "4c066108782c57c0"),
}


def capture(ctx, *, vidmodes=False):
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40, VIDEO_MODE_TEXT80

    name = "switches" if vidmodes else ctx.manifest["id"]
    key, entry = PROGRAMS[name]
    wide = ctx.platform in (5, 6) and name in ("slotrom", "intc8rom")
    mode = VIDEO_MODE_TEXT80 if wide else VIDEO_MODE_TEXT40
    with program(ctx, key, name.upper(), vidmodes=vidmodes) as c:
        def terminal():
            video = c.video_text(page=1, mode=mode)
            rows = lines(video)
            if any(row.startswith("]") for row in rows[8:]):
                return video, rows

        video, rows = ctx.wait_for(terminal, f"{name} BASIC prompt", interval=0.25)
        if c.read_mem(MEM_MAIN, 0x6000, 8).hex() != entry:
            raise ValueError(f"unexpected {name}.B entry")
        validate(name, rows, ctx.platform)
        # Keep inverse and flashing attributes for readers of the run record.
        ctx.event("text-screen", columns=video.cols, rows=rows, raw=video.chars.hex())


def validate(name, rows, platform):
    """Require the complete table layout, leaving all sampled values ungraded."""
    gs = platform in (5, 6)
    width = 80 if gs and name in ("slotrom", "intc8rom") else 40
    if len(rows) != 24 or any(len(row) != width for row in rows):
        raise ValueError("incomplete text page")
    if name == "switches":
        if not rows[0].startswith("READING SOFTSWITCHES"):
            raise ValueError("missing SWITCHES header")
        for i, row in enumerate(rows[2:20]):
            if not row.startswith(f"C0{i//2}{'XY'[i%2]}") or any(
                    not row[x:x+2].strip() for x in range(5, 37, 4)):
                raise ValueError("incomplete softswitch table")
        end = 20
    else:
        # STARTUP and the three drivers use different loops for internal ROMs.
        if name == "clrrom":
            labels = ["SLOT", " INT"] + (["BANK"] if gs else [])
            fields = [5, 36]
            header = "CFFF"
        elif name == "slotrom":
            labels = ["SLOT", "INTX"] + (["BANK"] if gs else [])
            fields = [5, 16, 27]
            header = "C800(CFFF)"
        else:
            labels = ["SLOT", "INT3", "INTX"]
            fields = range(5, 40, 5)
            header = "C800"
        expected = []
        for label in labels:
            expected.append(label)
            if name != "clrrom" or label == "SLOT":
                expected.extend(f"   {slot}" for slot in range(2, 8))
        for col in range(0, width, 40):
            if header not in rows[0][col:col+40]:
                raise ValueError("missing ROM table header")
            for n, label in enumerate(expected, 1):
                row = rows[n][col:col+40]
                if row[:4] != label or any(not row[x:x+2].strip() for x in fields):
                    raise ValueError(f"incomplete ROM table at row {n+1}, column {col+1}")
        end = 1 + len(expected)
    if not any(row.startswith("]") for row in rows[end:]):
        raise ValueError("missing BASIC prompt after table")
