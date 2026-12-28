// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "aim.h"
#include "aim_core.h"
#include "body.h"
#include "controllers.h"
#include "look.h"
#include "module.h"
#include "play.h"
#include "view.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define FRESH_NS 100000000 // what one thread tells another is nothing after this
#define ASK_NS 100000000   // from one question whether the player is on foot to the next
#define TOLD_EVERY 5.0     // seconds of aiming
#define UP_AFTER 0.15      // seconds that a gun has to be up before the game aims, for one that only swings by,
#define DOWN_AFTER 0.35    // and down before it no longer does
#define WHEEL_NS 200000000  // L1 held for longer than this opens the weapon wheel
#define CENTRED 0.15f       // of the stick: it is let go of
#define REST_NS 3000000000 // a look that did not follow the head is left alone for this
#define RADIANS 0.01745329f

static struct {
    pengvin_config_id_t on, inverted, follows, edge_at, raise;
    // Script thread to camera threads.
    _Atomic float hand_yaw, hand_pitch;
    _Atomic int64_t hand_at;
    atomic_bool points, there; // there: the game's look is where the hand points
    atomic_bool engaged; // camera threads to the script thread: an aim by hand is under way
    bool pointed, hinted, on_foot; // script thread, and the next too
    bool up, with_eyes;            // the gun is up; the player sees through the character's eyes
    double up_for;                 // seconds that it has been otherwise
    int64_t looked;                // for on_foot
    _Atomic int64_t pad_at, headed_at; // headed_at: when the head was last in the camera
    atomic_bool wanted, pitch_inverted, armed; // armed: a gun is out, and where it shoots is to be seen
    atomic_bool along;             // the look may follow the head, and the body with it,
    _Atomic float edge;            // from this far on
    _Atomic float body_yaw;        // camera threads to the script thread: where it is held
    _Atomic int64_t body_at;
    atomic_bool body_aims;
    // Pad thread to camera threads and back.
    _Atomic float own;
    _Atomic float x, y;
    _Atomic int64_t steered_at;
    // Camera threads: where the look is to be. ahead: the room's direction the view is at; add the hand's to it.
    atomic_bool exact, by_hand; // the look is set and not steered; it follows the hand and not the view
    _Atomic float to_yaw, to_pitch, ahead;
    // Camera threads' own.
    aim_state state;
    aim_follow follow;
    unsigned turns; // look_turns() when the last place was given
    bool can;        // the look can be set at all,
    int strikes;     // and aims in which the camera did not follow
    int64_t rests;   // no following the head before this
    bool headed;     // the head is in the camera: the game's own crosshair is not where it aims
    int64_t frame_at;
    // Camera threads to the script thread, for the log.
    _Atomic float off_sum;
    atomic_uint off_count;
    _Atomic float behind;
    double told; // script thread
    bool turns_body; // script thread
    int misses;      // camera thread: looks tried in a row while the body goes along, and none of them it
} a;

