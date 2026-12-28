// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_OWN_HANDS_H
#define PVVR_OWN_HANDS_H

#include "limb.h"

#include <stdbool.h>

#define HAND_NUMBERS 7

typedef struct {
    unsigned fingers;
    float finger[FINGERS][FINGER_JOINTS + 1][3];
} hand_shape;
#define TO_FIST 0.085f
#define OUT_OF_PALM 0.025f

void own_hands_start(void);
void own_hands_tick(double dt, bool player_ready);

void own_hands_camera(const float written[], const float look[], const float picture[4]);
unsigned own_hands_shown(float seen[2][HAND_NUMBERS]);

bool own_hands_in_world(const float from_head[3], float world[3]);
bool own_hands_shape(int side, hand_shape *shape);

#endif
