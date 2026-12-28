// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The character's own hands follow the controllers.
#ifndef PVVR_OWN_HANDS_H
#define PVVR_OWN_HANDS_H

#include "limb.h"

#include <stdbool.h>

#define HAND_NUMBERS 7 // a place, x y z, and a turn, x y z w

// Where the fingers of a hand are, for what is to be hidden behind them: in the hand's own space as limb.h has it, from the wrist.
typedef struct {
    unsigned fingers; // which of them are known, a bit for each
    float finger[FINGERS][FINGER_JOINTS + 1][3]; // the joints and the tip
} hand_shape;
#define TO_FIST 0.085f     // from the wrist to the middle of a closed fist, metres: toward the knuckles,
#define OUT_OF_PALM 0.025f // and out of the palm

// ---- Script thread
void own_hands_start(void);                        // the setting
void own_hands_tick(double dt, bool player_ready); // once per game frame, late: the hands are to be where they are now

// ---- Camera threads, one at a time
// A frame is drawn: with this camera (right, forward, up and place at 0, 4, 8 and 12), out of this one of the game's, and its
// picture has this turn in the room.
void own_hands_camera(const float written[], const float look[], const float picture[4]);
// The hands in the frame that is being drawn, as the controllers were for them: the place from the head, in the room, and the turn. One
// bit for each hand that is where its controller was; 0: they are the game's.
unsigned own_hands_shown(float seen[2][HAND_NUMBERS]);

// ---- Any thread
// A place in the room, from the head: where it is in the world, by the newest camera, but maybe counted
// from a sector's corner: x and y are right but for whole multiples of 32 metres. False: the hands do not follow, or no camera is known.
bool own_hands_in_world(const float from_head[3], float world[3]);
bool own_hands_shape(int side, hand_shape *shape); // as last posed. False: that hand is the game's

#endif
