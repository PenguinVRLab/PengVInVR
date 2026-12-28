// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "module.h"

#include <math.h>
#include <string.h>

#define PLAYER_PED_ID 0x6471F11FF69D8A77u
#define DOES_ENTITY_EXIST 0xD1F0E9882BD42914u
#define IS_ENTITY_DEAD 0x18AFB44582A4E077u
#define GET_ENTITY_COORDS 0x6C660BB25792A0F9u
#define GET_WORLD_POSITION_OF_ENTITY_BONE 0xCB97E35A7D305AF1u

typedef struct { uint64_t id[2]; int32_t head, chest; } person;
typedef struct {
    int side;
    bool head, own;
    float speed;
    float way[2];
} blow;

static inline bool ask(uint64_t hash, const uint64_t *args, size_t count, uint64_t *results, size_t room) {
    uint64_t all[4] = {0};
    if (!host->natives.invoke(hash, args, count, all, room)) return false;
    memcpy(results, all, room * sizeof *results);
    return true;
}
static inline bool is(uint64_t hash, const uint64_t id[2]) {
    const uint64_t args[5] = {id[0], id[1]};
    uint64_t r[1] = {0};
    return ask(hash, args, 2, r, 1) && r[0] & 0xFF;
}
static inline bool place(uint64_t hash, const uint64_t id[2], uint64_t third, float out[3]) {
    const uint64_t args[] = {id[0], id[1], third};
    uint64_t r[2] = {0};
    if (!ask(hash, args, 3, r, 2)) return false;
    memcpy(out, r, 12);
    return isfinite(out[0] + out[1] + out[2]) && (out[0] != 0 || out[1] != 0 || out[2] != 0);
}
static inline float apart(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

#define PUNCH_SPEED 1.5f
#define HARD_SPEED 3.5f
bool struck_child(const uint64_t id[2]);
void struck_by(const person *p, const blow *b);
void struck_tick(float passed);
void struck_forget(void);
