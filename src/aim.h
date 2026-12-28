// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Aiming by hand: the game, the headset and the gamepad around aim_core.c.
#ifndef PVVR_AIM_H
#define PVVR_AIM_H

#include "head.h"
#include "pengvin_mod.h"

#include <stdbool.h>
#include <stdint.h>

// ---- Script thread
void aim_start(void);        // the settings
void aim_tick(double dt);    // once per game frame, before head_tick
// Asked by head_tick while the game aims in first person: whether the gun hand takes the aim over now.
bool aim_hand(bool player_ready);

// The look is the module's now: the yaw it is held at, in the world, for the character's body. aims: the gun hand has it, and not the head.
bool aim_body(float *yaw, bool *aims);
// Whether that can be at all just now: head look on, first person, on foot, and wanted.
bool aim_turns_body(void);

// ---- Camera threads, one at a time
// Before the head is put in. base: the camera that is about to be written; look: the game's newest. stepping: a new frame.
void aim_camera(head_view *v, const float base[], const float look[], bool stepping);
// After everything: where the game's look, which shots are thought to follow, shows in the picture. False: there is no dot: no gun is
// out, or the head is not in the camera and the game's own crosshair is right.
bool aim_mark(const float written[], const float look[], float fov, float mark[2]);

// ---- PengVIn's input thread, for every pad that is connected, after whatever else is put in it
void aim_pad(uint32_t slot, pengvin_pad_t *pad);

// ---- Any thread
bool aim_there(void);  // the gun hand has the aim, and the game looks where it points: so does its gun
bool aim_wanted(void); // the setting is on: the game's interface is to be asked for by itself

#endif
