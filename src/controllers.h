// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The two hand controllers, read on the headset's thread and handed to the game's.
#ifndef PVVR_CONTROLLERS_H
#define PVVR_CONTROLLERS_H

#include "reload.h"

#ifndef XR_NO_PROTOTYPES
#define XR_NO_PROTOTYPES
#endif
#include <openxr/openxr.h>

// In what controllers_see gives, a hand's `held` says: it is awake, its position is known, and the headset saw it within
// the last second. Cameras often lose a hand at the hip while its own motion sensors still know where it is. `squeeze` is
// the grip, and the trigger only on a controller that has no grip; neither it nor the button depends on `held`.

// The game's thread.
void controllers_want(bool on);            // until this is on, the headset is asked for nothing
void controllers_aim(bool on);             // or this, for aiming by hand
void controllers_own(bool on);             // or this, for the character's own hands
void controllers_see(reload_view *view);   // the newest; empty when the headset's thread has gone quiet
void controllers_buzz(int hand, float strength, uint32_t ms);

// ---- Playing the whole game with them (play.c, pad.c)

// A gap is held through while it is short, so that the game sees none; after a longer one everything is let go, and has to be
// pressed anew. So a held press is neither lost to a gap nor doubled by it.
// One hand, as pressed now. A press that the reload could want too has a number, so that it gets one owner.
typedef struct {
    bool awake;    // the headset hears from it, seen or not
    bool bare;     // it has no second face button and no stick: the simple controller
    float x, y;    // the stick; up is positive
    float trigger; // 0 to 1
    bool closed;   // the grip, or the trigger of a controller without one: what takes ammunition
    bool lower, upper, stick, menu; // lower is A or X: what opens the gun
    bool pair;     // both face buttons, pressed together: that is neither of the two
    uint32_t closed_n, lower_n;     // which press it is, counted from 1
} play_hand;
typedef struct { play_hand hand[2]; } play_view;

void controllers_play(bool on);         // any thread: as controllers_want, for these; until this is on they are not read
bool controllers_held(play_view *view); // any thread. False: nothing was heard from the headset for a quarter of a second
bool controllers_seen(play_view *view); // the game's thread: what went with the last controllers_see. False: not playing
bool controllers_wanted(void);          // any thread: the reload by hand is on
void controllers_rumble(float left, float right); // any thread: until the next call. A reload's buzz goes before it

// Who a numbered press belongs to, until the hand lets go. The first to ask for it gets it; PRESS_OPEN only looks.
typedef enum { PRESS_OPEN, PRESS_GAME, PRESS_RELOAD } press_owner;
typedef enum { PRESS_CLOSED, PRESS_LOWER, PRESS_KINDS } press_kind;
press_owner controllers_settle(int hand, press_kind kind, uint32_t n, press_owner wish);

#define CONTROLLER_FUNCTIONS(X)                                                                                         \
    X(StringToPath) X(CreateActionSet) X(CreateAction) X(SuggestInteractionProfileBindings) X(AttachSessionActionSets)  \
    X(CreateActionSpace) X(SyncActions) X(GetActionStatePose) X(GetActionStateFloat) X(GetActionStateBoolean)           \
    X(ApplyHapticFeedback) X(LocateSpace)

// One session's. All zero to begin with; the runtime frees what it holds with the session and the instance.
typedef struct { // the face buttons of one hand, lower and upper: each waits a moment for the other
    bool seen;                  // the frame before had them too
    int64_t since[2];           // when it went down, 0: it is open
    int64_t from[2], until[2];  // the last press, once it is let go of: as long as it was, and as late as the wait
    bool out[2];                // it is known to be itself, and is pressed
    bool paired, over;          // they came together, until both are open; and one of them has been let go of
    int64_t pair_until;
} controller_faces;
typedef struct {
    int tries, wait, faults; // set-ups that failed, frames until the next, frames in a row that failed
    bool on, attached, over, numb;
#define X(name) PFN_xr##name name;
    CONTROLLER_FUNCTIONS(X)
#undef X
    XrActionSet set;
    XrAction pose, squeeze, trigger, button, buzz, firm, x, y, upper, stick, menu;
    play_hand was[2];     // the presses of the last frame
    controller_faces faces[2];
    int64_t heard[2];
    int64_t shook[2], busy[2]; // when the game's rumble was last sent on, and until when a buzz has the hand
    XrPath side[2];
    XrSpace space[2];
    XrTime tracked[2]; // when the headset last saw each hand; 0: not since it woke
    int seen; // which hands the log was last told of, and when
    int64_t said;
} controllers;

// The headset's thread, once per frame of a running session. A failure leaves the picture alone.
void controllers_frame(controllers *c, PFN_xrGetInstanceProcAddr get, XrInstance instance, XrSession session, XrSpace head,
                       XrSpace room, XrTime at);

#endif
