// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The reload by hand as motions only: where the head and hands are goes in, "load this many rounds" comes out. It knows
// nothing of OpenXR or of the game, so a test can play any motion through it.
#ifndef PVVR_RELOAD_H
#define PVVR_RELOAD_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct { float x, y, z; } vec; // metres; x right, y up, z back
typedef struct { float x, y, z, w; } turn;

typedef struct {
    bool held; // awake, and the headset sees where it is
    vec at;    // OpenXR's grip pose: -z leaves the fist at the thumb, y points back at the player when a gun is aimed
    turn way;
    float squeeze; // 0 to 1: the grip, or the trigger of a controller without one
    bool button;   // the lower face button, A or X
    float trigger; // 0 to 1
} reload_hand;

typedef struct {
    bool head_known;
    vec head;
    turn head_way;
    reload_hand hand[2]; // left, right
} reload_view;

// Whether a runtime's pose can be used: a turn is of length one.
static inline bool sound(vec at, turn q) {
    const float one = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return isfinite(at.x + at.y + at.z) && one > 0.9f && one < 1.1f;
}

// Where things go, for the motions (reload.c) and for what is drawn there (scene.c), in metres.
#define GUN_REACH 0.20f   // around the magazine well: a hand that brings a magazine comes to 18 or 19 cm, and no nearer
#define WELL_AHEAD 0.22f  // which is up to this far before the fist: in the grip of a pistol, before the trigger of a rifle
#define SEEN_BESIDE 0.13f // or where it looks to be there from the head, this near beside the line of sight
#define SEEN_DEEP 0.30f   // and this near along it: a picture that is the same for both eyes does not show how far away a thing is
#define WELL 0.07f        // the magazine well is this far below the fist
#define SLIDE 0.09f       // the slide this far above it
#define PULL 0.06f        // how far the slide goes back
#define GRAB 0.10f        // the hand that takes it comes over the top: its fist is this far over the gun's, an inch or two above that controller,
#define GRAB_AHEAD 0.08f  // anywhere from this far before it, along the barrel,
#define GRAB_BEHIND 0.07f // to this far behind it,
#define GRAB_REACH 0.13f  // and this far around that line. There it is felt,
#define GRAB_KEEP 0.16f   // and it has left only out here
#define POUCH_TOP 0.35f   // the place at the hip, a box: from this far below the eyes
#define POUCH_BOTTOM 0.95f
#define POUCH_INNER 0.02f // from this far to the free hand's side
#define POUCH_OUTER 0.5f
#define POUCH_DEEP 0.3f   // to the front, and to the back
#define POUCH_AHEAD 0.05f // where in it the pouch is seen, on the belt just before the free hand's hip: to the front of the eyes,
#define POUCH_SIDE 0.20f  // to the free hand's side
#define POUCH_BELOW 0.63f // and below them
#define FRONT_AHEAD 0.15f // the other place for one, on the belt at the front and a little to the free hand's side
#define FRONT_SIDE 0.07f
#define FRONT_BELOW 0.61f
#define POUCH_FAR 0.50f   // while the gun is closed a hand takes from the pouch at the hip as far out as this,
#define POUCH_HIGH 0.34f  // and between these two below the eyes. An arm that hangs down is lower, and hands before the chest are higher
#define POUCH_LOW 0.90f
#define POUCH_FRONT 0.32f // and as far as this to the front: further out a hand reaches for something else,
#define POUCH_BACK 0.24f  // or to the back
#define FRONT_ACROSS 0.10f // and from the one at the front from this far to the gun hand's side
#define FRONT_FAR 0.32f    // to this far to the free hand's,
#define FRONT_NEAR 0.05f   // from this far behind the eyes
#define FRONT_REACH 0.34f  // to this far before them
#define TORSO 0.63f       // from the hip to the eyes of one who is upright: all of the above hangs from the hip, not from the head
#define POUCH_ROOM 0.2f   // larger to every side but up while the gun is open, when the free hand has nothing else to take:
#define POUCH_CHEST 0.25f // from the chest down, unless it is at the gun

