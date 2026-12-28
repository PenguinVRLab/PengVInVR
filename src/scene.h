// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// What is drawn in the headset at one moment, as triangles in the room: hands, gun, ammunition and where it goes. It knows
// nothing of OpenXR or Vulkan. The headset's thread only.
#ifndef PVVR_SCENE_H
#define PVVR_SCENE_H

#include "hands.h"
#include "hk_gltf.h"
#include "own_hands.h"

typedef struct {
    hands_show show;
    bool seen[2]; // left, right
    hk_pose hand[2]; // OpenXR's grip pose
    float squeeze[2], trigger[2];
    float head[3], turn[4]; // between the eyes, and the way they look
    float tangent, shape;   // painted into the game's picture (paint.h): of half its angle from top to bottom, and its width over its height; else 0
    const hk_hand_asset *glove[2]; // NULL: the capsule hand
    const hand_shape *behind[2]; // the fingers of the character's hand, which is in the game's picture: they hide what is behind them. NULL: none
    hands_reload_state reload;
    hands_click_state click;
    int64_t now; // CLOCK_MONOTONIC, as the state's times
} scene_moment;

#define SCENE_VERTICES 26000u
#define SCENE_INDICES 120000u
#define SCENE_PARTS 40

typedef struct {
    uint32_t first_vertex, first_index, indices;
    float alpha, glow, gain; // see through; lit by itself; times brighter
    bool hides;              // not seen itself: only what is behind it is missing
    bool front;              // nothing hides it
} scene_part;

typedef struct {
    hk_vertex *vertices; // room for SCENE_VERTICES
    uint32_t *indices;   // room for SCENE_INDICES
    uint32_t vertex_count, index_count;
    int count;
    scene_part parts[SCENE_PARTS]; // in the order they are drawn: what is see-through comes last
    bool full;                     // something did not fit and is missing
    bool carries;                  // ammunition is in the free hand,
    float carried_at[3];           // and that is here
} scene;

// Where a thing is drawn, from the pose of the hand it belongs to. That pose is the controller's; whoever wants the things at
// the hand of the game's character instead gives that hand's here.
typedef enum {
    IN_THE_FIST,    // the hand itself, the gun it holds, what it carries: -z is up out of the fist, -y where a barrel points
    AT_THE_OPENING, // under the fist of the gun's hand, where ammunition goes in
    ON_THE_SLIDE,   // over the fist of the gun's hand
} scene_spot;
hk_pose scene_place(scene_spot spot, const hk_pose *hand);

void scene_build(const scene_moment *m, scene *to);

bool scene_in_view(const scene_moment *m, const float place[3]); // in the game's picture, if that is what is drawn into

// Whether a loaded glove leaves room for the rest and is a hand's size, open and closed. Draws in `room`.
bool scene_glove_fits(const hk_hand_asset *glove, int side, scene *room);

#endif
