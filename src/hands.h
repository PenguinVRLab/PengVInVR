// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The drawn hands' side of the game's thread: the setting, and what the reload by hand is doing.
#ifndef PVVR_HANDS_H
#define PVVR_HANDS_H

#include "reload.h"

// What the reload by hand last said, for the headset's thread.
typedef struct {
    reload_step step;
    int mode;
    weapon_kind kind;
    int clip, capacity, spare;
    bool left_handed;
    bool armed;    // the gun in hand is one it reloads
    bool serves;   // and nothing stands in the way of doing it now
    bool in_pouch; // the free hand is at the place at the hip
    bool on_slide; // the free hand is where the slide is taken,
    bool pulling;  // holds it,
    bool back;     // and has pulled it all the way
    float pulled_from, body;
    float lean[3]; // from the head to where the eyes would be were the player upright (reload.c): the pouch hangs from there
    int pouch;     // POUCH_AT_HIP and so on
    int64_t full;  // when the free hand last closed at the pouch of a gun that needs nothing; 0: never
    int64_t when;    // when it said so
    int64_t went_in; // when ammunition last went from the hand into the gun; 0: never
    int64_t fell;    // and when a magazine last fell out of it
    bool guided;     // the player is told what comes next
    int64_t missed;  // when the hand last closed where there is no ammunition; 0: not since the gun was opened
    int64_t slipped; // when the slide was last let go of too early; 0: not at this gun
    int64_t slid;    // when it last ran forward; 0: never
} hands_reload_state;

// The setting "Show hands". The reload's things are right without the gloves and the gun, for when the game shows its own hands.
// SHOW_WORDS: nothing but the words about the weapon wheel or the D-pad, which a press asks for and not the setting.
typedef enum { SHOW_NOTHING, SHOW_RELOAD, SHOW_ALL, SHOW_CHOICES, SHOW_WORDS } hands_show;

// What the right stick's click and the left Menu button have done (play.c), as far as the player is told.
typedef struct {
    bool wheel; // the game's weapon wheel is open: how to take a weapon
    bool dpad;  // the left stick is the D-pad: how to walk again
} hands_click_state;

// How often what the free hand carries was drawn since the last question.
typedef struct { unsigned drawn, in_view, in_picture; } hands_shown;

#define STALE_NS 1000000000 // reload.c ends a reload after a tick this long; until then a slow tick changes nothing here

// The game's thread.
void hands_start(void);
void hands_tick(bool player_ready); // once per game frame, after the reload's
bool hands_training(void); // the setting; the script thread's

// placed: ammunition went into the gun just now; guided: say in the headset what comes next.
void hands_reload(const reload *r, const reload_input *in, const reload_output *out, bool guided);
hands_shown hands_carry_shown(void);

void hands_click(bool wheel, bool dpad); // any thread, again and again

// The headset's thread. None of these waits.
hands_click_state hands_see_click(void);
hands_show hands_wanted(void); // nothing, unless the player plays and controllers are in use by a feature that is on
void hands_see_reload(hands_reload_state *last); // keeps what is there when the other thread is at it
void hands_carry_drawn(bool in_view, bool in_picture); // in a frame that was handed in
const char *hands_folder(void);                  // the module's

#endif
