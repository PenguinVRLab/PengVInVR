// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The sums of putting an arm where a controller is. No game and no headset in here.
//
// Everything is in one space: the character's own, in metres. A turn is a quaternion x, y, z, w. Bones are given as they are
// in the game's pose; what comes out is how they are turned against the bone they hang on, whatever lies between.
#ifndef PVVR_LIMB_H
#define PVVR_LIMB_H

#include <stdbool.h>

enum { UPPER, FORE, HAND, LIMB_BONES };

typedef struct {
    float at[3], turn[4]; // of the bone,
    float hangs[4];       // and the turn of the bone it hangs on
} limb_bone;

// All in place, so that nothing moves until it is told to.
typedef struct {
    limb_bone bone[LIMB_BONES];
    float to[3], turn[4]; // where the wrist is to be, and how the hand is to be turned
    float elbow[3];       // the way the elbow points
    float weight;         // 0: the game's pose, 1: all of it
    float longest;        // the arm may be made so many times longer to reach it; 1: it keeps its length
} limb_wish;

// False when the bones are no arm, or the wish is no place; then nothing was written. reach: how far the wish was from the
// shoulder, of the arm's length. shift: what is to be added to the place of each bone against the one it hangs on.
bool limb_solve(const limb_wish *w, float turns[LIMB_BONES][4], float shift[LIMB_BONES][3], float *reach);

// ---- A finger. In the hand's own space: x toward the knuckles, z out of the palm, and y so that the three are right-handed: toward
// the index finger on the left hand, toward the little one on the right.

enum { THUMB, INDEX, MIDDLE, RING, LITTLE, FINGERS };
#define FINGER_JOINTS 3
typedef struct {
    int count;                          // joints there are, 2 or 3
    float at[FINGER_JOINTS][3], turn[FINGER_JOINTS][4]; // each joint, in the hand's own space
    float hangs[FINGER_JOINTS][4];      // and the turn of what it hangs on
} finger_bones;
// How a finger is to be: closed is 0 for open to 1 for a fist, around is 0 to 1 for how far it is bent around a thing in the hand instead.
void finger_ways(int finger, bool right, float closed, float around, float ways[FINGER_JOINTS][3]);
// weight: 0 the game's pose, 1 all of `ways`. turns: against what each hangs on. points: where the joints and the tip come to be.
bool finger_solve(const finger_bones *f, int finger, const float ways[FINGER_JOINTS][3], float weight, float turns[FINGER_JOINTS][4], float points[FINGER_JOINTS + 1][3]);

// ---- Turns, x, y, z, w
void turn_times(const float a[4], const float b[4], float out[4]); // b first
void turn_back(const float a[4], float out[4]);
void turn_vector(const float q[4], const float v[3], float out[3]);
void turn_between(const float a[4], const float b[4], float t, float out[4]);
// The turn that takes x, y and z to three directions at right angles to each other, right-handed.
void turn_of_axes(const float x[3], const float y[3], const float z[3], float out[4]);
// The same of a direction and one roughly at a right angle to it: x is the first, y the second as far as it is at one. False: they are one.
bool turn_of_two(const float first[3], const float second[3], float out[4]);

#endif
