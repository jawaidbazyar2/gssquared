# Apple IIx 65816X

The [Apple IIx platform](../../../Docs/SystemConfigTOML.md) selects
`iix::gs2::create65816X` through [factory.hpp](factory.hpp). It uses the
IIgs mapper, clock and debugger. The other IIgs platforms keep their
existing 65816. The public factory works with C++17. CMake compiles the
`iix_gs2` library with C++20.

Native builds include this core by default. Set `-DGS2_ENABLE_IIX=OFF` to
omit it. From a configured GSSquared checkout, run

```sh
cmake --build build --target GSSquared cpu816test cpu816xtest --parallel
ctest --test-dir build -R 'cpu_65816' --output-on-failure
./build/GSSquared -p 7
```

`cpu816test 65816x` runs the bundled SNES instruction suite.
`cpu816xtest` checks CPUID, translation and both block move directions
through the batch interface. The IIx timing model transfers two bytes
per guest clock for warm, independent RAM pairs. I/O uses byte accesses.

## Updating the core

This directory is a self-contained copy of the native AppleIIx emulator
core. Changes in another checkout have no effect on a GSSquared build.
The eight implementation files come from the AppleIIx project's `gs2/`
directory. [iix.hpp](iix.hpp) contains the shared types from its
`src/iix.hpp`, omitting the reference CPU, MMU and test RAM.

[timing.hpp](timing.hpp) is the generated control store consumed by
[schedule.hpp](schedule.hpp). When importing a microcode change, run
`python3 tools/microcode.py` in the AppleIIx project and copy
`build/rom/timing.hpp` here with the matching implementation. Normal
GSSquared builds use the checked-in header directly.
