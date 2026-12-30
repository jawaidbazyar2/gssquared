#!/usr/bin/env bash
# Compare SSI-263 speech and stereo mixing with the Appletini F1.3.11 release.
# Usage: bash scripts/compare_phasor_speech.sh /path/to/appletini-one
set -euo pipefail

firmware=${1:?Supply a local appletini-one repository}
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/build/phasor-speech-reference"
revision=d225b7512e7b1fdf7162a1d90a55e4ef2927ad9d # F1.3.11
mkdir -p "$out"

# Read blobs from the reference revision without changing either checkout.
modules=(ssi263_parameter_rom ssi263_native_controller ssi263_native_pitch
         ssi263_native_source ssi263_native_tract ssi263_native_engine
         ssi263_response_timing ssi263_bus_wrapper)
rtl=()
for module in "${modules[@]}"; do
    git -C "$firmware" show "$revision:hdl/apple/$module.sv" > "$out/$module.sv"
    rtl+=("$module.sv")
done
for file in ssi263_sc02_rom.mem ssi263_stereo_mixer.sv mockingboard_audio_mix.sv; do
    git -C "$firmware" show "$revision:hdl/apple/$file" > "$out/$file"
done

cd "$out"
verilator --cc --exe --build -j 4 -O3 -Wno-fatal --Mdir obj_voice \
    --top-module ssi263_bus_wrapper "${rtl[@]}" \
    -CFLAGS "-DVL_TIME_CONTEXT -std=c++17" \
    ../../src/devices/mockingboard/SSI263.cpp ../../tests/harnesses/mbtest/ssi263_rtl.cpp
./obj_voice/Vssi263_bus_wrapper

verilator --cc --exe --build -j 4 -O3 -Wno-fatal --Mdir obj_mixer \
    --top-module ssi263_stereo_mixer ssi263_stereo_mixer.sv \
    -CFLAGS "-DVL_TIME_CONTEXT -std=c++17" ../../tests/harnesses/mbtest/phasor_mixer_rtl.cpp
./obj_mixer/Vssi263_stereo_mixer

verilator --cc --exe --build -j 4 -O3 -Wno-fatal --Mdir obj_output \
    --top-module mockingboard_audio_mix mockingboard_audio_mix.sv \
    -CFLAGS "-DVL_TIME_CONTEXT -std=c++17" ../../tests/harnesses/mbtest/phasor_output_rtl.cpp
./obj_output/Vmockingboard_audio_mix
