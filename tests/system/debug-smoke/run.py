"""Exercise a fresh emulator through the debug protocol."""
import sys
from pathlib import Path


def collect(ctx):
    machine = {3: "apple2e_enh", 5: "apple2gs"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator(rom=rom) as client:
        status = client.get_status()
        ctx.observe("platform", status.platform_id == ctx.platform,
                    requested=ctx.platform, observed=status.platform_id)
        client.ping()
        ctx.observe("ping", True, protocol=ctx.hello.version)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-smoke", *sys.argv[1:]]))
