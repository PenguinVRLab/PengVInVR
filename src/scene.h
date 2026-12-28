// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_SCENE_H
#define PVVR_SCENE_H

#include "hands.h"
#include "hk_gltf.h"
#include "own_hands.h"

typedef struct {
    hands_show show;
    bool seen[2];
    hk_pose hand[2];
    float squeeze[2], trigger[2];
    float head[3], turn[4];
    float tangent, shape;
    const hk_hand_asset *glove[2];
    const hand_shape *behind[2];
    hands_reload_state reload;
    hands_click_state click;
    int64_t now;
} scene_moment;

#define SCENE_VERTICES 26000u
#define SCENE_INDICES 120000u
#define SCENE_PARTS 40

typedef struct {
    uint32_t first_vertex, first_index, indices;
    float alpha, glow, gain;
    bool hides;
    bool front;
} scene_part;

typedef struct {
    hk_vertex *vertices;
    uint32_t *indices;
    uint32_t vertex_count, index_count;
    int count;
    scene_part parts[SCENE_PARTS];
    bool full;
    bool carries;
    float carried_at[3];
} scene;

typedef enum {
    IN_THE_FIST,
    AT_THE_OPENING,
    ON_THE_SLIDE,
} scene_spot;
hk_pose scene_place(scene_spot spot, const hk_pose *hand);

void scene_build(const scene_moment *m, scene *to);

bool scene_in_view(const scene_moment *m, const float place[3]);

bool scene_glove_fits(const hk_hand_asset *glove, int side, scene *room);

#endif
