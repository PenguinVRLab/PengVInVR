// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_HANDS_H
#define PVVR_HANDS_H

#include "reload.h"

typedef struct {
    reload_step step;
    int mode;
    weapon_kind kind;
    int clip, capacity, spare;
    bool left_handed;
    bool armed;
    bool serves;
    bool in_pouch;
    bool on_slide;
    bool pulling;
    bool back;
    float pulled_from, body;
    float lean[3];
    int pouch;
    int64_t full;
    int64_t when;
    int64_t went_in;
    int64_t fell;
    bool guided;
    int64_t missed;
    int64_t slipped;
    int64_t slid;
} hands_reload_state;

typedef enum { SHOW_NOTHING, SHOW_RELOAD, SHOW_ALL, SHOW_CHOICES, SHOW_WORDS } hands_show;

typedef struct {
    bool wheel;
    bool dpad;
} hands_click_state;

typedef struct { unsigned drawn, in_view, in_picture; } hands_shown;

#define STALE_NS 1000000000

void hands_start(void);
void hands_tick(bool player_ready);
bool hands_training(void);

void hands_reload(const reload *r, const reload_input *in, const reload_output *out, bool guided);
hands_shown hands_carry_shown(void);

void hands_click(bool wheel, bool dpad);

hands_click_state hands_see_click(void);
hands_show hands_wanted(void);
void hands_see_reload(hands_reload_state *last);
void hands_carry_drawn(bool in_view, bool in_picture);
const char *hands_folder(void);

#endif
