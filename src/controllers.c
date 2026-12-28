// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The controllers as OpenXR actions: where each hand is, everything on it that can be pressed, and its vibration. They
// are set up the first time the reload by hand or playing with them wants it, never before: a session takes one set of
// actions for its whole life, so all of them are in it from then on. What nobody wants is not read.

#define _GNU_SOURCE
#include "controllers.h"
#include "module.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TRIES 5         // for the set-up, this many frames apart
#ifndef TRY_FRAMES
#define TRY_FRAMES 90
#endif
#define FAULTS 100      // frames in a row that fail before the hands are given up
#define UNSEEN_NS 1000000000 // a hand the cameras lost is still where its motion sensors say, for this long
#define QUIET_NS 250000000 // what the hands did longer ago than this says nothing of now, and what they pressed is let go
#define BLINK_NS (90000000) // so long a hand may be silent in between, or a call fail, and still press

static struct {
    atomic_bool wanted, play, aim, own;
    _Atomic uint32_t buzz[2]; // strength in thousandths << 16 | milliseconds
    _Atomic uint32_t rumble;  // the game's, in thousandths: left << 16 | right
    pthread_mutex_t lock;     // newest, pressed, when
    reload_view newest;
    play_view pressed;
    int64_t when;
    uint32_t presses[2][PRESS_KINDS]; // the headset's thread only; goes on over its sessions, or a new press would pass for an old one
    pthread_mutex_t settling; // settled
    struct { uint32_t n; press_owner owner; } settled[2][PRESS_KINDS];
} s = {.lock = PTHREAD_MUTEX_INITIALIZER, .settling = PTHREAD_MUTEX_INITIALIZER};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

// ---- The game's thread

void controllers_want(bool on) { atomic_store(&s.wanted, on); }
void controllers_aim(bool on) { atomic_store(&s.aim, on); }
void controllers_own(bool on) { atomic_store(&s.own, on); }

static play_view with; // what was pressed in the view that controllers_see gave

void controllers_see(reload_view *view) {
    static reload_view last; // the headset's thread is at it right now: what it said a moment ago will do
    static int64_t when;
    if (pthread_mutex_trylock(&s.lock) == 0) {
        last = s.newest;
        with = s.pressed;
        when = s.when;
        pthread_mutex_unlock(&s.lock);
    }
    *view = when && now_ns() - when < QUIET_NS ? last : (reload_view){0};
}

bool controllers_seen(play_view *view) {
    *view = with;
    return atomic_load(&s.play);
}

void controllers_buzz(int hand, float strength, uint32_t ms) {
    atomic_store(&s.buzz[hand], (uint32_t)(strength * 1000) << 16 | ms);
}

// ---- Any thread

void controllers_play(bool on) { atomic_store(&s.play, on); }
bool controllers_wanted(void) { return atomic_load(&s.wanted); }

bool controllers_held(play_view *view) {
    pthread_mutex_lock(&s.lock);
    *view = s.pressed;
    const int64_t when = s.when;
    pthread_mutex_unlock(&s.lock);
    if (atomic_load(&s.play) && when && (now_ns() - when < QUIET_NS)) return true;
    *view = (play_view){0};
    return false;
}

void controllers_rumble(float left, float right) {
    atomic_store(&s.rumble, (uint32_t)(left * 1000) << 16 | (uint32_t)(right * 1000));
}

press_owner controllers_settle(int hand, press_kind kind, uint32_t n, press_owner wish) {
    pthread_mutex_lock(&s.settling);
    press_owner owner = PRESS_GAME; // an older press: the hand has let go of it since, and nobody took it
    if ((int32_t)(n - s.settled[hand][kind].n) > 0) { // a new one
        owner = wish;
        if (wish != PRESS_OPEN) s.settled[hand][kind].n = n, s.settled[hand][kind].owner = wish;
    } else if (n == s.settled[hand][kind].n) {
        owner = s.settled[hand][kind].owner;
    }
    pthread_mutex_unlock(&s.settling);
    return owner;
}

// ---- The headset's thread

static const char *failed(const char *what, XrResult r) {
    static _Thread_local char line[96];
    snprintf(line, sizeof line, "%s: XrResult %d", what, r);
    return line;
}
#define XR(call, ...) do { const XrResult r_ = c->call(__VA_ARGS__); if (XR_FAILED(r_)) return failed("xr" #call, r_); } while (0)

