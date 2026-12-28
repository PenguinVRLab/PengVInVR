// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#include "view.h"
#include "module.h"

#include <camkit/ck_fov.h>
#include <camkit/ck_math.h>
#include <math.h>
#include <string.h>

#define STEEP (60 * CK_PI_F / 180)
#define WIDEST 120.0f

void view_part(const float turn[4], float part, float out[4]) {
    const float sign = turn[3] < 0 ? -1 : 1; // the short way round
    const float length = sqrtf(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2]);
    if (part >= 1 || length < 1e-7f) {
        memcpy(out, turn, 4 * sizeof *out);
        return;
    }
    const float half = atan2f(length, sign * turn[3]) * part, by = sign * sinf(half) / length;
    for (int i = 0; i < 3; i++) out[i] = by * turn[i];
    out[3] = cosf(half);
}

void view_rotate(const float turn[4], const float v[3], float out[3]) {
    const float back[4] = {-turn[0], -turn[1], -turn[2], turn[3]}, pure[4] = {v[0], v[1], v[2], 0};
    float half[4], whole[4];
    ck_quat_mul(turn, pure, half);
    ck_quat_mul(half, back, whole);
    memcpy(out, whole, 3 * sizeof *out);
}

void view_turn(float camera[], const float turn[4]) {
    // The head's own right, forward and up as rows, in the camera's axes: OpenXR's x, -z, y.
    static const float AXES[3][3] = {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}};
    const float rolled[4] = {turn[0], turn[1], turn[2], turn[3]};
    float head[9], game[9], both[9];
    for (int i = 0; i < 3; i++) {
        float axis[3];
        view_rotate(rolled, AXES[i], axis);
        head[3 * i] = axis[0], head[3 * i + 1] = -axis[2], head[3 * i + 2] = axis[1];
        memcpy(game + 3 * i, camera + 4 * i, 3 * sizeof *game);
    }
    ck_mat3_mul(head, game, both);
    for (int i = 0; i < 3; i++) memcpy(camera + 4 * i, both + 3 * i, 3 * sizeof *camera);
}

void view_level(float camera[], float part) {
    const float *forward = camera + 4;
    const float flat = hypotf(forward[0], forward[1]);
    if (flat < 1e-4f) return;
    const float pitch = atan2f(forward[2], flat);
    const float kept = fmaxf(0, (fabsf(pitch) - STEEP) * (CK_PI_F / 2) / (CK_PI_F / 2 - STEEP));
    const float by = (copysignf(kept, pitch) - pitch) * part;
    // All three about the level line to the camera's right, which leaves heading and roll.
    const float right[2] = {forward[1] / flat, -forward[0] / flat}, cosine = cosf(by), sine = sinf(by);
    for (int i = 0; i < 3; i++) {
        float *v = camera + 4 * i;
        const float along = (v[0] * right[0] + v[1] * right[1]) * (1 - cosine);
        const float x = v[0] * cosine + right[1] * v[2] * sine + right[0] * along;
        const float y = v[1] * cosine - right[0] * v[2] * sine + right[1] * along;
        const float z = v[2] * cosine + (right[0] * v[1] - right[1] * v[0]) * sine;
        v[0] = x, v[1] = y, v[2] = z;
    }
}

float view_widen(float degrees, float ratio) {
    const float wider = ck_fov_widen_deg(degrees, ratio);
    if (!isfinite(wider)) return degrees;
    return wider > WIDEST ? fmaxf(WIDEST, fminf(wider, degrees)) : wider;
}

float view_ease(float *done, long long passed_ns) {
    // A long pause is not a jump; 60 ms is a frame of a game at 20 a second, and some.
    *done = fminf(1, *done + (float)fmin((double)passed_ns, 60e6) / VIEW_EASE_NS);
    if (*done > 0.999f) *done = 1; // nine frames of a ninth each are not quite one
    return *done * *done * (3 - 2 * *done);
}

void view_glide(glide *g, float to, long long passed_ns) {
    if (to != g->to) *g = (glide){g->value, g->value, to, 0};
    if (g->done >= 1) return;
    const float way = view_ease(&g->done, passed_ns);
    g->value = g->done >= 1 ? to : g->from + (to - g->from) * way;
}
