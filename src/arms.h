// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The game's three functions the arm test needs, in one place. What they take is not known yet: until it is, the arm test
// is not ready, and none of them is called.
#ifndef PVVR_ARMS_H
#define PVVR_ARMS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Names, numbers and offsets are for game version 1.0.2.1. The arguments are guesses, all of them.
#define SET_IK_TARGET 0x903113263CD8863Eu      // at 0x04BD7220
#define SET_PED_CAN_ARM_IK 0xEC4B37BE93C4B292u // at 0x04BD7EF0
#define LAST_DRAWN_PLACE 0x7F9A6E15A1DEBEEDu   // at 0x03C0B570

// Which of them are known. The module never calls one that is not. Only the tests set this from outside.
enum { TARGET_READ = 1, ALLOW_READ = 2, DRAWN_READ = 4 };
#ifndef ARM_SHAPES
#define ARM_SHAPES 0
#endif

typedef struct { uint64_t cell[2]; } person; // a person is two cells

enum { LEFT_ARM, RIGHT_ARM, ARMS };

// A place is two cells, three floats and a gap, as in other functions.
static inline void place_cells(uint64_t cells[2], const float at[3]) {
    cells[1] = 0;
    memcpy(cells, at, 3 * sizeof *at);
}

// A guess: person, part, entity to hold on to, its bone, place, flags, blend in, blend out.
static inline size_t target_cells(uint64_t c[16], person who, int arm, const float at[3]) {
    memset(c, 0, 16 * sizeof *c); // no entity, so the place is in the world
    c[0] = who.cell[0], c[1] = who.cell[1];
    c[2] = arm == RIGHT_ARM ? 4 : 3;
    place_cells(c + 6, at);
    return 11;
}

// A guess: person, yes or no.
static inline size_t allow_cells(uint64_t c[16], person who) {
    c[0] = who.cell[0], c[1] = who.cell[1], c[2] = 1;
    return 3;
}

// A guess: like GET_WORLD_POSITION_OF_ENTITY_BONE, person and bone index, giving a place.
static inline size_t drawn_cells(uint64_t c[16], person who, uint32_t bone) {
    c[0] = who.cell[0], c[1] = who.cell[1], c[2] = bone;
    return 3;
}

#endif