static int64_t now_ns(void) {
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

// Asked in the middle of the game's update of the look: the hand has been read since the camera's last frame.
static bool wish(float *to_yaw, float *to_pitch) {
    const int64_t steered = atomic_load(&a.steered_at);
    if (!atomic_load(&a.exact) || !steered || now_ns() - steered >= FRESH_NS) return false;
    const bool hand = atomic_load(&a.by_hand) && atomic_load(&a.points);
    *to_yaw = hand ? atomic_load(&a.ahead) + atomic_load(&a.hand_yaw) : atomic_load(&a.to_yaw);
    *to_pitch = hand ? atomic_load(&a.hand_pitch) : atomic_load(&a.to_pitch);
    return true;
}

void aim_start(void) {
    a.can = look_start(wish);
    atomic_store(&a.exact, a.can);
    const pengvin_config_api_t *c = &host->config;
    a.on = c->register_bool(c->ctx, text("aim_by_hand"), text("Aim with your hand"),
                            text("With head look in first person: while you aim, the game looks where your gun hand points. Lower the gun to aim straight "
                                 "ahead. A white dot shows where the game aims whenever a gun is out."),
                            true, NULL, 0);
    a.raise = c->register_bool(c->ctx, text("raise_to_aim"), text("Raise the gun to aim"),
                               text("On foot in first person the game aims whenever your gun is up, so people react when you point it at them. Lower it to walk and run "
                                    "freely. Off: the game aims only while you hold the aim button."), true, NULL, 0);
    a.follows = c->register_bool(c->ctx, text("body_follows"), text("Your body turns with your head"),
                                 text("With head look in first person, on foot: when you look far to the side, the character turns along as fast as your head does."),
                                 true, NULL, 0);
    a.edge_at = c->register_float(c->ctx, text("body_edge"), text("How far you look before your body turns"),
                                  text("In degrees to the side. At 0 the body follows every turn of your head."), 30, 0, 80, 5, NULL, 0);
    a.inverted = c->register_bool(c->ctx, text("aim_inverted"), text("Invert aim"),
                                  text("When the game's own look is set to inverted."), false, NULL, 0);
}

// Where the gun points, as the head sees it.
static void barrel_seen(const reload_view *seen, const reload_hand *hand, float barrel[3]) {
    const float way[4] = {hand->way.x, hand->way.y, hand->way.z, hand->way.w};
    const float back[4] = {-seen->head_way.x, -seen->head_way.y, -seen->head_way.z, seen->head_way.w};
    float in_room[3];
    view_rotate(way, (const float[3]){0, -1, 0}, in_room); // the grip pose's -y, as the drawn gun has it
    view_rotate(back, in_room, barrel);
}

// In VR a gun that is up is one that aims. People see it on them only while the game itself aims.
static void raise(double dt, bool out) {
    bool up = out && a.on_foot && a.with_eyes && host->config.get_bool(host->config.ctx, a.raise);
    const bool may = up;
    if (up) {
        reload_view seen;
        controllers_see(&seen);
        const reload_hand *hand = &seen.hand[weapon_left_handed() ? 0 : 1];
        float barrel[3], at[2];
        up = seen.head_known && hand->held && sound(hand->at, hand->way) && sound(seen.head, seen.head_way);
        if (up) barrel_seen(&seen, hand, barrel), up = aim_points(barrel, head_tan(), head_shape(), a.up, at);
    }
    a.up_for = up == a.up ? 0 : a.up_for + (dt > 0 && dt < 0.1 ? dt : 0.1);
    if (!may) a.up = false;
    else if (a.up_for >= (up ? UP_AFTER : DOWN_AFTER)) a.up = up, a.up_for = 0;
    play_raised(a.up);
}

void aim_tick(double dt) {
    const bool on = host->config.get_bool(host->config.ctx, a.on) && head_wanted();
    atomic_store(&a.wanted, on);
    atomic_store(&a.pitch_inverted, host->config.get_bool(host->config.ctx, a.inverted));
    controllers_aim(on);
    const bool looks = head_wanted(), out = looks && weapon_out(), may = looks && host->config.get_bool(host->config.ctx, a.follows);
    atomic_store(&a.armed, out);
    const int64_t now = now_ns();
    if ((may || out) && now - a.looked >= ASK_NS) a.on_foot = game_on_foot(), a.with_eyes = game_in_first_person(), a.looked = now;
    raise(dt, out);
    a.turns_body = may && a.on_foot && a.with_eyes;
    if (may) atomic_store(&a.edge, (float)host->config.get_float(host->config.ctx, a.edge_at) * RADIANS);
    atomic_store(&a.along, a.turns_body && body_free());
    if (!a.hinted && !atomic_load(&a.exact) && now - atomic_load(&a.hand_at) < FRESH_NS && now - atomic_load(&a.pad_at) > 2000000000) {
        a.hinted = true;
        say(PENGVIN_LOG_WARN, "aim: there is no gamepad to steer with; turn on the controllers as the gamepad, or plug one in");
    }
    const unsigned count = atomic_load(&a.off_count);
    if (!count) return;
    a.told += dt > 0 && dt < 0.1 ? dt : 0.1;
    if (a.told < TOLD_EVERY) return;
    const bool exact = atomic_load(&a.exact);
    char how[48] = "steered with the stick";
    if (exact) snprintf(how, sizeof how, "set, and seen %.1f frames later", (double)atomic_load(&a.behind));
    say(PENGVIN_LOG_INFO, "aim: the game's look was %.1f degrees from the hand on average, over %u frames; %s",
        (double)(atomic_exchange(&a.off_sum, 0) / count), atomic_exchange(&a.off_count, 0), how);
    a.told = 0;
}

// The yaw of where a turn in the room points its own right: it holds while the head nods, unlike its forward.
static float yaw_of(const float turn[4]) {
    float right[3];
    view_rotate(turn, (const float[3]){1, 0, 0}, right);
    return atan2f(-right[2], right[0]);
}

bool aim_hand(bool player_ready) {
    if (!atomic_load(&a.wanted) || !player_ready) return false;
    // In a vehicle the view has to turn with it, which a view taken from the room does not.
    const int64_t now = now_ns();
    if (now - a.looked >= ASK_NS || !atomic_load(&a.engaged)) a.on_foot = game_on_foot(), a.looked = now;
    if (!a.on_foot) return false;
    reload_view seen;
    controllers_see(&seen);
    const reload_hand *hand = &seen.hand[weapon_left_handed() ? 0 : 1];
    if (!seen.head_known || !hand->held || !sound(hand->at, hand->way) || !sound(seen.head, seen.head_way)) {
        // Lost while aiming: as lowered. Giving the aim up here would throw the view to wherever the hand had the game look.
        if (!atomic_load(&a.engaged)) return false;
        a.pointed = false;
        atomic_store(&a.points, false);
        atomic_store(&a.hand_at, now_ns());
        return true;
    }
    const float head[4] = {seen.head_way.x, seen.head_way.y, seen.head_way.z, seen.head_way.w};
    float barrel[3], seen_by_head[3], at[2];
    barrel_seen(&seen, hand, seen_by_head);
    const float tan_v = head_tan(), shape = head_shape();
    const bool points = aim_points(seen_by_head, tan_v, shape, a.pointed, at);
    if (points != a.pointed)
        say(PENGVIN_LOG_INFO, "aim: %s", points ? "the gun points at the screen" : "the gun is lowered: the game aims straight ahead");
    a.pointed = points;
    if (points) { // where it points, no further out than the picture's edge
        const float there[3] = {at[0] * tan_v * shape, at[1] * tan_v, -1}, length = hypotf(hypotf(there[0], there[1]), there[2]);
        view_rotate(head, there, barrel);
        atomic_store(&a.hand_yaw, aim_wrap(atan2f(-barrel[0], -barrel[2]) - yaw_of(head)));
        atomic_store(&a.hand_pitch, asinf(fmaxf(-1, fminf(1, barrel[1] / length))));
    }
    atomic_store(&a.points, points);
    atomic_store(&a.hand_at, now_ns());
    return true;
}

// The game's camera has z up: heading 0 is +y, and it grows to the left.
static bool heading(const float camera[], float *yaw, float *pitch) {
    const float *forward = camera + 4;
    *yaw = atan2f(-forward[0], forward[1]);
    *pitch = atan2f(forward[2], hypotf(forward[0], forward[1]));
    return isfinite(*yaw + *pitch);
}

#define MISSES 4  // looks tried, half a second each, before the body is left alone for a while
#define STRIKES 3 // aims in a row in which the camera went with no look: from then on it is steered

void aim_camera(head_view *v, const float base[], const float look[], bool stepping) {
    aim_state *s = &a.state;
    a.headed = v->part >= 0.99f;
    if (!a.headed) { // the head is not in the camera: a cutscene, a menu, head look off
        *s = (aim_state){0};
        a.frame_at = 0;
        atomic_store(&a.steered_at, 0), atomic_store(&a.body_at, 0);
        atomic_store(&a.engaged, false);
        atomic_store(&a.there, false);
        return;
    }
    atomic_store(&a.headed_at, now_ns());
    float yaw, pitch, base_yaw, base_pitch;
    if (!heading(look, &yaw, &pitch) || !heading(base, &base_yaw, &base_pitch)) return;
    if (stepping) {
        const int64_t now = now_ns();
        const bool hand = atomic_load(&a.wanted) && now - atomic_load(&a.hand_at) < FRESH_NS;
        float ahead[3];
        view_rotate(v->turn, (const float[3]){0, 0, -1}, ahead);
        const aim_in in = {.dt = a.frame_at ? (float)(now - a.frame_at) / 1e9f : 0, .yaw = yaw, .pitch = pitch, .hand = hand,
                           .points = atomic_load(&a.points), .hand_yaw = atomic_load(&a.hand_yaw),
                           .hand_pitch = atomic_load(&a.hand_pitch), .head_yaw = yaw_of(v->turn),
                           .head_pitch = asinf(fmaxf(-1, fminf(1, ahead[1]))), .own = atomic_load(&a.own),
                           .along = atomic_load(&a.along) && a.can && a.strikes < STRIKES && now >= a.rests, .edge = atomic_load(&a.edge)};
        a.frame_at = now;
        const aim_mode was = s->mode;
        aim_out out;
        aim_step(s, &in, &out);
        look_camera(yaw, pitch);
        atomic_store(&a.engaged, s->mode == AIM_ON);
        atomic_store(&a.there, s->mode == AIM_ON && in.points && out.off < 2);
        if (s->mode != was && s->mode != AIM_OFF) {
            a.follow = (aim_follow){0}, a.turns = look_turns();
            look_again();
            atomic_store(&a.exact, a.can && a.strikes < STRIKES);
            if (s->mode == AIM_ON && was != AIM_BACK) say(PENGVIN_LOG_INFO, "aim: the gun hand has the aim");
        }
        if (out.steers && atomic_load(&a.exact)) {
            const bool turned = look_turns() != a.turns, there = aim_follows(&a.follow, in.dt, yaw, pitch);
            a.turns = look_turns();
            atomic_store(&a.behind, a.follow.behind);
            if (!there) {
                look_tell();
                const bool along = s->mode == AIM_ALONG; // something of the game holds the look: that is no fault of it
                const bool other = look_next() && !(along && ++a.misses >= MISSES);
                if (!other && along) a.rests = now + REST_NS, a.misses = 0;
                else if (!other) atomic_store(&a.exact, false), a.strikes++;
                a.follow = (aim_follow){0};
                if (along && !other) say(PENGVIN_LOG_INFO, "body: the game holds its look at %.1f, and it was to be at %.1f: left alone for a while", (double)(yaw / RADIANS), (double)(out.yaw / RADIANS));
                else
                say(other ? PENGVIN_LOG_INFO : PENGVIN_LOG_WARN, "aim: the game's camera does not go where its look is set (%s; it is at %.1f, %.1f and was to be at %.1f, %.1f): %s",
                    turned ? "it was turned" : "the game did not update it where expected", (double)yaw * 57.29578, (double)pitch * 57.29578,
                    (double)out.yaw * 57.29578, (double)out.pitch * 57.29578, other ? "another of its looks is tried" : "from here on with the stick");
            } else if (a.follow.count > 60) a.strikes = a.misses = 0;
            aim_sent(&a.follow, out.yaw, out.pitch);
        }
        if (out.steers && atomic_load(&a.along) && atomic_load(&a.exact))
            atomic_store(&a.body_yaw, out.yaw), atomic_store(&a.body_aims, s->mode != AIM_ALONG), atomic_store(&a.body_at, now);
        else atomic_store(&a.body_at, 0);
        if (s->mode == AIM_OFF && was != AIM_OFF && was != AIM_ALONG) say(PENGVIN_LOG_INFO, "aim: the view is the game's again");
        if (out.steers) {
            atomic_store(&a.x, out.x);
            atomic_store(&a.y, atomic_load(&a.pitch_inverted) ? -out.y : out.y);
            atomic_store(&a.to_yaw, out.yaw), atomic_store(&a.to_pitch, out.pitch);
            atomic_store(&a.ahead, s->view + in.head_yaw);
            atomic_store(&a.by_hand, s->mode == AIM_ON);
            atomic_store(&a.steered_at, now);
            if (s->mode == AIM_ON) atomic_store(&a.off_sum, atomic_load(&a.off_sum) + out.off), atomic_fetch_add(&a.off_count, 1);
        } else atomic_store(&a.steered_at, 0);
    }
    if (s->mode == AIM_OFF && !(s->weight > 0)) return;
    v->level += (1 - v->level) * s->weight;
    // About the line straight up, before the head: the camera is level by now as far as the weight has come.
    const float by = aim_turn(s, base_yaw), half = by / 2;
    const float h[4] = {v->turn[0], v->turn[1], v->turn[2], v->turn[3]}, sine = sinf(half), cosine = cosf(half);
    v->turn[0] = cosine * h[0] + sine * h[2];
    v->turn[1] = cosine * h[1] + sine * h[3];
    v->turn[2] = cosine * h[2] - sine * h[0];
    v->turn[3] = cosine * h[3] - sine * h[1];
    // The lean is measured along the camera's right and forward, which the turn moves too.
    const float right = v->lean[0], ahead = v->lean[1];
    v->lean[0] = right * cosf(by) - ahead * sinf(by);
    v->lean[1] = right * sinf(by) + ahead * cosf(by);
}

bool aim_mark(const float written[], const float look[], float fov, float mark[2]) {
    if (a.state.mode != AIM_ON && a.state.mode != AIM_BACK && !(a.headed && atomic_load(&a.armed))) return false;
    const float way[3] = {look[4], look[5], look[6]};
    aim_place(written, way, tanf(fov * 3.14159265f / 360), head_shape(), mark);
    return true;
}

bool aim_body(float *yaw, bool *aims) {
    const int64_t at = atomic_load(&a.body_at);
    *aims = atomic_load(&a.body_aims);
    *yaw = atomic_load(&a.body_yaw);
    return at && now_ns() - at < FRESH_NS;
}

bool aim_turns_body(void) { return a.turns_body; }

bool aim_there(void) { return atomic_load(&a.there); }

bool aim_wanted(void) { return atomic_load(&a.wanted); }

void aim_pad(uint32_t slot, pengvin_pad_t *pad) {
    static float own; // PengVIn's input thread: the hardest of all the pads' sticks
    static struct { int64_t since; bool pushed; } wheels[4]; // since when L1 is held; pushed: for the wheel, and not let go of yet
    const int64_t now = now_ns();
    atomic_store(&a.pad_at, now);
    // While L1 is held the right stick points at a weapon in the wheel: it is the game's, and turns no view. Whoever closes
    // the wheel has it pushed still, and that is no turn either.
    const bool held = pad->buttons & PENGVIN_PAD_LEFT_SHOULDER, centred = hypotf(pad->right_x, pad->right_y) < CENTRED;
    if (slot < 4) {
        if (!held) wheels[slot].since = 0;
        else if (!wheels[slot].since) wheels[slot].since = now;
        if (centred) wheels[slot].pushed = false;
        else if (held && now - wheels[slot].since > WHEEL_NS) wheels[slot].pushed = true;
    }
    const bool pushed = slot < 4 && wheels[slot].pushed;
    const float turns = (held || pushed) ? 0 : pad->right_x;
    if (slot == 0 || fabsf(turns) > fabsf(own)) own = turns;
    atomic_store(&a.own, own);
    if (pushed && !held && now - atomic_load(&a.headed_at) < FRESH_NS) pad->right_x = pad->right_y = 0; // nor by the game
    const int64_t steered = atomic_load(&a.steered_at);
    if (!steered || now - steered >= FRESH_NS || held) return;
    const bool exact = atomic_load(&a.exact); // then the stick would only turn it away again
    pad->right_x = exact ? 0 : atomic_load(&a.x);
    pad->right_y = exact ? 0 : atomic_load(&a.y);
}
