// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The sums of aiming by hand. No game, no headset and no clock in here.
//
// While the game aims, its look is turned to where the gun hand points, and the view is taken from the
// room: it turns by the head and by the player's own stick, and by nothing the game's look does. So however late or coarse
// the game answers, the picture does not swing. When the aim ends, the look is turned back first, and only then is
// the view the game's again.
//
// The look is set to the angle itself (look.h). Where the game does not take that, it is steered with the right stick, which is
// slower: the look is then 4 to 26 degrees behind the hand.
//
// A gun that is lowered, or points away from the screen, aims nothing: the game is steered to look straight ahead, as it does
// without this. It is the rule of a pointer that is lost off the screen, and is kept for the reason
// that a resting hand otherwise drags the view.
#ifndef PVVR_AIM_CORE_H
#define PVVR_AIM_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define AIM_LOST 1.4f   // of half the picture, from its middle: further out the hand points at nothing
#define AIM_FOUND 1.2f  // and until it has been back within this

// When nobody aims, the look may follow the head instead (AIM_ALONG): up to an edge the head alone turns the view, and past it the
// look, and the character's body with it, turns along as fast as the head does. The view is the room's then too, so the picture does not
// swing. Once begun it lasts until the look is where the view is again.
typedef enum { AIM_OFF, AIM_ON, AIM_BACK, AIM_ALONG } aim_mode;

// All zero to begin with. Angles are in radians; yaw is positive to the left, pitch upward.
typedef struct {
    aim_mode mode;
    float view;       // the yaw the view is at, before the head
    float rest;       // the game's pitch before the aim, which it gets back
    float weight;     // 0 to 1: how much of the game's pitch is out of the view
    float back_for;   // seconds spent steering back
    float body;       // the yaw the look is held at while it follows the head
} aim_state;

typedef struct {
    float dt;                    // seconds of this frame
    float yaw, pitch;            // the game's look, as this frame has it
    bool hand;                   // the game aims and there is a gun hand
    bool points;                 // and it points at the screen
    float hand_yaw, hand_pitch;  // the hand: its yaw against the head's, its pitch against the level
    float head_yaw, head_pitch;  // where the head turns the view
    float own;                   // the player's right stick to the side, -1 to 1, right positive
    bool along;                  // the look may follow the head,
    float edge;                  // which may be turned this far from it first
} aim_in;

typedef struct {
    bool steers;      // the right stick is the module's
    float x, y;       // for the game: right and up positive
    float off;        // degrees from the game's look to where it is to be
    float yaw, pitch; // and that place itself
} aim_out;

// Whether the game's look goes where it is set. Some frames pass between the two, so what is seen may be any of the last places.
#define AIM_PLACES 6
typedef struct {
    float yaw[AIM_PLACES], pitch[AIM_PLACES];
    unsigned count;
    float astray; // seconds that the look has been at none of them
    float behind; // frames it is late, on average
} aim_follow;
// Once per frame of the game, before `yaw` and `pitch`, the look as it is, are answered with the next place. False: it does not go there.
bool aim_follows(aim_follow *f, float dt, float yaw, float pitch);
void aim_sent(aim_follow *f, float yaw, float pitch);

void aim_step(aim_state *s, const aim_in *in, aim_out *out); // once per frame of the game
// What to add to the yaw of a camera that looks at `yaw`, so that it looks where the view is.
float aim_turn(const aim_state *s, float yaw);
float aim_wrap(float angle); // into -pi to pi

// Whether a barrel, as the head sees it (x right, y up, z back), points at the screen; `was`: it did. at: where, held inside
// the picture: -1 to 1, right and up positive. tan_v: the tangent of half the angle drawn from top to bottom; shape: the
// picture's width over its height.
bool aim_points(const float barrel[3], float tan_v, float shape, bool was, float at[2]);
// Where a direction of the world shows in the picture of a camera: its right, forward and up at 0, 4 and 8. Held inside it.
void aim_place(const float camera[], const float way[3], float tan_v, float shape, float at[2]);

// Puts the crosshair at a place in the pictures (RGBA, the top row first; one, or one for each eye). interface: the game's
// interface by itself, premultiplied, or NULL; the game's own crosshair is in its middle, which is moved there.
void aim_draw(uint8_t *const picture[], int pictures, uint8_t *interface, uint32_t width, uint32_t height, const float at[2]);

#endif
