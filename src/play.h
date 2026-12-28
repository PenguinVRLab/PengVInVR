// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// What the two controllers press as one gamepad, and who a press belongs to while the reload by hand is on. It knows
// nothing of PengVIn's pads or of the system's.
#ifndef PVVR_PLAY_H
#define PVVR_PLAY_H

#include "controllers.h"
#include "pengvin_mod.h"

enum { ON_TRIGGER, ON_CLOSED, ON_LOWER, ON_UPPER, ON_STICK, ON_MENU, ON_PAIR, ON_ALL };

typedef struct { // one control of one hand
    bool armed;      // seen open since the hand was last lost
    bool down;       // pressed since then
    bool waiting;    // for the reload to say whose this press is
    bool taken;      // the reload's: not the game's until it is let go of
    bool grabs;      // a free hand's grip that only reloads: away from the pouch and the gun it is a grab, one short L1
    bool grabbed;    // and has been
    int64_t grab_until;
    bool owed;       // pressed again while the tap before it had not reached the game yet: it has its turn after
    bool fist;       // a trigger that went down where the grip takes ammunition: it may belong to one
    bool rested;     // a trigger: the finger has let go of it altogether since it was pressed,
    bool firm;       // and since it went down it was as far as a gun's quick pulls go
    uint32_t n;      // the press's number, where it has one
    int64_t since, until; // when it went down; a press shorter than the wait is played after it, until then
    uint32_t button; // what this press is on the gamepad, whatever else changes before it ends
} play_control;

// L1, R1, L3 and R3 held together on a gamepad ask for a recentre (pad.c). The controllers say
// it with both grips and both sticks clicked; nothing else is pressed until all are let go.
#define PLAY_RECENTRE (PENGVIN_PAD_LEFT_SHOULDER | PENGVIN_PAD_RIGHT_SHOULDER | PENGVIN_PAD_LEFT_THUMB | PENGVIN_PAD_RIGHT_THUMB)

// The gun hand's trigger on foot: pulled or not, and never anything between. The game looks once a frame, and PengVIn keeps
// only buttons for it until it has: so each pull and each release is shown for as long as the game needs to see it. And a gun
// needs its time after each round, and the game forgets a pull that comes too early: so a pull stays until its round has gone,
// and is shown anew while the gun may not have been ready.
typedef struct {
    bool on;       // the player is on foot. Else the trigger is passed on as far as it is pulled: it is the gas
    bool out;      // what the game is shown
    bool owed;     // a pull that began while the one before was still being shown
    uint32_t turn; // the game's frame, and the time, when that last changed
    int64_t since;
    int64_t asked, asks;   // when the finger made the pull that is shown, and the one that is owed;
    int64_t from, comes;   // and when it began to, for the log
    int64_t last;          // `since` of the last pull that was shown
    bool was;        // for the log: which way the finger went last,
    float far, back; // how far, and how far it came back since without that being a pull or a release
} play_shot;

// The right stick's click. Held: the game's weapon wheel. Short: nothing; the left controller's Menu button makes the left stick the
// D-pad, and the next press makes it walk again. The free hand's grip is the reload's then, and opens no wheel that the player did not want.
typedef struct {
    bool wheel;   // the weapon wheel is open by it, until the next click, A, or a pull
    bool pointed; // the stick has pointed at a weapon in it,
    float x, y;   // there: it stays pointed at when the thumb leaves the stick, for A
    int64_t told; // and until then words say how to take a weapon: no longer, for they hang over the wheel
} play_ring;

typedef struct {
    bool left_handed;
    bool recentring;
    play_ring ring, ring_aside;
    bool no_cover; // R1 was pressed on foot, and is nothing until it has been let go of
    bool dpad;           // the left stick is the D-pad,
    int64_t dpad_told;   // and until then words say so
    bool walks, crosses; // the left stick is pushed, and began as the stick or as the D-pad: it stays that until it is let go of
    int64_t crossed;     // since when, as the D-pad
    int cross;           // the side of the D-pad it is at
    play_control on[2][ON_ALL];
    play_control aside[2][ON_ALL]; // what was held when others began to get what is pressed, and when that was
    int64_t aside_at;
    play_shot shot;
    int64_t finger, aims; // since when the finger is on the gun's trigger, and the game is told to aim; 0: not
    bool raised;          // the game is told to aim because the gun is up,
    int let;              // and what ended that when it ended, for the log
} play;

// Any thread, one at a time. `view` NULL: nothing is known of the hands, and nothing is pressed.
void play_update(play *p, const play_view *view, bool left_handed, int64_t now, pengvin_pad_t *pad);

// What is pressed goes to somebody else from now on: a menu or a phone (`away`), or the game again. What is held was meant for
// the one before, and is let go of. After less than ASIDE_NS away nobody else was there, and what is still held goes on.
void play_switch(play *p, bool away, int64_t now);
void play_with_ring(bool on);  // any thread: the setting that has the held click open the weapon wheel
void play_elsewhere(bool on); // any thread: it does go to somebody else, and nothing pressed now is for the reload

// The game's thread, around the reload by hand: play_tick(false) before it, play_share right before its motions, which
// gives each press one owner and hides from the reload what is the game's, and play_tick(true) after it.
void play_tick(bool after);
void play_share(reload_input *in, const reload *motion);
void play_waited(int64_t gap); // any thread, for the log: so long PengVIn did not ask for the pads
void play_game_aims(int aims); // the game's thread, each tick, for the log: the game says the character aims, or not; below 0: it does not say
void play_raised(bool up); // the gun is up: the game is to aim, so that people see it pointed at them. Again every frame
void play_fists(bool empty); // on foot with nothing in the hands: a closed one is a fist, and aims at nobody. Again every frame
bool play_punch(void);       // one press of the game's punch. False: the controllers are not the gamepad now
bool play_waits(void);         // a pull is waiting for its round to go: the gun is to be looked at in every frame
void play_gun_open(bool open); // right after its motions: a gun without its magazine does not fire

#endif
