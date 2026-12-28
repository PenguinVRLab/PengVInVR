#!/usr/bin/env bash
# Copyright 2026, Patrick Carey
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the glasses' own service: Monado with the vendored PenguinLens driver (third_party/penguinlens), for the
# module's folder. Its socket is its own (pengvin-vr/comp_ipc), so it never meets another program's Monado.
#
#   glasses/build.sh WORK OUT     WORK keeps Monado's source and the build; OUT becomes the "glasses" folder
#
# OUT/licences gets the notices of everything else that is compiled into the programs (glasses/notices.py finds it).
#
# Build it on the oldest system it must run on. Needs git, cmake, ninja, python3, a C and C++ compiler, glslang and the
# headers of Vulkan, Eigen 3, libusb, libudev, X11 (xcb, randr), Wayland and its protocols, libdrm, GL and EGL.
set -euo pipefail

MONADO_URL=https://gitlab.freedesktop.org/monado/monado.git
MONADO=ded98428a572b264eaea6917895c85f7d131bcbe # what PenguinLens 1.0.0 was made and tested for

here=$(cd "$(dirname "$0")/.." && pwd)
work=$(mkdir -p "$1" && cd "$1" && pwd)
out=$(mkdir -p "$2" && cd "$2" && pwd)

if [ "$(git -C "$work/monado" rev-parse HEAD 2>/dev/null)" != "$MONADO" ]; then
    rm -rf "$work/monado"
    git init -q "$work/monado"
    git -C "$work/monado" fetch -q --depth 1 "$MONADO_URL" "$MONADO"
    git -C "$work/monado" checkout -q FETCH_HEAD
fi
python3 "$here/third_party/penguinlens/monado/apply-to-monado.py" --drivers rayneo "$work/monado"

cmake -S "$work/monado" -B "$work/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$work/install" -DCMAKE_INSTALL_LIBDIR=lib \
    -DXRT_FEATURE_SERVICE=ON -DXRT_BUILD_DRIVER_PENGUIN_RAYNEO=ON -DXRT_BUILD_DRIVER_SIMULATED=ON \
    -DXRT_HAVE_OPENCV=OFF -DXRT_HAVE_GST=OFF -DXRT_HAVE_SYSTEM_CJSON=OFF \
    -DXRT_IPC_MSG_SOCK_FILENAME=pengvin-vr/comp_ipc -DXRT_IPC_SERVICE_PID_FILENAME=pengvin-vr/service.pid \
    -DXRT_INSTALL_SYSTEMD_UNIT_FILES=OFF -DXRT_BUILD_SAMPLES=OFF -DBUILD_TESTING=OFF
ninja -C "$work/build" install

# The notices first: when one is missing this stops, and then the folder holds no program without its notice.
rm -rf "$out/bin" "$out/lib" "$out/licences"
python3 "$here/glasses/notices.py" "$work/monado" "$work/build" "$out" monado-service penguinlens-2d libopenxr_monado.so

mkdir -p "$out/bin" "$out/lib"
install -s -m755 "$work/install/bin/monado-service" "$work/install/bin/penguinlens-2d" "$out/bin/"
install -s -m755 "$work/install/lib/libopenxr_monado.so" "$out/lib/"
install -m644 "$work/monado/LICENSE" "$out/MONADO-LICENSE"
install -m644 "$here/third_party/penguinlens/LICENSE" "$out/PENGUINLENS-LICENSE"
