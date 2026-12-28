// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_AIM_H
#define PVVR_AIM_H

#include "head.h"
#include "pengvin_mod.h"

#include <stdbool.h>
#include <stdint.h>

void aim_start(void);
void aim_tick(double dt);
bool aim_hand(bool player_ready);

bool aim_body(float *yaw, bool *aims);
bool aim_turns_body(void);

void aim_camera(head_view *v, const float base[], const float look[], bool stepping);
bool aim_mark(const float written[], const float look[], float fov, float mark[2]);

void aim_pad(uint32_t slot, pengvin_pad_t *pad);

bool aim_there(void);
bool aim_wanted(void);

#endif
