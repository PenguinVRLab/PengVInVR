// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Turns the player's look in the game by an exact angle, where PengVIn's own mouse does it: right after the game has added
// up this frame's input. For the one game version whose places these are.
#ifndef PVVR_LOOK_H
#define PVVR_LOOK_H

#include <stdbool.h>
#include <stdint.h>

// Asked on the game's camera thread, once for every update of a look: where the game's camera is to look, in radians, yaw to
// the left and pitch upward. False: the look is the game's.
typedef bool (*look_wish)(float *to_yaw, float *to_pitch);

bool look_start(look_wish wish); // before the game runs. False: the look cannot be turned, and the log says why
unsigned look_turns(void);       // how often one was turned

// The game has several looks, and which of them its camera follows changes when the player aims. The camera itself tells.
// ---- Camera threads
void look_camera(float yaw, float pitch); // once a frame: where the game's own camera looks
void look_again(void);                    // the player begins to aim, or lets go: every look may be the one
bool look_next(void);                     // the camera does not follow the one that is turned. False: there is no other
void look_tell(void);                     // to the log: which there were

#endif
