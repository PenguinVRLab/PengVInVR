// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later

#define _GNU_SOURCE
#include "reload.h"
#include "module.h"

#include <math.h>
#include <stddef.h>

#define SQUEEZE 0.7f
#define LET_GO 0.4f
#define AWAY 0.27f
#define LOST_SECONDS 8
#define BLINK_SECONDS 0.5f
#define HABIT_SECONDS 1
#define IDLE_SECONDS 20
#define NOTCH 0.01f
#define FOLLOWS 0.025f
#define BODY_SLACK 0.7f
#define BODY_TURNS 0.35f
#define LOOKS_AWAY 0.6f
#define LOOKS_DOWN 0.35f
#define BENT_SLACK 0.03f
#define HIP_FOLLOWS 0.15f

static vec minus(vec a, vec b) { return (vec){a.x - b.x, a.y - b.y, a.z - b.z}; }
static float dot(vec a, vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float length(vec a) { return sqrtf(dot(a, a)); }
static vec along(vec at, vec way, float far) { return (vec){at.x + far * way.x, at.y + far * way.y, at.z + far * way.z}; }
static vec back_of(turn q) { return (vec){2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x), 1 - 2 * (q.x * q.x + q.y * q.y)}; }
static vec up_of(turn q) { return (vec){2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)}; }

static float wrapped(double angle) { return (float)(angle - 2 * M_PI * round(angle / (2 * M_PI))); }

static void follow_body(reload *r, const reload_view *v, float dt) {
    const vec back = back_of(v->head_way);
    if (r->body_known && fabsf(back.y) > LOOKS_AWAY) return;
    const float head = (float)atan2(back.x, back.z);
    const float off = r->body_known ? wrapped((double)head - r->body) : 0;
    if (!r->body_known) r->body = head;
    else {
        const float left = fmaxf(0, fminf(BODY_SLACK, fabsf(off)) - (BODY_TURNS * dt));
        r->body = wrapped((double)head - copysignf(left, off));
    }
    r->body_known = true;
}

static void follow_torso(reload *r, const reload_view *v, float dt) {
    if (!r->over_known) {
        r->over = v->head, r->tall = v->head.y, r->over_known = true;
        return;
    }
    float dx = v->head.x - r->over.x, dz = v->head.z - r->over.z, far = sqrtf(dx * dx + dz * dz);
    if (back_of(v->head_way).y > LOOKS_DOWN) {
        if (v->head.y > r->tall) r->tall = v->head.y;
    } else {
        const float comes = far > 0 ? fminf(1, HIP_FOLLOWS * dt / far) : 1;
        r->over.x += dx * comes, r->over.z += dz * comes;
        dx *= 1 - comes, dz *= 1 - comes, far *= 1 - comes;
        r->tall = fmaxf(v->head.y, r->tall - HIP_FOLLOWS * dt);
    }
    const float low = fminf(r->tall - v->head.y + BENT_SLACK, TORSO), most = sqrtf(TORSO * TORSO - (TORSO - low) * (TORSO - low));
    if (far > most) r->over.x = v->head.x - dx * most / far, r->over.z = v->head.z - dz * most / far, far = most;
    r->over.y = v->head.y + TORSO - sqrtf(TORSO * TORSO - far * far);
}

static vec beside(const reload *r, const reload_view *v, vec hand, float side) {
    (void)v;
    const vec d = minus(hand, r->over);
    return (vec){side * (d.x * cosf(r->body) - d.z * sinf(r->body)), d.y, -d.x * sinf(r->body) - d.z * cosf(r->body)};
}

static bool in_pouch(vec p, float room, float top, int where) {
    const float inner = where == POUCH_AT_HIP ? POUCH_INNER : -FRONT_ACROSS;
    return p.y > -POUCH_BOTTOM - room && p.y < -top && p.x > inner - room && p.x < POUCH_OUTER + room &&
           fabsf(p.z) < POUCH_DEEP + room;
}

static bool at_pouch(vec p, int where) {
    if (p.y > -POUCH_HIGH || p.y < (-POUCH_LOW)) return false;
    const bool hip = p.x > POUCH_INNER && p.x < POUCH_FAR && p.z > -POUCH_BACK && p.z < POUCH_FRONT;
    const bool front = p.x > -FRONT_ACROSS && p.x < FRONT_FAR && p.z > -FRONT_NEAR && p.z < FRONT_REACH;
    return (where != POUCH_AT_FRONT && hip) || (where != POUCH_AT_HIP && front);
}

static float from_well(const reload_hand *gun, vec hand, vec *well) {
    const vec fist = along(gun->at, back_of(gun->way), WELL), back = up_of(gun->way);
    *well = along(fist, back, -fminf(fmaxf(-dot(minus(hand, fist), back), 0), WELL_AHEAD));
    return length(minus(hand, *well));
}

