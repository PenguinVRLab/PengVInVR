// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_CONTROLLERS_H
#define PVVR_CONTROLLERS_H

#include "reload.h"

#ifndef XR_NO_PROTOTYPES
#define XR_NO_PROTOTYPES
#endif
#include <openxr/openxr.h>

void controllers_want(bool on);
void controllers_aim(bool on);
void controllers_own(bool on);
void controllers_see(reload_view *view);
void controllers_buzz(int hand, float strength, uint32_t ms);

typedef struct {
    bool awake;
    bool bare;
    float x, y;
    float trigger;
    bool closed;
    bool lower, upper, stick, menu;
    bool pair;
    uint32_t closed_n, lower_n;
} play_hand;
typedef struct { play_hand hand[2]; } play_view;

void controllers_play(bool on);
bool controllers_held(play_view *view);
bool controllers_seen(play_view *view);
bool controllers_wanted(void);
void controllers_rumble(float left, float right);

typedef enum { PRESS_OPEN, PRESS_GAME, PRESS_RELOAD } press_owner;
typedef enum { PRESS_CLOSED, PRESS_LOWER, PRESS_KINDS } press_kind;
press_owner controllers_settle(int hand, press_kind kind, uint32_t n, press_owner wish);

#define CONTROLLER_FUNCTIONS(X)                                                                                         \
    X(StringToPath) X(CreateActionSet) X(CreateAction) X(SuggestInteractionProfileBindings) X(AttachSessionActionSets)  \
    X(CreateActionSpace) X(SyncActions) X(GetActionStatePose) X(GetActionStateFloat) X(GetActionStateBoolean)           \
    X(ApplyHapticFeedback) X(LocateSpace)

typedef struct {
    bool seen;
    int64_t since[2];
    int64_t from[2], until[2];
    bool out[2];
    bool paired, over;
    int64_t pair_until;
} controller_faces;
typedef struct {
    int tries, wait, faults;
    bool on, attached, over, numb;
#define X(name) PFN_xr##name name;
    CONTROLLER_FUNCTIONS(X)
#undef X
    XrActionSet set;
    XrAction pose, squeeze, trigger, button, buzz, firm, x, y, upper, stick, menu;
    play_hand was[2];
    controller_faces faces[2];
    int64_t heard[2];
    int64_t shook[2], busy[2];
    XrPath side[2];
    XrSpace space[2];
    XrTime tracked[2];
    int seen;
    int64_t said;
} controllers;

void controllers_frame(controllers *c, PFN_xrGetInstanceProcAddr get, XrInstance instance, XrSession session, XrSpace head,
                       XrSpace room, XrTime at);

#endif