static const char *make_action(controllers *c, XrAction *made, XrActionType type, const char *name, const char *label) {
    if (*made) return NULL;
    XrActionCreateInfo info = {.type = XR_TYPE_ACTION_CREATE_INFO, .actionType = type, .countSubactionPaths = 2,
                               .subactionPaths = c->side};
    snprintf(info.actionName, sizeof info.actionName, "%s", name);
    snprintf(info.localizedActionName, sizeof info.localizedActionName, "%s", label);
    XR(CreateAction, c->set, &info, made);
    return NULL;
}

// What a controller calls its parts; NULL: it has none. The Index has no menu button, and its grip is felt from the
// lightest touch: a hand that only holds the controller has it closed, so for playing the force is what counts.
static const struct { const char *profile, *squeeze, *trigger, *button[2], *upper[2], *menu, *firm; bool stick; } KINDS[] = {
    {"/interaction_profiles/khr/simple_controller", NULL, "select/click", {"menu/click", "menu/click"}, {NULL, NULL}, NULL, NULL, false},
    {"/interaction_profiles/oculus/touch_controller", "squeeze/value", "trigger/value", {"x/click", "a/click"}, {"y/click", "b/click"}, "menu/click", NULL, true},
    {"/interaction_profiles/valve/index_controller", "squeeze/value", "trigger/value", {"a/click", "a/click"}, {"b/click", "b/click"}, "trackpad/force", "squeeze/force", true},
};

