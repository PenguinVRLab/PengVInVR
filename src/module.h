// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// What the module's parts share: PengVIn's host table and small helpers over it (module.c).
#ifndef PVVR_MODULE_H
#define PVVR_MODULE_H

#include "pengvin_mod.h"

#include <time.h>


extern const pengvin_host_api_t *host;

pengvin_utf8_t text(const char *s);
__attribute__((format(printf, 2, 3))) void say(pengvin_log_level_t level, const char *format, ...);
void toast(const char *line, uint32_t ms);
// A hotkey with Ctrl held.
bool add_hotkey(const char *id, const char *label, const char *help, uint8_t key, pengvin_action_fn pressed);

// Saves a frame's colour, depth and motion images (frame_tap.c).
bool frame_tap_start(void);
void frame_tap_tick(double dt); // once per game frame
// Each of the three *_stop: with NULL it is told to stop, then waited for until that time of CLOCK_MONOTONIC.
struct timespec soon(void); // as long as all of them together may take
void frame_tap_stop(const struct timespec *until);

// The game's finished picture on a flat screen in the headset or glasses (screen.c).
bool screen_start(void);
void screen_tick(void); // once per game frame
void screen_stop(const struct timespec *until);
void screen_size(float *width, float *distance); // the settings, in metres
void screen_recentre(void);                      // any thread

// Head look and the field of view (head.c), and known changes on a hotkey, in the game's camera (camera.c).
void camera_start(void);
void camera_tick(double dt, bool player_ready); // once per game frame
bool camera_drawn(float axes[3][3], double at[3]); // right, forward, up; metres in the world

// Whether the game lets a mod move the character's own hands, on a hotkey (arms.c).
void arms_start(void);
void arms_tick(double dt, bool player_ready); // once per game frame

// Reloading by hand with the headset's controllers (weapon.c).
void weapon_start(void);
void weapon_tick(double dt, bool player_ready); // once per game frame
bool weapon_left_handed(void);                  // any thread
bool weapon_in_hand(int side);                  // script thread, 0 left, 1 right: the game has something in that hand
bool weapon_out(void);                          // the same: a gun is, to be seen
bool weapon_carries(int side);                  // the same: ammunition of the reload by hand is in it
bool game_has_player(void);                     // a cutscene, a change of character, a death
bool game_on_foot(void);                        // the player lives and is in no vehicle. False as well when the game does not say
bool game_in_first_person(void);
int weapon_fired(void);
uint32_t weapon_loaded(void); // the gun in the hand, if the reload by hand knows its rounds and nothing keeps it from firing; else 0                         // rounds seen to leave the guns, while the reload by hand is on

// Punches with the player's own fists (fists.c).
void fists_start(void);
void fists_tick(double dt, bool player_ready); // once per game frame, after own_hands_tick

// A test aid: a button that gives the guns of a list, if there is one (guns.c).
void guns_start(void);
void guns_tick(double dt); // once per game frame

// The controllers as the gamepad (pad.c).
void pad_start(void);
void pad_tick(void); // once per game frame
void pad_stop(const struct timespec *until);
uint32_t pad_asked(uintptr_t user, uint32_t slot, bool connected, pengvin_pad_t *pad); // PengVIn's input thread

#endif
