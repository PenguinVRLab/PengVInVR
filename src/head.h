// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_HEAD_H
#define PVVR_HEAD_H

#include "own_hands.h"

#include <stdbool.h>
#include <stdint.h>

void head_start(void);
int head_fit_wanted(void);
bool head_tick(double dt, bool player_ready, float game_fov);
void head_probe(bool on);
void head_measure(void);

typedef struct {
    float part;
    float level;
    float turn[4];
    float lean[3];
    float ratio;
} head_view;
void head_now(head_view *v);
void head_apply(const head_view *v, float camera[], float *fov);
void head_fitted(head_view *v, float fov);
void head_drew(float fov, const float *mark);
void head_hands(unsigned which, const float hands[2][HAND_NUMBERS]);
void head_room(float turn[4]);
void head_stepped(void);

unsigned head_frame(void);
void head_saw(unsigned asked, const uint8_t *rgba, uint32_t width, uint32_t height);

float head_tan(void);
float head_shape(void);

int head_ped_aims(void);

bool head_wanted(void);
bool head_mark(unsigned asked, float mark[2]);
bool head_around_wanted(void);
void head_fit(float tangent);
void head_headset(float across);
float head_around(void);
typedef struct {
    float eye[HAND_NUMBERS];
    float tangent;
    unsigned which;
    float hand[2][HAND_NUMBERS];
} game_picture;
bool head_picture_of(unsigned asked, game_picture *p);
typedef struct {
    float turn[4], at[3];
} head_place;
typedef struct {
    head_place place;
    unsigned number, moved, began;
} head_anchor;
bool head_pose(const head_anchor *anchor, const head_place *head, bool at_known);
void head_picture(uint32_t width, uint32_t height);
bool head_screen(unsigned asked, const head_anchor *anchor, const head_place *head, float away, float shape, head_place *eye,
                 float *wide);

#endif
