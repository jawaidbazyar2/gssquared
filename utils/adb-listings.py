"""Build the standalone M740 decoder and verify or refresh both ADB listings."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def verify(image, listing, base, handler):
    data = image.read_bytes()
    rebuilt = bytearray()
    instructions = set()
    for line in listing.splitlines():
        if not line or line.startswith(";") or line.endswith(":"):
            continue
        pc = int(line[:4], 16)
        if pc != base + len(rebuilt):
            raise ValueError(f"{image.name}: address discontinuity at {pc:04X}")
        rebuilt.extend(bytes.fromhex(line[6:30]))
        if not line[30:].startswith("."):
            instructions.add(pc)
    if data != rebuilt:
        raise ValueError(f"{image.name}: listing bytes differ from firmware")
    vectors = handler.to_bytes(2, "little") * 5 + base.to_bytes(2, "little")
    if data[-12:] != vectors or not {base, handler} <= instructions:
        raise ValueError(f"{image.name}: unexpected entry points")
    print(f"{image.name}: {len(data)} bytes verified, {len(instructions)} instructions")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="update the reference listings")
    parser.add_argument("--exe", type=Path, help="use a prebuilt adb-disasm executable")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        exe = args.exe or Path(tmp) / "adb-disasm"
        if not args.exe:
            m740 = ROOT / "src/cpus/m740"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                            "-I", ROOT / "src", ROOT / "utils/adb-disasm.cpp",
                            m740 / "InstructionSet.cpp", m740 / "M740Disassembler.cpp",
                            "-o", exe], check=True)
        for version, base, handler in [("01", 0x1400, 0x14DC), ("03", 0xF000, 0xF13E)]:
            image, = (ROOT / "assets/roms/cards/keyglu").glob(f"rom{version}-adb-*.bin")
            output = ROOT / f"Docs/adb/rom{version}.lst"
            symbols = [output.parent / "m5074x.sym", output.with_suffix(".sym")]
            listing = subprocess.check_output([exe, image, *symbols], text=True)
            verify(image, listing, base, handler)
            if args.write:
                output.write_text(listing)
            elif output.read_text() != listing:
                raise SystemExit(f"{output} differs from generated listing")


if __name__ == "__main__":
    main()
