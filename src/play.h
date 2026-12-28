// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_PLAY_H
#define PVVR_PLAY_H

#include "controllers.h"
#include "pengvin_mod.h"

enum { ON_TRIGGER, ON_CLOSED, ON_LOWER, ON_UPPER, ON_STICK, ON_MENU, ON_PAIR, ON_ALL };

typedef struct {
    bool armed;
    bool down;
    bool waiting;
    bool taken;
    bool grabs;
    bool grabbed;
    int64_t grab_until;
    bool owed;
    bool fist;
    bool rested;
    bool firm;
    uint32_t n;
    int64_t since, until;
    uint32_t button;
} play_control;

#define PLAY_RECENTRE (PENGVIN_PAD_LEFT_SHOULDER | PENGVIN_PAD_RIGHT_SHOULDER | PENGVIN_PAD_LEFT_THUMB | PENGVIN_PAD_RIGHT_THUMB)

typedef struct {
    bool on;
    bool out;
    bool owed;
    uint32_t turn;
    int64_t since;
    int64_t asked, asks;
    int64_t from, comes;
    int64_t last;
    bool was;
    float far, back;
} play_shot;

typedef struct {
    bool wheel;
    bool pointed;
    float x, y;
    int64_t told;
} play_ring;

typedef struct {
    bool left_handed;
    bool recentring;
    play_ring ring, ring_aside;
    bool no_cover;
    bool dpad;
    int64_t dpad_told;
    bool walks, crosses;
    int64_t crossed;
    int cross;
    play_control on[2][ON_ALL];
    play_control aside[2][ON_ALL];
    int64_t aside_at;
    play_shot shot;
    int64_t finger, aims;
    bool raised;
    int let;
} play;

void play_update(play *p, const play_view *view, bool left_handed, int64_t now, pengvin_pad_t *pad);

void play_switch(play *p, bool away, int64_t now);
void play_with_ring(bool on);
void play_elsewhere(bool on);

void play_tick(bool after);
void play_share(reload_input *in, const reload *motion);
void play_waited(int64_t gap);
void play_game_aims(int aims);
void play_raised(bool up);
void play_fists(bool empty);
bool play_punch(void);
bool play_waits(void);
void play_gun_open(bool open);

#endif
