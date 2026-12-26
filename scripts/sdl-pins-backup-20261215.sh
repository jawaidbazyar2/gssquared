#!/bin/sh
# SDL submodule pins from before the 3.4 update, saved 2026-12-15.
# Restore the working trees (no commit) by running this from anywhere:
#   sh scripts/sdl-pins-backup-20261215.sh
#
# vendored/SDL       536126fdcf6b507074f9a9240c0630e748658e1f  release-3.2.6-754-g536126fdc  2025-07-13
# vendored/SDL_image 0891a7f1d4f8ee5c7336a102713a2ceee03db357  release-3.2.4-14-g0891a7f1   2025-04-15
# vendored/SDL_ttf   b9e7e9381bc8a3e816de8a2b2b76b0749238e69a  release-3.2.0-41-gb9e7e93    2025-05-20
# vendored/SDL_net   92022dc5f604b435e346cf6d56cd80cf05271815  release-2.2.0-228-g92022dc   2026-01-21
#
# fmt and libslirp were not moved.

set -eu
cd "$(dirname "$0")/.."

git -C vendored/SDL checkout --detach 536126fdcf6b507074f9a9240c0630e748658e1f
git -C vendored/SDL_image checkout --detach 0891a7f1d4f8ee5c7336a102713a2ceee03db357
git -C vendored/SDL_ttf checkout --detach b9e7e9381bc8a3e816de8a2b2b76b0749238e69a
git -C vendored/SDL_net checkout --detach 92022dc5f604b435e346cf6d56cd80cf05271815

# Nested checkouts (libpng, freetype, …) follow the gitlink recorded by the
# SDL_image / SDL_ttf commit above.
git -C vendored/SDL_image submodule update --init --checkout
git -C vendored/SDL_ttf submodule update --init --checkout

git submodule status vendored/SDL vendored/SDL_image vendored/SDL_ttf vendored/SDL_net
