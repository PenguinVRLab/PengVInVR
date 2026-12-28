// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_PAINT_H
#define PVVR_PAINT_H

#include "head.h"
#include "scene.h"

bool paint_things(const game_picture *p, uint8_t *rgba, uint32_t width, uint32_t height);

void paint_scene(const scene *s, const hk_pose *eye, float tangent, uint8_t *rgba, uint32_t width, uint32_t height);

#endif
