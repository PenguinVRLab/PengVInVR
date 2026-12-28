// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_RELOAD_H
#define PVVR_RELOAD_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct { float x, y, z; } vec;
typedef struct { float x, y, z, w; } turn;

typedef struct {
    bool held;
    vec at;
    turn way;
    float squeeze;
    bool button;
    float trigger;
} reload_hand;

typedef struct {
    bool head_known;
    vec head;
    turn head_way;
    reload_hand hand[2];
} reload_view;

static inline bool sound(vec at, turn q) {
    const float one = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return isfinite(at.x + at.y + at.z) && one > 0.9f && one < 1.1f;
}

#define GUN_REACH 0.20f
#define WELL_AHEAD 0.22f
#define SEEN_BESIDE 0.13f
#define SEEN_DEEP 0.30f
#define WELL 0.07f
#define SLIDE 0.09f
#define PULL 0.06f
#define GRAB 0.10f
#define GRAB_AHEAD 0.08f
#define GRAB_BEHIND 0.07f
#define GRAB_REACH 0.13f
#define GRAB_KEEP 0.16f
#define POUCH_TOP 0.35f
#define POUCH_BOTTOM 0.95f
#define POUCH_INNER 0.02f
#define POUCH_OUTER 0.5f
#define POUCH_DEEP 0.3f
#define POUCH_AHEAD 0.05f
#define POUCH_SIDE 0.20f
#define POUCH_BELOW 0.63f
#define FRONT_AHEAD 0.15f
#define FRONT_SIDE 0.07f
#define FRONT_BELOW 0.61f
#define POUCH_FAR 0.50f
#define POUCH_HIGH 0.34f
#define POUCH_LOW 0.90f
#define POUCH_FRONT 0.32f
#define POUCH_BACK 0.24f
#define FRONT_ACROSS 0.10f
#define FRONT_FAR 0.32f
#define FRONT_NEAR 0.05f
#define FRONT_REACH 0.34f
#define TORSO 0.63f
#define POUCH_ROOM 0.2f
#define POUCH_CHEST 0.25f

enum { RELOAD_OFF, RELOAD_EASY, RELOAD_FULL, RELOAD_MODES };
enum { POUCH_AT_HIP, POUCH_AT_FRONT, POUCH_AT_BOTH, POUCH_PLACES };

typedef enum {
    WEAPON_LEFT_TO_THE_GAME,
    WEAPON_MAGAZINE,
    WEAPON_BREAK,
    WEAPON_SHELLS,
} weapon_kind;

typedef struct {
    float dt;
    int mode;
    bool left_handed;
    int pouch;
    bool slide;
    const char *stop;
    bool held;
    uint64_t weapon;
    weapon_kind kind;
    int clip, capacity, spare;
    bool keeps_last;
    reload_view view;
} reload_input;

typedef enum { RELOAD_REST, RELOAD_OPEN, RELOAD_CARRY, RELOAD_SEATED } reload_step;

typedef enum {
    CUE_NONE,
    CUE_POUCH,
    CUE_REFUSE,
    CUE_OPEN,
    CUE_TAKE,
    CUE_DROP,
    CUE_SEAT,
    CUE_LOAD,
    CUE_MISS,
    CUE_SWAP,
    CUE_TOUCH,
    CUE_HOLD,
    CUE_PULL,
    CUE_BACK,
    CUE_SLIP,
    CUES,
} reload_cue;

typedef struct {
    int load;
    bool fresh;
    bool tried;
    bool placed;
    bool full;
    reload_cue cue;
    float pulled;
    const char *stopped;
} reload_output;

typedef struct {
    reload_step step;
    uint64_t weapon;
    int clip, mode;
    bool left_handed;
    float body;
    bool body_known;
    vec over;
    float tall;
    bool over_known;
    bool at_hip, at_gun;
    bool squeezed, pressed, in_pouch;
    bool stale;
    bool blink;
    bool away;
    bool apart;
    bool on_slide;
    bool pulling;
    bool back;
    bool dry;
    float pulled_from, farthest, lost, idle;
    float carried, nearest;
    vec beside;
} reload;

void reload_update(reload *r, const reload_input *in, reload_output *out);

#endif
