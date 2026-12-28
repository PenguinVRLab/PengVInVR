// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_LIMB_H
#define PVVR_LIMB_H

#include <stdbool.h>

enum { UPPER, FORE, HAND, LIMB_BONES };

typedef struct {
    float at[3], turn[4];
    float hangs[4];
} limb_bone;

typedef struct {
    limb_bone bone[LIMB_BONES];
    float to[3], turn[4];
    float elbow[3];
    float weight;
    float longest;
} limb_wish;

bool limb_solve(const limb_wish *w, float turns[LIMB_BONES][4], float shift[LIMB_BONES][3], float *reach);

enum { THUMB, INDEX, MIDDLE, RING, LITTLE, FINGERS };
#define FINGER_JOINTS 3
typedef struct {
    int count;
    float at[FINGER_JOINTS][3], turn[FINGER_JOINTS][4];
    float hangs[FINGER_JOINTS][4];
} finger_bones;
void finger_ways(int finger, bool right, float closed, float around, float ways[FINGER_JOINTS][3]);
bool finger_solve(const finger_bones *f, int finger, const float ways[FINGER_JOINTS][3], float weight, float turns[FINGER_JOINTS][4], float points[FINGER_JOINTS + 1][3]);

void turn_times(const float a[4], const float b[4], float out[4]);
void turn_back(const float a[4], float out[4]);
void turn_vector(const float q[4], const float v[3], float out[3]);
void turn_between(const float a[4], const float b[4], float t, float out[4]);
void turn_of_axes(const float x[3], const float y[3], const float z[3], float out[4]);
bool turn_of_two(const float first[3], const float second[3], float out[4]);

#endif
