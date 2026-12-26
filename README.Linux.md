# GSSquared on Linux

Tested on:

* Ubuntu 22.04, clang 14
* Ubuntu 24.04, clang 18

Build steps are in the [Linux section of the README](README.md#linux).

## Packages

Ubuntu / Debian:

```
sudo apt install build-essential clang cmake git pkg-config file \
    libcurl4-openssl-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
    libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
    libwayland-dev libdecor-0-dev \
    libgl1-mesa-dev libgles2-mesa-dev libegl1-mesa-dev \
    libdbus-1-dev libibus-1.0-dev libudev-dev
```

Fedora:

```
sudo dnf install gcc-c++ clang cmake git pkgconf file \
    libcurl-devel \
    alsa-lib-devel pulseaudio-libs-devel pipewire-devel \
    libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXfixes-devel \
    libXi-devel libXScrnSaver-devel libXtst-devel libxkbcommon-devel \
    wayland-devel libdecor-devel \
    mesa-libGL-devel mesa-libGLES-devel mesa-libEGL-devel \
    dbus-devel ibus-devel systemd-devel
```

ImGui is included in the source tree; the system `libimgui-dev` package is not needed.

## SDL features that go missing quietly

SDL is built from the copy in `vendored/`, and it leaves out any feature whose development package is missing. The build still succeeds. CMake checks the ones that matter most and tells you which package to install:

* **libdecor** (`libdecor-0-dev`): without it, windows have no title bar or border on GNOME and other Wayland desktops. A Release build stops with an error if it is missing (override with `-DGS2_ALLOW_MISSING_LIBDECOR=ON`).
* **libudev** (`libudev-dev`): without it, gamepad and joystick detection and hot-plugging are less reliable. Warning only.
* **PipeWire** (`libpipewire-0.3-dev`): without it, audio goes through PipeWire's PulseAudio layer. Warning only.

After installing a missing package, delete `build/CMakeCache.txt` and configure again; SDL caches some of these checks.
