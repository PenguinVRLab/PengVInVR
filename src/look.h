// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_LOOK_H
#define PVVR_LOOK_H

#include <stdbool.h>
#include <stdint.h>

typedef bool (*look_wish)(float *to_yaw, float *to_pitch);

bool look_start(look_wish wish);
unsigned look_turns(void);

void look_camera(float yaw, float pitch);
void look_again(void);
bool look_next(void);
void look_tell(void);

#endif
