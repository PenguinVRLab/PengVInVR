// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_AIM_CORE_H
#define PVVR_AIM_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define AIM_LOST 1.4f
#define AIM_FOUND 1.2f

typedef enum { AIM_OFF, AIM_ON, AIM_BACK, AIM_ALONG } aim_mode;

typedef struct {
    aim_mode mode;
    float view;
    float rest;
    float weight;
    float back_for;
    float body;
} aim_state;

typedef struct {
    float dt;
    float yaw, pitch;
    bool hand;
    bool points;
    float hand_yaw, hand_pitch;
    float head_yaw, head_pitch;
    float own;
    bool along;
    float edge;
} aim_in;

typedef struct {
    bool steers;
    float x, y;
    float off;
    float yaw, pitch;
} aim_out;

#define AIM_PLACES 6
typedef struct {
    float yaw[AIM_PLACES], pitch[AIM_PLACES];
    unsigned count;
    float astray;
    float behind;
} aim_follow;
bool aim_follows(aim_follow *f, float dt, float yaw, float pitch);
void aim_sent(aim_follow *f, float yaw, float pitch);

void aim_step(aim_state *s, const aim_in *in, aim_out *out);
float aim_turn(const aim_state *s, float yaw);
float aim_wrap(float angle);

bool aim_points(const float barrel[3], float tan_v, float shape, bool was, float at[2]);
void aim_place(const float camera[], const float way[3], float tan_v, float shape, float at[2]);

void aim_draw(uint8_t *const picture[], int pictures, uint8_t *interface, uint32_t width, uint32_t height, const float at[2]);

#endif