enum { RELOAD_OFF, RELOAD_EASY, RELOAD_FULL, RELOAD_MODES };
enum { POUCH_AT_HIP, POUCH_AT_FRONT, POUCH_AT_BOTH, POUCH_PLACES }; // where the player carries the ammunition: the setting

typedef enum {
    WEAPON_LEFT_TO_THE_GAME, // no magazine, or nothing known
    WEAPON_MAGAZINE,
    WEAPON_BREAK,  // opened, loaded and closed: revolvers, single and double barrels, launchers
    WEAPON_SHELLS, // one round at a time
} weapon_kind;

typedef struct {
    float dt; // seconds
    int mode;
    bool left_handed;  // the gun is in the left hand
    int pouch;         // POUCH_AT_HIP and so on
    bool slide;        // FULL: a magazine in a gun that was empty is not all, the slide has to be pulled back too
    const char *stop;  // why no reload may be under way now, or NULL
    bool held;         // the gun is in the hand to be seen, also while the game reloads it
    uint64_t weapon;   // changes with the gun in hand, also between two of one kind
    weapon_kind kind;
    int clip, capacity, spare; // rounds in the gun, the most it takes, and the rounds outside it
    bool keeps_last;           // the trigger can be held back (play.c): the last round stays in, or the game would reload by itself
    reload_view view;
} reload_input;

typedef enum { RELOAD_REST, RELOAD_OPEN, RELOAD_CARRY, RELOAD_SEATED } reload_step;

typedef enum {
    CUE_NONE,
    CUE_POUCH,  // the hand is where the ammunition is
    CUE_REFUSE, // nothing to do that with
    CUE_OPEN,   // the magazine is out, or the gun is open
    CUE_TAKE,   // ammunition is in the hand
    CUE_DROP,   // it is put away, back in the pouch
    CUE_SEAT,   // it is in the gun, which still has to be closed
    CUE_LOAD,   // done
    CUE_MISS,   // the gun is open, and the hand closed where there is no ammunition
    CUE_SWAP,   // a magazine is in the hand, and the old one falls out of the gun
    CUE_TOUCH,  // the hand is where the slide is taken,
    CUE_HOLD,   // has taken it,
    CUE_PULL,   // has pulled it another notch,
    CUE_BACK,   // and far enough: now it is to be let go
    CUE_SLIP,   // let go too early: it is forward again, and nothing is loaded
    CUES,
} reload_cue;

typedef struct {
    int load;            // rounds to move into the gun now
    bool fresh;          // done, with nothing to move: a full gun has another magazine
    bool tried;          // the free hand closed near the waist; reload.beside is where, and the step and cue what came of it
    bool placed;         // ammunition went from the hand into the gun
    bool full;           // the free hand closed at the pouch, and the gun needs nothing: perhaps it meant to pick something up
    reload_cue cue;
    float pulled;        // CUE_PULL and CUE_SLIP: how far, of all it goes
    const char *stopped; // why a motion under way ended without a round, or NULL
} reload_output;

typedef struct {
    reload_step step;
    uint64_t weapon;
    int clip, mode;
    bool left_handed;
    float body; // which way the player's body faces, in radians about y
    bool body_known;
    vec over;   // where the eyes would be were the player upright: straight above the hip
    float tall; // how high they were when the head last looked ahead
    bool over_known;
    bool at_hip, at_gun; // the free hand is where a pouch is, or at the gun, whatever the reload makes of that (play.c: no grab there)
    bool squeezed, pressed, in_pouch;
    bool stale;   // the hands were not watched: what they hold now was not taken just now
    bool blink;   // ... and until just before that they were
    bool away;    // the hand has been away from the gun since it took the ammunition,
    bool apart;   // and where it did not look to be at the gun
    bool on_slide; // the hand is where the slide is taken,
    bool pulling;  // holds it,
    bool back;     // and has pulled it all the way
    bool dry;     // the gun was just fired until nothing more is to come out of it
    float pulled_from, farthest, lost, idle;
    float carried, nearest; // how long the hand has had the ammunition, and how near it has been to where that goes in
    vec beside; // where the free hand is from where the eyes would be upright: to its own side, up, to the front of the body
} reload;

void reload_update(reload *r, const reload_input *in, reload_output *out);

#endif
