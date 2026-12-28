// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_VIEW_H
#define PVVR_VIEW_H

#include <stdbool.h>

void view_part(const float turn[4], float part, float out[4]);
void view_rotate(const float turn[4], const float v[3], float out[3]);
void view_turn(float camera[], const float turn[4]);
void view_level(float camera[], float part);
float view_widen(float degrees, float ratio);
#define VIEW_EASE_NS 150000000
float view_ease(float *done, long long passed_ns);
typedef struct {
    float value, from, to, done;
} glide;
void view_glide(glide *g, float to, long long passed_ns);

#endif
