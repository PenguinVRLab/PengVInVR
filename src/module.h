// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_MODULE_H
#define PVVR_MODULE_H

#include "pengvin_mod.h"

#include <time.h>

extern const pengvin_host_api_t *host;

pengvin_utf8_t text(const char *s);
__attribute__((format(printf, 2, 3))) void say(pengvin_log_level_t level, const char *format, ...);
void toast(const char *line, uint32_t ms);
bool add_hotkey(const char *id, const char *label, const char *help, uint8_t key, pengvin_action_fn pressed);

struct timespec soon(void);

bool screen_start(void);
void screen_tick(void);
void screen_stop(const struct timespec *until);
void screen_size(float *width, float *distance);
void screen_recentre(void);

void camera_start(void);
void camera_tick(double dt, bool player_ready);
bool camera_drawn(float axes[3][3], double at[3]);

void weapon_start(void);
void weapon_tick(double dt, bool player_ready);
bool weapon_left_handed(void);
bool weapon_in_hand(int side);
bool weapon_out(void);
bool weapon_carries(int side);
bool game_has_player(void);
bool game_on_foot(void);
bool game_in_first_person(void);
int weapon_fired(void);
uint32_t weapon_loaded(void);

void fists_start(void);
void fists_tick(double dt, bool player_ready);

void pad_start(void);
void pad_tick(void);
void pad_stop(const struct timespec *until);
uint32_t pad_asked(uintptr_t user, uint32_t slot, bool connected, pengvin_pad_t *pad);

#endif