// Taken up again where it failed: a set is attached to a session once, and never changed after.
static const char *start(controllers *c, PFN_xrGetInstanceProcAddr get, XrInstance instance, XrSession session) {
#define X(name)                                                                                                         \
    if (XR_FAILED(get(instance, "xr" #name, (PFN_xrVoidFunction *)&c->name)) || !c->name) return "the runtime lacks xr" #name;
    CONTROLLER_FUNCTIONS(X)
#undef X
    static const char *const SIDE[] = {"/user/hand/left", "/user/hand/right"};
    for (int i = 0; i < 2; i++) XR(StringToPath, instance, SIDE[i], &c->side[i]);
    const XrActionSetCreateInfo set = {.type = XR_TYPE_ACTION_SET_CREATE_INFO, .actionSetName = "hands",
                                       .localizedActionSetName = "Hands"};
    if (!c->set) XR(CreateActionSet, instance, &set, &c->set);
    const char *why = make_action(c, &c->pose, XR_ACTION_TYPE_POSE_INPUT, "hand", "Hand");
    if (!why) why = make_action(c, &c->squeeze, XR_ACTION_TYPE_FLOAT_INPUT, "squeeze", "Hold");
    if (!why) why = make_action(c, &c->trigger, XR_ACTION_TYPE_FLOAT_INPUT, "trigger", "Trigger");
    if (!why) why = make_action(c, &c->button, XR_ACTION_TYPE_BOOLEAN_INPUT, "open_gun", "Open the gun");
    if (!why) why = make_action(c, &c->buzz, XR_ACTION_TYPE_VIBRATION_OUTPUT, "buzz", "Vibration");
    if (!why) why = make_action(c, &c->firm, XR_ACTION_TYPE_FLOAT_INPUT, "firm", "Hold firmly");
    if (!why) why = make_action(c, &c->x, XR_ACTION_TYPE_FLOAT_INPUT, "stick_x", "Stick, left and right");
    if (!why) why = make_action(c, &c->y, XR_ACTION_TYPE_FLOAT_INPUT, "stick_y", "Stick, up and down");
    if (!why) why = make_action(c, &c->upper, XR_ACTION_TYPE_BOOLEAN_INPUT, "upper", "Upper button");
    if (!why) why = make_action(c, &c->stick, XR_ACTION_TYPE_BOOLEAN_INPUT, "stick_click", "Stick click");
    if (!why) why = make_action(c, &c->menu, XR_ACTION_TYPE_BOOLEAN_INPUT, "menu", "Menu");
    if (why) return why;

    XrResult last = XR_SUCCESS;
    int known = 0;
    bool fewer = false; // a runtime that refuses a part refuses them all: then what the reload needs, by itself
    for (size_t k = 0; k < sizeof KINDS / sizeof *KINDS && !c->attached; k++) {
        XrActionSuggestedBinding use[24];
        uint32_t count = 0;
        for (int i = 0; i < 2; i++) {
            const bool stick = KINDS[k].stick && !fewer;
            const struct { XrAction action; const char *kind, *part; } parts[] = {
                {c->pose, "input", "grip/pose"}, {c->squeeze, "input", KINDS[k].squeeze}, {c->trigger, "input", KINDS[k].trigger},
                {c->button, "input", KINDS[k].button[i]}, {c->buzz, "output", "haptic"},
                {c->x, "input", stick ? "thumbstick/x" : NULL}, {c->y, "input", stick ? "thumbstick/y" : NULL},
                {c->stick, "input", stick ? "thumbstick/click" : NULL}, {c->upper, "input", fewer ? NULL : KINDS[k].upper[i]},
                {c->menu, "input", fewer || i ? NULL : KINDS[k].menu}, {c->firm, "input", fewer ? NULL : KINDS[k].firm}};
            for (size_t p = 0; p < sizeof parts / sizeof *parts; p++) {
                if (!parts[p].part) continue;
                char path[96];
                snprintf(path, sizeof path, "%s/%s/%s", SIDE[i], parts[p].kind, parts[p].part);
                use[count].action = parts[p].action;
                XR(StringToPath, instance, path, &use[count++].binding);
            }
        }
        XrInteractionProfileSuggestedBinding all = {.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING,
                                                    .countSuggestedBindings = count, .suggestedBindings = use};
        XR(StringToPath, instance, KINDS[k].profile, &all.interactionProfile);
        const XrResult r = c->SuggestInteractionProfileBindings(instance, &all); // a runtime may not know a controller
        if (XR_FAILED(r)) last = r;
        else known++;
        fewer = XR_FAILED(r) && KINDS[k].stick && !fewer;
        k -= fewer; // the same one once more
    }
    if (!known && !c->attached) return failed("xrSuggestInteractionProfileBindings", last);
    const XrSessionActionSetsAttachInfo attach = {.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO, .countActionSets = 1,
                                                  .actionSets = &c->set};
    if (!c->attached) XR(AttachSessionActionSets, session, &attach);
    c->attached = true;
    for (int i = 0; i < 2; i++) {
        const XrActionSpaceCreateInfo space = {.type = XR_TYPE_ACTION_SPACE_CREATE_INFO, .action = c->pose,
                                               .subactionPath = c->side[i], .poseInActionSpace.orientation.w = 1};
        if (!c->space[i]) XR(CreateActionSpace, session, &space, &c->space[i]);
    }
    return NULL;
}

// Where a space is. Known: its place and its way are valid; tracked: the headset sees it, rather than its own sensors.
static const char *locate(controllers *c, XrSpace space, XrSpace room, XrTime at, bool *known, bool *tracked, vec *where, turn *way) {
    XrSpaceLocation l = {.type = XR_TYPE_SPACE_LOCATION};
    XR(LocateSpace, space, room, at, &l);
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    *known = (l.locationFlags & valid) == valid;
    *tracked = l.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    *where = (vec){l.pose.position.x, l.pose.position.y, l.pose.position.z};
    *way = (turn){l.pose.orientation.x, l.pose.orientation.y, l.pose.orientation.z, l.pose.orientation.w};
    return NULL;
}

// The cameras lose a hand at the hip, but its motion sensors do not: for a while that position will do. Later it is a guess.
static const char *locate_hand(controllers *c, int i, XrSpace room, XrTime at, reload_hand *hand) {
    bool known, tracked;
    const char *why = locate(c, c->space[i], room, at, &known, &tracked, &hand->at, &hand->way);
    if (why) return why;
    if (tracked) c->tracked[i] = at;
    hand->held = known && c->tracked[i] && at - c->tracked[i] <= UNSEEN_NS;
    return NULL;
}

// Between `least` and 1; what is not a number is nothing.
static float within(float least, float v) {
    return v > least ? v < 1 ? v : 1 : v == v ? least : 0;
}

static const char *read_float(controllers *c, XrSession session, int i, XrAction action, bool *active, float *value) {
    const XrActionStateGetInfo get = {.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = action, .subactionPath = c->side[i]};
    XrActionStateFloat state = {.type = XR_TYPE_ACTION_STATE_FLOAT};
    XR(GetActionStateFloat, session, &get, &state);
    *active = state.isActive;
    *value = state.isActive ? within(-1, state.currentState) : 0;
    return NULL;
}

static const char *read_button(controllers *c, XrSession session, int i, XrAction action, bool *active, bool *value) {
    const XrActionStateGetInfo get = {.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = action, .subactionPath = c->side[i]};
    XrActionStateBoolean state = {.type = XR_TYPE_ACTION_STATE_BOOLEAN};
    XR(GetActionStateBoolean, session, &get, &state);
    *active = state.isActive;
    *value = state.isActive && state.currentState;
    return NULL;
}

// The two face buttons as one hand means them: together they are a press of their own, and no thumb gets to both at once. So
// each is told only when the other has not come for a moment, or when it is let go of.
#define PAIR_NS 50000000
static void faces(controller_faces *f, bool lower, bool upper, int64_t now, play_hand *p) {
    const bool is[2] = {lower, upper};
    for (int k = 0; k < 2; k++)
        if (is[k] && !f->since[k]) f->since[k] = now, f->out[k] = false;
    if (!f->seen && !f->paired) f->out[0] = is[0], f->out[1] = is[1]; // held already when the hand comes: nobody presses them now, so nothing waits
    f->seen = true;
    if (is[0] && is[1] && !f->paired && !f->out[0] && !f->out[1]) f->paired = true, f->over = false, f->pair_until = now + PAIR_NS;
    if (!(is[0] && is[1])) f->over = true;
    for (int k = 0; k < 2; k++) {
        if (is[k] && !f->paired && now - f->since[k] >= PAIR_NS) f->out[k] = true;
        if (!is[k] && f->since[k]) {
            if (!f->paired) f->from[k] = f->out[k] ? now : f->since[k] + PAIR_NS, f->until[k] = now + PAIR_NS;
            f->since[k] = 0, f->out[k] = false;
        }
    }
    if (!is[0] && !is[1]) f->paired = false;
    p->lower = f->out[0] || (now >= f->from[0] && now < f->until[0]);
    p->upper = f->out[1] || (now >= f->from[1] && now < f->until[1]);
    p->pair = (f->paired && !f->over) || now < f->pair_until;
}

// The rest of a hand, for playing with it. On an Index the reload then takes the force of the grip too.
static const char *watch_play(controllers *c, XrSession session, int i, reload_hand *hand, bool grip, bool trigger, float pull, bool lower,
                              play_hand *p) {
    bool firm, x, y, upper, stick, menu, high = false;
    float force;
    const char *why = read_float(c, session, i, c->firm, &firm, &force);
    if (!why) why = read_float(c, session, i, c->x, &x, &p->x);
    if (!why) why = read_float(c, session, i, c->y, &y, &p->y);
    if (!why) why = read_button(c, session, i, c->upper, &upper, &high);
    if (!why) why = read_button(c, session, i, c->stick, &stick, &p->stick);
    if (!why) why = read_button(c, session, i, c->menu, &menu, &p->menu);
    if (why) return why;
    if (firm) hand->squeeze = force < 0.6f ? force / 0.6f : 1;
    p->awake = grip || trigger || lower || x || upper;
    p->bare = !grip;
    p->trigger = pull;
    const play_hand *was = &c->was[i];
    if (!p->awake) return c->faces[i].seen = false, NULL; // a gap: what was pressed before it is held on to
    if (upper) faces(&c->faces[i], hand->button, high, now_ns(), p), hand->button = p->lower;
    else p->lower = hand->button; // no second button to wait for
    p->closed = hand->squeeze > (was->closed ? 0.4f : 0.7f); // the reload's own two marks, so that both see one press
    s.presses[i][PRESS_CLOSED] += p->closed && !was->closed;
    s.presses[i][PRESS_LOWER] += p->lower && !was->lower;
    return NULL;
}

static bool shake(controllers *c, XrSession session, int i, float strength, int64_t ns) {
    const XrHapticActionInfo which = {.type = XR_TYPE_HAPTIC_ACTION_INFO, .action = c->buzz, .subactionPath = c->side[i]};
    const XrHapticVibration how = {.type = XR_TYPE_HAPTIC_VIBRATION, .duration = ns, .frequency = XR_FREQUENCY_UNSPECIFIED,
                                   .amplitude = strength};
    const XrResult shook = c->ApplyHapticFeedback(session, &which, (const XrHapticBaseHeader *)&how);
    if (XR_FAILED(shook) && !c->numb) say(PENGVIN_LOG_WARN, "controllers: %s; the reload goes on", failed("xrApplyHapticFeedback", shook));
    c->numb = XR_FAILED(shook); // a hand that cannot shake still reloads
    return !c->numb;
}

static const char *watch(controllers *c, XrSession session, XrSpace head, XrSpace room, XrTime at, reload_view *v, play_view *pressed) {
    const bool play = atomic_load(&s.play);
    const XrActiveActionSet active = {.actionSet = c->set};
    const XrActionsSyncInfo sync = {.type = XR_TYPE_ACTIONS_SYNC_INFO, .countActiveActionSets = 1, .activeActionSets = &active};
    XR(SyncActions, session, &sync); // out of focus is a success, with every action inactive
    bool tracked;
    const char *why = locate(c, head, room, at, &v->head_known, &tracked, &v->head, &v->head_way);
    for (int i = 0; i < 2 && !why; i++) {
        reload_hand *hand = &v->hand[i];
        XrActionStateGetInfo get = {.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = c->pose, .subactionPath = c->side[i]};
        XrActionStatePose pose = {.type = XR_TYPE_ACTION_STATE_POSE};
        XR(GetActionStatePose, session, &get, &pose);
        XrActionStateFloat squeeze = {.type = XR_TYPE_ACTION_STATE_FLOAT}, trigger = {.type = XR_TYPE_ACTION_STATE_FLOAT};
        XrActionStateBoolean button = {.type = XR_TYPE_ACTION_STATE_BOOLEAN};
        get.action = c->squeeze;
        XR(GetActionStateFloat, session, &get, &squeeze);
        get.action = c->trigger;
        XR(GetActionStateFloat, session, &get, &trigger);
        get.action = c->button;
        XR(GetActionStateBoolean, session, &get, &button);
        const float grip = squeeze.isActive ? within(0, squeeze.currentState) : 0, pull = trigger.isActive ? within(0, trigger.currentState) : 0;
        hand->squeeze = squeeze.isActive ? grip : pull;
        hand->trigger = pull;
        hand->button = button.isActive && button.currentState;
        if (!pose.isActive) c->tracked[i] = 0;
        else why = locate_hand(c, i, room, at, hand);

        if (!why && play) why = watch_play(c, session, i, hand, squeeze.isActive, trigger.isActive, pull, button.isActive, &pressed->hand[i]);

        const bool awake = pose.isActive || squeeze.isActive || trigger.isActive || button.isActive;
        const uint32_t buzz = atomic_exchange(&s.buzz[i], 0); // one for a hand that is away is gone, not kept for its return
        if (!awake) continue;
        const int64_t now = now_ns();
        if (buzz) {
            c->busy[i] = now + (buzz & 0xFFFF) * 1000000ll;
            shake(c, session, i, (float)(buzz >> 16) / 1000, (buzz & 0xFFFF) * 1000000ll);
            continue;
        }
        const uint32_t both = atomic_load(&s.rumble), level = i ? both & 0xFFFF : both >> 16;
        if (!play || !level || now < c->busy[i] || now - c->shook[i] < 50000000) continue;
        c->shook[i] = now; // a little longer than until the next one: it ends by itself when the game or this thread stops
        shake(c, session, i, (float)level / 1000, 100000000);
    }
    return why;
}

void controllers_frame(controllers *c, PFN_xrGetInstanceProcAddr get, XrInstance instance, XrSession session, XrSpace head,
                       XrSpace room, XrTime at) {
    if (!(atomic_load(&s.wanted) || atomic_load(&s.play) || atomic_load(&s.aim) || atomic_load(&s.own)) || c->over || (c->wait > 0 && c->wait--)) return;
    const char *why = NULL;
    reload_view v = {0};
    play_view pressed = {0};
    if (!c->on) {
        why = start(c, get, instance, session);
        c->on = !why;
        c->wait = why ? TRY_FRAMES : 0;
        c->over = why && ++c->tries == TRIES;
    }
    if (c->on) {
        why = watch(c, session, head, room, at, &v, &pressed);
        if (why) v = (reload_view){0};
        for (int i = 0; i < 2; i++) {
            const int64_t now = now_ns();
            if (!why && pressed.hand[i].awake) c->heard[i] = now;
            else pressed.hand[i] = c->heard[i] && now - c->heard[i] < BLINK_NS ? c->was[i] : (play_hand){0};
            pressed.hand[i].closed_n = s.presses[i][PRESS_CLOSED];
            pressed.hand[i].lower_n = s.presses[i][PRESS_LOWER];
            c->was[i] = pressed.hand[i];
        }
        c->faults = why ? c->faults + 1 : 0;
        c->over = c->faults == FAULTS;
    }
    if (c->over) say(PENGVIN_LOG_WARN, "controllers: %s; there is no reload by hand in this headset session", why);
    if (c->over && atomic_load(&s.play)) say(PENGVIN_LOG_WARN, "pad: and the game cannot be played with the controllers in it");
    const int seen = 1 + v.hand[0].held + 2 * v.hand[1].held;
    if (c->on && !why && seen != c->seen && now_ns() - c->said > 2000000000) {
        static const char *const WHICH[] = {"none in sight", "the left one in sight", "the right one in sight", "both in sight"};
        say(PENGVIN_LOG_INFO, "controllers: %s", WHICH[seen - 1]);
        c->seen = seen;
        c->said = now_ns();
    }
    pthread_mutex_lock(&s.lock);
    s.newest = v;
    s.pressed = pressed;
    s.when = now_ns();
    pthread_mutex_unlock(&s.lock);
}
