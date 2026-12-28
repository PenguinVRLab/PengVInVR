#!/bin/sh
# Copyright 2026, Patrick Carey
# SPDX-License-Identifier: GPL-3.0-or-later
# Writes src/shaders.h from the two shaders. With "check": writes nothing, and fails unless the file is what they give and
# spirv-val takes it. Needs glslc (shaderc) and spirv-val.
set -e
here=$(dirname "$0")
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
{
    echo '// Written by src/shaders/make.sh from the shaders beside it. Do not edit.'
    for kind in vert frag; do
        glslc -O --target-env=vulkan1.1 "$here/hands.$kind" -o "$work/$kind.spv"
        spirv-val --target-env vulkan1.1 "$work/$kind.spv"
        echo "static const uint32_t HANDS_$(echo $kind | tr a-z A-Z)[] = {"
        glslc -O --target-env=vulkan1.1 -mfmt=num "$here/hands.$kind" -o - | tr -d ' \n' | sed 's/,$//' | tr ',' '\n' |
            paste -sd ',,,,,,,,,\n' | sed 's/^/    /; s/$/,/; s/,,*$/,/'
        echo '};'
    done
} > "$work/shaders.h"
if [ "$1" = check ]; then
    cmp "$work/shaders.h" "$here/../shaders.h"
    echo "shaders: src/shaders.h is what the sources give, and valid"
else
    cp "$work/shaders.h" "$here/../shaders.h"
fi