static bool at_well(const reload_hand *gun, vec head, vec hand, float *far) {
    vec well;
    *far = from_well(gun, hand, &well);
    if (*far < GUN_REACH) return true;
    const vec sight = minus(well, head), off = minus(hand, well);
    const float away = length(sight), deep = away > 0.1f ? dot(off, sight) / away : INFINITY;
    return fabsf(deep) < SEEN_DEEP && dot(off, off) - deep * deep < SEEN_BESIDE * SEEN_BESIDE;
}

static float from_slide(const reload_hand *gun, vec hand) {
    const vec back = up_of(gun->way), over = along(gun->at, back_of(gun->way), -GRAB);
    const float on = dot(minus(hand, over), back);
    return length(minus(hand, along(over, back, fmaxf(-GRAB_AHEAD, fminf(GRAB_BEHIND, on))))) + 0;
}

static void go(reload *r, reload_step to) {
    r->step = to;
    r->idle = r->lost = 0;
    r->on_slide = r->pulling = r->back = r->away = r->apart = false;
    if (to == RELOAD_CARRY) r->carried = 0, r->nearest = INFINITY;
}

static void stop(reload *r, reload_output *out, const char *why) {
    if (r->step != RELOAD_REST) {
        out->stopped = why;
        r->dry = false;
        out->cue = CUE_DROP;
    }
    go(r, RELOAD_REST);
}

