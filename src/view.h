// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Turning a camera by a head. Nothing here keeps anything.
//
// A camera is the game's: its right, forward and up at 0, 4 and 8, with z up in the world. A turn is a quaternion x, y, z, w
// in OpenXR's axes: x right, y up, z backward.
#ifndef PVVR_VIEW_H
#define PVVR_VIEW_H

#include <stdbool.h>

// So much of a turn: 0 is none, 1 all of it.
void view_part(const float turn[4], float part, float out[4]);
// A vector turned, in OpenXR's axes.
void view_rotate(const float turn[4], const float v[3], float out[3]);
// The camera of a head that is turned against it.
void view_turn(float camera[], const float turn[4]);
// So much of the camera's pitch taken out, its heading and roll kept. Within 30 degrees of straight up or down it comes
// back: there a level camera would have no heading, and a car that goes over would turn the player round at once.
void view_level(float camera[], float part);
// The game's field of view, widened by a ratio of tangents. Never above 120 degrees, unless the game's own is.
float view_widen(float degrees, float ratio);
// A moment for a value to get from one target to the next.
#define VIEW_EASE_NS 150000000
float view_ease(float *done, long long passed_ns); // how far on the way, 0 to 1; *done is the time's part
typedef struct {
    float value, from, to, done;
} glide;
void view_glide(glide *g, float to, long long passed_ns);

#endif
