// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Head look and the field of view lever (head.c). Three threads meet here:
//   the headset's (screen.c) says where the head is and asks where the picture it shows belongs;
//   the script thread asks the game whether this is a moment for either, and keeps the settings;
//   the game's camera threads (camera.c) ask what to do with the camera. They never wait.
//
// The camera threads alone decide. For every frame of the game they write down where in the room its picture belongs, and
// how wide it was drawn; the screen is placed by what is written for the picture that is shown. So the two cannot part.
#ifndef PVVR_HEAD_H
#define PVVR_HEAD_H

#include "own_hands.h"

#include <stdbool.h>
#include <stdint.h>

// ---- Script thread
void head_start(void); // the settings
// Any thread. Whether the picture is to be made to fit glasses: 1 or 0 as the player has it, below 0 while the setting is not there yet.
int head_fit_wanted(void);
// game_fov: what the game last wrote, 0 when not known. True while the game's camera is to be changed.
bool head_tick(double dt, bool player_ready, float game_fov);
void head_probe(bool on); // the camera probe's steps are coming, or are over
void head_measure(void);  // once per tick: how old the pictures are, from the probe's last step

// ---- Camera threads, one at a time
typedef struct {
    float part;    // how much of the head is in the camera: 0 none, 1 all
    float level;   // how much of the camera's pitch is taken out when it is all in
    float turn[4]; // these two as they go into the camera
    float lean[3]; // metres to the camera's right, forward and up
    float ratio;   // of the field of view, as tangents; 1 leaves it
} head_view;
void head_now(head_view *v); // the next frame of the game begins
void head_apply(const head_view *v, float camera[], float *fov);
// Before it, on glasses: there the picture is smaller than it was drawn, and the camera turns as much further than the head. Then the
// world stands still behind the picture. fov: the game's, in degrees.
void head_fitted(head_view *v, float fov);
// What this frame is drawn with in the end, in degrees: writes the frame down. mark: where the crosshair belongs in its
// picture, or NULL.
void head_drew(float fov, const float *mark);
// Before head_drew: the character's hands in this frame are where the player's were; own_hands_shown gives both.
void head_hands(unsigned which, const float hands[2][HAND_NUMBERS]);
void head_room(float turn[4]); // after head_drew: how that frame's picture is turned in the room
void head_stepped(void);   // this frame is the first with the probe's next step

// ---- Any thread
unsigned head_frame(void);                                                         // the newest frame written down
void head_saw(unsigned asked, const uint8_t *rgba, uint32_t width, uint32_t height); // a picture, one at a time

float head_tan(void);   // of half the angle drawn last, top to bottom
float head_shape(void); // the shown picture's width over its height

int head_ped_aims(void); // the game's thread, after head_tick: whether the game says the character aims; below 0: it does not say

// ---- The headset's thread
bool head_wanted(void);
bool head_mark(unsigned asked, float mark[2]); // for the picture head_screen takes for it; false: no crosshair to draw
bool head_around_wanted(void); // the world around the viewer, in first person
void head_fit(float tangent); // glasses: of half the angle the picture is shown at, top to bottom; 0: a headset, and nothing is fitted
void head_headset(float across); // the tangent of half the angle the headset sees to a side; 0 when not known
// After head_screen. Not 0: the picture it placed is to be all around the viewer, seen from *eye, and this is the tangent
// of half the angle drawn from top to bottom.
float head_around(void);
// A picture of the game that is to be all around the player: where from and how wide it was drawn, and the hands in it as own_hands_shown
// gave them. What belongs to those hands is painted into it (paint.h).
typedef struct {
    float eye[HAND_NUMBERS];     // in the room: the place, and the turn
    float tangent;               // of half the angle from top to bottom
    unsigned which;              // the hands that are where the player's were, a bit for each; the others are the game's
    float hand[2][HAND_NUMBERS]; // the place from the eye
} game_picture;
bool head_picture_of(unsigned asked, game_picture *p); // as head_screen takes it. False: it is not such a picture
// A place in the room and a turn, as OpenXR has them: x right, y up, z backward.
typedef struct {
    float turn[4], at[3];
} head_place;
// Where the screen was placed, and the number of that placing. A place in the room written down before placing `moved` is
// none any more, because the runtime has moved the room; before `began` it is of another session.
typedef struct {
    head_place place;
    unsigned number, moved, began;
} head_anchor;
// at_known: whether the head's position is. False when the turn is none; then the head stays where it was.
bool head_pose(const head_anchor *anchor, const head_place *head, bool at_known);
void head_picture(uint32_t width, uint32_t height); // the picture that is shown
// Where the picture belongs that was asked for when `asked` was the newest frame: straight ahead of *eye. *wide becomes the
// width at which it covers the angle the game drew. False: as without head look.
bool head_screen(unsigned asked, const head_anchor *anchor, const head_place *head, float away, float shape, head_place *eye,
                 float *wide);

#endif
