// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The reload's things painted into the game's own picture, in first person. The headset's
// thread only; no graphics card and no runtime has a part in it.
#ifndef PVVR_PAINT_H
#define PVVR_PAINT_H

#include "head.h"
#include "scene.h"

// Magazine, words and the rest over a picture (RGBA, sRGB, the top row first) that head_picture_of knows. True: they are in it, or
// there was nothing to show, and nothing is to be laid over that picture. False: somebody else has to show them.
bool paint_things(const game_picture *p, uint8_t *rgba, uint32_t width, uint32_t height);

// A scene as it is seen from `eye`; tangent: of half the angle from top to bottom. The same as draw.c makes of it on the card.
void paint_scene(const scene *s, const hk_pose *eye, float tangent, uint8_t *rgba, uint32_t width, uint32_t height);

#endif
