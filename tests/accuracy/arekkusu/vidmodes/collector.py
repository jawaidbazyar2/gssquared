"""Read the Applesoft verdicts on VidModes_260421, including partial runs."""
import re

from accuracy.arekkusu.memstate.run import lines, program

BEAM = {
    f"{hz.lower()}-{pos}": f"TEST C02E:{hz:<4} C02F@{x:<2} {label}..."
    for hz in ("NTSC", "PAL")
    for pos, x, label in (("active", 56, "ACTIVE"), ("right", 3, "R BORD"), ("left", 22, "L BORD"))
}
BEAM.update(sequence="TEST C02F:SEQUENCING...", alignment="TEST C019:ALIGNMENTS...")
IRQ = dict(softswitches=" C047:", counters="TESTING COUNTERS...", interact="TESTING INTERACT...",
           scb="TESTING SCB IRQS...", vbl="TESTING VBL IRQS...", qtr="TESTING QTR IRQS...",
           sec="TESTING SEC IRQS...")


def decode(rows, irq):
    labels, column = (IRQ, 23) if irq else (BEAM, 34)
    for name, prefix in labels.items():
        for row in rows:
            if not row.startswith(prefix):
                continue
            verdict = row[column:column+4]
            if verdict not in ("PASS", "FAIL"):
                continue
            evidence = dict(line=row.rstrip())
            if irq and verdict == "FAIL":
                # Applesoft FLASH displays digits using character codes $70–79.
                suffix = "".join(chr(ord(c)-64) if ord(c) >= 96 else c for c in row[28:32])
                if not re.fullmatch("[0-9A-F]@[0-9A-F]{2}", suffix):
                    continue  # The guest is still printing the diagnostic.
                evidence["detail"] = suffix
            yield name, verdict, evidence
            break


def run(ctx):
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40

    irq = ctx.manifest["id"] == "irqtest"
    key, title, entry = (("A", "IRQTEST", "4cec6608782c57c0") if irq else
                         ("6", "BEAMPOS", "4c8863082075632c"))
    required = ctx.manifest["checks"]
    seen = set()
    with program(ctx, key, title, vidmodes=True) as c:
        def terminal():
            video = c.video_text(page=1, mode=VIDEO_MODE_TEXT40)
            rows = lines(video)
            for name, verdict, details in decode(rows, irq):
                if name in seen or name not in required:
                    continue
                if not seen and c.read_mem(MEM_MAIN, 0x6000, 8).hex() != entry:
                    raise ValueError(f"unexpected {title}.B entry")
                ctx.observe(name, verdict, **details)
                seen.add(name)
            if any(row.startswith("]") for row in rows):
                ctx.event("text-screen", columns=40, rows=rows, raw=video.chars.hex())
                missing = required.keys() - seen
                if missing:
                    raise ValueError(f"{title} missing verdicts: {sorted(missing)}")
                return True

        ctx.wait_for(terminal, f"{title} BASIC prompt", interval=0.2)
