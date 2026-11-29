#!/usr/bin/env bash
# Compare voiced and fricative SSI-263 output with Appletini RTL.
# Usage: bash scripts/compare_phasor_speech.sh /path/to/appletini-one
set -euo pipefail

firmware=${1:?Supply a local appletini-one repository}
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/build/phasor-speech-reference"
revision=d4d0499da647179f7d21fbefcfe12c1ac0d9cf19
mkdir -p "$out"

# Read blobs from the reference revision without changing either checkout.
modules=(ssi263_formant_pkg sc01a_digital_core ssi263_formant_backend ssi263_bus_wrapper)
rtl=()
for module in "${modules[@]}"; do
    git -C "$firmware" show "$revision:hdl/apple/$module.sv" > "$out/$module.sv"
    rtl+=("$module.sv")
done

cd "$out"
verilator --cc --exe --build -O3 -Wno-fatal \
    --top-module ssi263_bus_wrapper "${rtl[@]}" \
    -CFLAGS "-DVL_TIME_CONTEXT -std=c++17" \
    ../../src/devices/mockingboard/SSI263.cpp ../../apps/mbtest/ssi263_rtl.cpp
./obj_dir/Vssi263_bus_wrapper