void reload_update(reload *r, const reload_input *in, reload_output *out) {
    *out = (reload_output){0};
    const bool other_gun = r->weapon != in->weapon;
    const bool other_rules = r->mode != in->mode || r->left_handed != in->left_handed;
    const bool reloaded = in->clip > r->clip;
    const int last = in->keeps_last && in->capacity > 2 ? 1 : 0;
    if (other_gun || in->clip > last || in->kind != WEAPON_MAGAZINE) r->dry = false;
    else if (in->clip < r->clip) r->dry = true;
    r->weapon = in->weapon;
    r->mode = in->mode;
    r->left_handed = in->left_handed;
    r->clip = in->clip;
    r->at_hip = r->at_gun = false;
    const int room = in->capacity - in->clip, most = room < in->spare ? room : in->spare;
    const bool can = most > 0 || (room <= 0 && in->capacity > 0 && in->spare > 0 && in->kind == WEAPON_MAGAZINE && in->mode == RELOAD_FULL);

    const char *why = in->stop;
    if (!why && other_gun) why = "another gun is in hand";
    if (!why && other_rules) why = "the setting changed";
    if (!why && (in->mode <= RELOAD_OFF || in->mode >= RELOAD_MODES || in->kind == WEAPON_LEFT_TO_THE_GAME))
        why = "the game reloads this one";
    if (!why && !(in->dt >= 0 && in->dt < 1)) why = "the game stood still";
    if (!why && reloaded) why = "the game loaded the gun";
    if (!why && !can && r->step != RELOAD_REST) why = "nothing to load";
    if (why) {
        stop(r, out, why);
        r->stale = true;
        r->blink = false;
        r->over_known = false;
        return;
    }

    const reload_hand *gun = &in->view.hand[!in->left_handed], *other = &in->view.hand[in->left_handed];
    if (!in->view.head_known || !gun->held || !other->held || !sound(in->view.head, in->view.head_way) ||
        !sound(gun->at, gun->way) || !sound(other->at, other->way)) {
        r->blink = r->blink || !r->stale;
        r->stale = true;
        r->lost += in->dt;
        if (r->lost > LOST_SECONDS) {
            stop(r, out, "a controller was lost");
            r->blink = false;
        }
        return;
    }
    const bool blinked = r->blink && r->lost <= BLINK_SECONDS;
    r->lost = 0;
    r->blink = false;

    const bool was_squeezed = r->squeezed, was_pressed = r->pressed, was_in_pouch = r->in_pouch;
    const bool known = !r->stale || blinked;
    r->stale = false;
    r->squeezed = other->squeeze > (was_squeezed || !known ? LET_GO : SQUEEZE);
    r->pressed = gun->button;
    const bool grabs = known && r->squeezed && !was_squeezed, presses = known && r->pressed && !was_pressed;

    follow_body(r, &in->view, in->dt);
    follow_torso(r, &in->view, in->dt);
    r->beside = beside(r, &in->view, other->at, in->left_handed ? 1 : -1);
    const vec down = back_of(gun->way);
    const float to_gun = length(minus(other->at, along(gun->at, down, WELL)));
    const float pulled = dot(minus(other->at, gun->at), up_of(gun->way));
    float far;
    const bool there = at_well(gun, in->view.head, other->at, &far);
    if (to_gun > AWAY) r->away = true;
    if (!there) r->apart = true;
    if (r->step == RELOAD_CARRY) r->carried += in->dt, r->nearest = fminf(r->nearest, far);
    const bool opens = in->mode == RELOAD_FULL && in->kind != WEAPON_SHELLS;
    const bool closed = opens && r->step == RELOAD_REST;
    const int where = in->pouch > POUCH_AT_HIP && in->pouch < POUCH_PLACES ? in->pouch : POUCH_AT_HIP;
    r->at_hip = at_pouch(r->beside, where), r->at_gun = to_gun <= AWAY;
    r->in_pouch = (closed ? r->at_hip && !r->at_gun : in_pouch(r->beside, 0, POUCH_TOP, where)) || (r->step == RELOAD_OPEN && to_gun > AWAY && in_pouch(r->beside, POUCH_ROOM, POUCH_CHEST, where));

    if (r->step != RELOAD_REST && !r->back && (r->idle += in->dt) > IDLE_SECONDS) {
        stop(r, out, "nothing was done for a while");
        out->placed = false;
        return;
    }

    const bool takes = r->step == RELOAD_OPEN || (r->step == RELOAD_REST);
    bool done = false;
    out->tried = takes && grabs && to_gun > AWAY && r->beside.y < -0.2f && r->beside.y > -1.1f && fabsf(r->beside.x) < 0.7f && fabsf(r->beside.z) < 0.6f;
    if (takes && can && r->in_pouch && !was_in_pouch) out->cue = CUE_POUCH;
    if (takes && grabs && r->in_pouch) {
        if (!can) {
            out->cue = room > 0 ? CUE_REFUSE : CUE_NONE;
            out->full = room <= 0;
        } else {
            out->cue = opens && r->step == RELOAD_REST ? CUE_SWAP : CUE_TAKE;
            go(r, RELOAD_CARRY);
        }
        return;
    }
    switch (r->step) {
    case RELOAD_REST:
        if (opens && (presses || (r->dry && most > 0))) {
            if (most > 0) go(r, RELOAD_OPEN);
            out->cue = most > 0 ? CUE_OPEN : room > 0 ? CUE_REFUSE : CUE_NONE;
        }
        break;
    case RELOAD_OPEN:
        if (presses && r->dry && (in->clip == 0 || r->idle < HABIT_SECONDS)) {
            out->cue = CUE_OPEN;
        } else if (presses) {
            go(r, RELOAD_REST);
            r->dry = false;
            out->cue = CUE_SEAT;
        } else if (grabs) {
            out->cue = CUE_MISS;
        }
        break;
    case RELOAD_CARRY:
        if (presses || (!r->squeezed && !r->away)) {
            go(r, opens ? RELOAD_OPEN : RELOAD_REST);
            out->cue = CUE_DROP;
        } else if ((r->away && to_gun < GUN_REACH) || (r->apart && there)) {
            out->placed = true;
            if (opens && (in->kind == WEAPON_BREAK || (in->slide && (in->clip == 0 || r->dry)))) {
                go(r, RELOAD_SEATED);
                out->cue = CUE_SEAT;
            } else {
                done = true;
            }
        }
        break;
    case RELOAD_SEATED:
        if (in->kind == WEAPON_BREAK) {
            done = presses;
            break;
        }
        const bool was_on = r->on_slide;
        r->on_slide = from_slide(gun, other->at) < (was_on ? GRAB_KEEP : GRAB_REACH);
        if (!r->pulling) {
            if (grabs && r->on_slide) {
                r->pulling = true;
                r->pulled_from = pulled;
                r->farthest = r->idle = 0;
                out->cue = CUE_HOLD;
            } else if (r->on_slide && !was_on) {
                out->cue = CUE_TOUCH;
            }
            break;
        }
        const float gone = pulled - r->pulled_from;
        out->pulled = fminf(fmaxf(gone, r->farthest) / PULL, 1);
        if (r->back) {
            done = !r->squeezed || gone < PULL - FOLLOWS;
        } else if (!r->squeezed) {
            r->pulling = false;
            out->cue = CUE_SLIP;
            done = false;
        } else if (gone > PULL) {
            r->back = true;
            r->idle = 0;
            out->cue = CUE_BACK;
            done = false;
        } else if (gone > r->farthest + NOTCH) {
            r->farthest = gone;
            out->cue = CUE_PULL;
        }
        break;
    }
    if (done) {
        out->load = in->kind == WEAPON_SHELLS && in->mode == RELOAD_FULL ? 1 : most > 0 ? most : 0;
        out->fresh = !out->load;
        out->cue = CUE_LOAD;
        go(r, RELOAD_REST);
        r->dry = false;
    }
}
