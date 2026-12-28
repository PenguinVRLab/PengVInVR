// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The controllers as a gamepad: the grips are its shoulders and the triggers its triggers. Two controls belong to both the
// game and the reload by hand: what takes ammunition (the free hand's grip) and what opens the gun (the gun hand's A or X).
// Each press of them gets one owner, before either acts on it, and keeps it until the hand lets go. Nothing here can stick: what is not seen pressed now is not pressed, but for
// a press that ended before its owner was known, which is played for PULSE_NS, and a shot, which the game has to see.

#define _GNU_SOURCE
#include "play.h"
#include "hands.h"
#include "module.h"

#include <math.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_NS 100000000   // for the reload to say whose a press is; the game's thread may stand still
#define GRAB_NS 100000000   // a grab at nothing the reload knows: L1 for so long, however long the hand stays closed
#define GAP_NS 30000000     // between two taps that are played one after the other
#define PULSE_NS 60000000
#define ASIDE_NS 500000000  // nobody plays between two others for less than this
#define DEAD 0.08f          // of the stick, around its middle
#define PULLED 0.1f         // a trigger is pressed from here on
#define LOOSE 0.05f         // and let go here
#define FIRES 0.35f         // the same for a gun, but for the first pull of a finger that had let go. One that shoots fast lets go halfway, and is pulling again
#define RESTS 0.25f
#define TURNS 2             // ticks of the game: between them it has looked at the pad once
#define SHOWN_NS 100000000  // or this long, which is a frame of any game that can be played, if it stands still
#define READY_NS 100000000  // a pull that fired nothing is shown anew after so long at least, and twice as long as this gun takes to fire,
#define UNKNOWN_NS 300000000 // or so long, if it has not fired yet,
#define READY_TURNS 3       // and so many ticks: one to be seen, one for the round, one to be counted
#define FIRST_NS 300000000  // no longer than this after the finger,
#define KEPT_NS 600000000   // no longer than this after the finger: a later shot is nobody's
#define RECENT_NS 1000000000 // a gun that fired so lately may not be ready yet; else it is being raised, and is left to that: so is one that takes longer than it used to, a second on
#define STILL_NS 150000000  // the game's thread stands still
#define FOOT_NS 100000000   // between questions whether the player is on foot
#define FOOT_LASTS_NS 300000000
// The game's clock stands, and the game is paused: it has not moved for so long, in so many ticks after one another. One tick
// that finds the clock where the tick before left it is no pause: the game runs on, and the aim and the gun's trigger
// stay as they are.
#define STOOD_NS 150000000
#define STOOD_TICKS 3
#define BUSY_NS 500000000 // no aim by a raised gun for so long after the run or the weapon wheel button
#define HALF 0.1f           // of the trigger's way: a finger that turned round
#define TOLD_NS 10000000000
#define AIMED_NS 500000000   // the game has raised the gun by then, if it was told to aim so long ago
#define SLOW_NS 300000000    // a finger that was on the trigger for longer before the pull only rested there
#define NO_SHOT_NS 2000000000 // a pull whose round has not gone by then fired nothing
#define RING_NS 250000000    // the right stick's click, held for so long, opens the weapon wheel; shorter, it is nothing
#define TELLS_NS 2000000000  // for so long there are words about the weapon wheel, or the D-pad
#define PUZZLES_NS 1000000000 // and again when the D-pad is held for so long: it may be somebody who wants to walk
#define MENU_NS 500000000    // the game's thread is not heard of: a menu, or loading
#define SLIP_NS 300000000    // at an open gun a grip shorter than this missed what it was to take: it opens no wheel
#define WALKS 0.35f         // the left stick, from here on: the player moves
#define GET_GAME_TIMER 0x582C0998B0981713u
#define IS_CONTROL_PRESSED 0x6A8DA5B50C5DE432u // (0, the control's name) yes or no
#define INPUT_ATTACK 0x07CE1E61u

// What ends the aim of a gun that is up, for the log. The first is the one nothing else was found for.
enum { LET_HANDS, LET_LOWERED, LET_LATE, LET_ELSEWHERE, LET_CLOCK, LET_FOOT, LET_OPEN, LET_EMPTY, LET_BUSY, LETS };
static struct {
    _Atomic int64_t ticked, near; // when the game's thread was last here, and until when a grip would take ammunition
    atomic_bool elsewhere;        // a menu or the phone gets what is pressed
    atomic_bool ring, still;      // the setting; and the game's clock stands: a menu
    atomic_bool wheel;            // the weapon wheel is open by the right stick's click
    atomic_uint away;             // 1 + the number of a free hand's squeeze that was away from the pouch and the gun, the gun closed
    atomic_uint grabs;            // for the log
    unsigned told_away;           // the script thread's: how often it has said where such a hand was
    atomic_uint lowers, pairs[2], took; // for the log: A to the game, X+Y and A+B together, A that took a weapon from the wheel
    atomic_uint wheel_a;          // 1 + the number of the press of A that took a weapon in it: not the reload's
    atomic_uint wheels, dpads[2]; // for the log: how often the click opened the wheel, and the Menu button had the D-pad off and on;
    atomic_uint shorts;           // and how often the click was too short for the wheel
    _Atomic uint32_t turns;       // the game's ticks
    _Atomic int64_t on_foot;      // until when the trigger is a gun's
    _Atomic int64_t open;         // until when that gun is open, and does not fire
    _Atomic int64_t empty;        // until when the hands are empty, and closed ones are fists
    _Atomic int64_t raised;       // until when the gun is up, and the game is to aim
    atomic_int why;               // why the trigger is no gun's, while it is not: LET_ELSEWHERE, LET_CLOCK, LET_FOOT or LET_HANDS
    atomic_uint let_go[LETS];     // for the log: how often the aim of a gun that is up ended, by what;
    atomic_uint ticks, stood, off_foot; // the game's ticks with a hand awake, those with its clock where the tick before left it, and with the player not on foot;
    atomic_uint asides;           // how often what is pressed went to somebody else;
    _Atomic int64_t asked_most;   // the longest PengVIn went without asking for the pads;
    _Atomic int64_t aims_since;   // since when the game is told to aim, by whatever; 0: it is not;
    atomic_uint aimed, drops;     // ticks in which it was told so for a while, and how often the game stopped aiming in them
    _Atomic int64_t punched;      // when a fist last hit somebody,
    _Atomic uint32_t punch_turn;  // and in which tick
    atomic_uint pulls, lost, half[2]; // for the log; half: pulls, releases that were not far enough
    atomic_uint aims, kept, points;   // aims by the left trigger, those that were the reload's or a fist's instead, and by raising the gun
    atomic_uint lightest, loosest;    // in thousandths: of the pulls the lightest, and what the finger went back to at most
    _Atomic int64_t shot_finger, shot_aims, shot_at; // of the last pull that the game was shown: the finger, the aim, and when; written in this order
    atomic_bool waits;
    atomic_uint loaded;                    // the gun, if it could fire
    _Atomic int64_t gone_at, round_at;     // shot_at of the last pull whose round has gone; and when any last did
    _Atomic int64_t usual;                 // from a pull that is shown to its round, by the last few of this gun with the aim held; 0: not known
    _Atomic int64_t said_fire, said_rest;  // when the game last said that the trigger is pulled, and that it is not
    // The game's thread only.
    play_view before;
    struct { int64_t finger, first, at, said; bool aimed; int rounds, ticks; } pull; // the one that waits for its round, shown first and last at; at 0: none
    int64_t pull_at; // the last one taken from shot_at
    int gone;        // weapon_fired() a tick ago
    uint32_t gun;    // whose `usual` it is
    struct { unsigned shots, ticks; int64_t finger, said, round, most; } times[2]; // [1]: with the aim held already. Sums, in ns
    unsigned nothing, again; // pulls without a round; and how often one was shown anew
    uint32_t judged[2][PRESS_KINDS];
    uint64_t clock;
    bool stands; // the game's clock: the game is paused
    bool same;   // it has the number of the tick before, which alone is no pause
    int64_t moved;        // when it last had another, by our clock
    unsigned row, row_most; // ticks since then; for the log, the most of them
    int64_t tick_most; // for the log: the longest from one tick to the next
    bool game_aimed;   // a tick ago the game said the character aims, and had long been told to
    bool asked;  // the reload looked at the hands in this tick
    bool foot, fires;       // on foot; the game says the player fires
    int saw, rounds;        // how often that began; -1: it does not say. And weapon_fired() when the log was last told
    int64_t looked, told;
} s = {.lightest = 1000};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

// ---- The gamepad

// Left, right; then the same with the gun hand's grip held.
static const uint32_t BUTTONS[ON_ALL][2] = {
    [ON_LOWER] = {PENGVIN_PAD_X, PENGVIN_PAD_A}, [ON_UPPER] = {PENGVIN_PAD_Y, PENGVIN_PAD_B}, [ON_STICK] = {PENGVIN_PAD_LEFT_THUMB, 0},
    [ON_MENU] = {PENGVIN_PAD_MENU, PENGVIN_PAD_MENU}, [ON_PAIR] = {PENGVIN_PAD_VIEW, PENGVIN_PAD_MENU},
};

static void move_stick(float x, float y, float *to_x, float *to_y) {
    const float far = sqrtf(x * x + y * y);
    if (!(far > DEAD)) return;
    const float scale = (far < 1 ? (far - DEAD) / (1 - DEAD) : 1) / far;
    *to_x = x * scale;
    *to_y = y * scale;
}

// Whether the control is newly pressed. It has to be seen open once after a loss.
static bool press(play_control *c, bool now_down, int64_t now) {
    if (!now_down) {
        c->armed = true;
        c->down = c->taken = false;
        return false;
    }
    if (c->down || !c->armed) return false;
    *c = (play_control){.armed = true, .down = true, .since = now};
    return true;
}

// Whether a press is played now. The owner of a shared one is asked for until there is one.
static bool played(play_control *c, int hand, press_kind kind, int64_t now) {
    if (c->waiting) {
        press_owner owner = controllers_settle(hand, kind, c->n, PRESS_OPEN);
        const bool late = now - c->since > WAIT_NS || now - atomic_load(&s.ticked) > WAIT_NS || !controllers_wanted();
        if (owner == PRESS_OPEN && late) owner = controllers_settle(hand, kind, c->n, PRESS_GAME);
        if (owner != PRESS_OPEN) c->waiting = false;
        if (owner == PRESS_RELOAD && c->down) c->taken = true;
        if (owner == PRESS_GAME && !c->down) c->until = now + PULSE_NS;
    }
    return (c->down && !c->waiting && !c->taken) || now < c->until;
}

// For the log: how far the finger goes, and what of that counts.
static void measure(play_shot *f, bool down, float pull) {
    const float v = down ? pull : -pull;
    if (down != f->was) {
        const unsigned way = (unsigned)lroundf(1000 * (down ? -f->far : f->far));
        if (down) atomic_fetch_add(&s.pulls, 1);
        if (down ? way > atomic_load(&s.loosest) : way < atomic_load(&s.lightest)) atomic_store(down ? &s.loosest : &s.lightest, way);
        f->was = down;
        f->far = f->back = v;
        return;
    }
    if (f->back < f->far - HALF && v > f->back + HALF) atomic_fetch_add(&s.half[down], 1), f->back = v;
    f->back = fminf(f->back, v);
    if (v >= f->far) f->far = f->back = v;
}

// What the game is shown of the gun's trigger. `pulled`: it went down just now.
static bool shoot(play_shot *f, bool pulled, bool down, float pull, int64_t finger, bool aimed, int64_t now) {
    const uint32_t turn = atomic_load(&s.turns);
    if (!f->on) {
        const float v = down ? pull : -pull;
        *f = (play_shot){.on = true, .out = down, .turn = turn, .since = now, .last = now, .asked = now, .from = finger, .was = down, .far = v, .back = v};
        return f->out;
    }
    measure(f, down, pull);
    if (pulled) f->owed = true, f->asks = now, f->comes = finger;
    else if (f->owed && !down && now - f->asks > KEPT_NS) f->owed = false;
    const bool seen = atomic_load(f->out ? &s.said_fire : &s.said_rest) > f->since;
    const bool shown = seen || turn - f->turn >= TURNS || now - f->since > SHOWN_NS;
    if (!shown) return f->out;
    if (!f->out) {
        if (f->owed && f->asks == f->asked && atomic_load(&s.gone_at) == f->last) f->owed = false; // it has fired after all
        if (!f->owed) return false;
        f->owed = false, f->asked = f->asks, f->from = f->comes, f->last = now;
    } else {
        // The gun is loaded, the game goes on, and the round of this pull has not gone.
        const bool fails = atomic_load(&s.loaded) && now - atomic_load(&s.ticked) < STILL_NS && (atomic_load(&s.gone_at) != f->since);
        const bool recent = now - atomic_load(&s.round_at) < RECENT_NS, kept = fails && now - f->asked < (recent ? KEPT_NS : FIRST_NS);
        // Only with the gun up: else the game raises it first, and the round is on its way.
        const int64_t usual = atomic_load(&s.usual) * 2, ready = !usual ? UNKNOWN_NS : usual > READY_NS ? usual : READY_NS;
        const bool tried = recent && aimed && (now - f->since >= ready) && (turn - f->turn >= READY_TURNS);
        if (kept && !tried) return true;
        if (kept && !f->owed) f->owed = true, f->asks = f->asked, f->comes = f->from; // the same pull once more
        else if (down && !(f->owed)) return true;
    }
    f->out = !f->out;
    f->turn = turn;
    f->since = now;
    return f->out;
}

enum { TO_NONE, TO_UP, TO_RIGHT, TO_DOWN, TO_LEFT, TO_ALL };
static int points(const play_hand *h, int was) {
    const float x = fabsf(h->x), y = fabsf(h->y);
    if (!(hypotf(x, y) > (was ? 0.3f : 0.5f))) return TO_NONE;
    const bool before = was == TO_LEFT || was == TO_RIGHT, side = !was ? x > y : before ? 1.3f * x > y : x > 1.3f * y;
    return side ? h->x > 0 ? TO_RIGHT : TO_LEFT : h->y > 0 ? TO_UP : TO_DOWN;
}

static const uint32_t SIDES[TO_ALL] = {[TO_UP] = PENGVIN_PAD_DPAD_UP, [TO_RIGHT] = PENGVIN_PAD_DPAD_RIGHT, [TO_DOWN] = PENGVIN_PAD_DPAD_DOWN, [TO_LEFT] = PENGVIN_PAD_DPAD_LEFT};

// The right stick's click. It is never R3: that looks behind. `both`: what recentres is on its way.
static void click(play *p, const play_hand *h, bool wheels, bool both, bool menu, int64_t now, pengvin_pad_t *pad) {
    play_control *c = &p->on[1][ON_STICK];
    play_ring *r = &p->ring;
    if (press(c, h->stick, now)) {
        if (r->wheel) r->wheel = false, c->taken = true; // takes the weapon
        else c->waiting = true;
    }
    if (c->waiting) {
        if (both) c->waiting = false;
        else if (!c->down) { // short, or in a menu, which has no weapon wheel: nothing. A thumb that turns the view presses down now and then
            c->waiting = false;
            atomic_fetch_add(&s.shorts, 1);
        } else if (wheels && !menu && now - c->since > RING_NS) {
            c->waiting = false, c->taken = true;
            *r = (play_ring){.wheel = true, .told = now + TELLS_NS};
            atomic_fetch_add(&s.wheels, 1);
            controllers_buzz(1, 0.5f, 30);
        }
    }
    if (r->wheel) pad->buttons |= PENGVIN_PAD_LEFT_SHOULDER;
}

// The left controller's Menu button: the left stick is the D-pad from one press to the next. It is not Start: both of the right hand's
// buttons together are.
static void menu_button(play *p, const play_hand *h, int64_t now) {
    if (!press(&p->on[0][ON_MENU], h->menu, now)) return;
    p->dpad = !p->dpad, p->dpad_told = now + TELLS_NS;
    atomic_fetch_add(&s.dpads[p->dpad], 1);
    controllers_buzz(0, p->dpad ? 0.6f : 0.3f, p->dpad ? 60 : 20);
}

// The left stick: it walks, or is the D-pad.
static void left_stick(play *p, const play_hand *h, int64_t now, pengvin_pad_t *pad) {
    if (!(hypotf(h->x, h->y) > 2 * DEAD)) p->walks = p->crosses = false, p->cross = 0;
    else if (!p->walks && !p->crosses) p->crosses = p->dpad, p->walks = !p->dpad, p->crossed = now;
    if (p->crosses) pad->buttons |= SIDES[p->cross = points(h, p->cross)];
    else move_stick(h->x, h->y, &pad->left_x, &pad->left_y);
}

static void update(play *p, const play_view *view, bool left_handed, int64_t now, pengvin_pad_t *pad) {
    *pad = (pengvin_pad_t){0};
    if (left_handed != p->left_handed) { // what is held means something else now: from the beginning
        *p = (play){.left_handed = left_handed};
        view = NULL;
    }
    const int gun = left_handed ? 0 : 1;
    for (int i = 0; i < 2; i++)
        if (!view || !view->hand[i].awake) memset(p->on[i], 0, sizeof p->on[i]); // controllers.c has held it through a short gap
    const bool there = view && view->hand[gun].awake;
    if (!there) {
        if (p->shot.on) atomic_fetch_add(&s.lost, 1);
        p->shot = (play_shot){0};
    }
    if (!view || !view->hand[1].awake) p->ring = (play_ring){0}; // nobody could take a weapon
    if (!view || !view->hand[0].awake) p->dpad = false; // nobody could turn it off
    if (!view) return;

    const play_hand *l = &view->hand[0], *r = &view->hand[1];
    const bool all = l->awake && r->awake && l->closed && r->closed && l->stick && r->stick;
    const bool any = (l->awake && (l->closed || l->stick)) || (r->awake && (r->closed || r->stick));
    p->recentring = all || (p->recentring && any);
    if (p->recentring) {
        memset(p->on, 0, sizeof p->on); // what is still held has to be let go of before it counts again
        p->shot = (play_shot){0};
        p->ring = (play_ring){0};
        if (all) pad->buttons = PLAY_RECENTRE;
        return;
    }

    const bool empty = now < atomic_load(&s.empty);
    const int64_t punch = now - atomic_load(&s.punched);
    if (atomic_load(&s.punched) && punch < 4 * PULSE_NS && (punch < PULSE_NS || atomic_load(&s.turns) - atomic_load(&s.punch_turn) < TURNS)) pad->buttons |= PENGVIN_PAD_X;

    play_control *grip = &p->on[gun][ON_CLOSED];
    if (view->hand[gun].awake) press(grip, view->hand[gun].closed && !view->hand[gun].bare, now);
    const bool rings = atomic_load(&s.ring);
    const bool menu = atomic_load(&s.elsewhere) || atomic_load(&s.still) || now - atomic_load(&s.ticked) > MENU_NS;
    if (!rings) p->ring = (play_ring){0};

    for (int i = 0; i < 2; i++) {
        const play_hand *h = &view->hand[i];
        play_control *on = p->on[i];
        if (!h->awake) continue;
        if (i) { // in the weapon wheel what the stick pointed at last stays pointed at: the thumb may go to A
            play_ring *w = &p->ring;
            const float far = hypotf(h->x, h->y);
            if (w->wheel && far > 0.5f) w->x = h->x, w->y = h->y, w->pointed = true;
            const bool stays = w->wheel && w->pointed && !(far > 2 * DEAD);
            move_stick(stays ? w->x : h->x, stays ? w->y : h->y, &pad->right_x, &pad->right_y);
        }
        else left_stick(p, h, now, pad);

        const bool is[ON_ALL] = {[ON_LOWER] = h->lower, [ON_UPPER] = h->upper, [ON_STICK] = h->stick, [ON_MENU] = h->menu, [ON_PAIR] = h->pair};
        if (i == 1) click(p, h, rings, l->stick || (l->closed && r->closed), menu, now, pad);
        if (i == 0 && !h->bare) menu_button(p, h, now);
        for (int k = ON_LOWER; k < ON_ALL; k++) {
            if (k == ON_STICK && i == 1) continue;
            if (k == ON_MENU && i == 0 && !h->bare) continue;
            if (k == ON_LOWER && on[k].down && on[k].n != h->lower_n) on[k].down = false; // let go of and pressed again, unseen
            // A tap the game has not had yet, or has only just had, is not run over by the next press. That one waits its turn, and is a
            // tap itself if it was let go of meanwhile. (Before that, the second of two quick taps could swallow the first at a low frame rate.)
            const bool busy = !on[k].down && (on[k].waiting || (on[k].until && now < on[k].until + GAP_NS));
            bool began = false;
            if (busy) on[k].owed |= is[k];
            else if (on[k].owed && !is[k]) on[k] = (play_control){.armed = true, .since = now, .until = k == ON_LOWER && i == gun ? 0 : now + PULSE_NS}, began = true;
            else on[k].owed = false, began = press(&on[k], is[k], now);
            if (began && i == 1 && k == ON_LOWER && p->ring.wheel) { // A takes the weapon, and is nothing else
                p->ring.wheel = false, on[k].taken = true, on[k].n = h->lower_n;
                atomic_store(&s.wheel_a, h->lower_n + 1);
                atomic_fetch_add(&s.took, 1);
                began = false;
            }
            if (began) {
                if (k == ON_PAIR) atomic_fetch_add(&s.pairs[i], 1);
                if (k == ON_LOWER && i == 1) atomic_fetch_add(&s.lowers, 1);
                on[k].button = BUTTONS[k][i];
                if (h->bare) on[k].button = i ? PENGVIN_PAD_A : PENGVIN_PAD_MENU; // its one button is called menu
                on[k].waiting = k == ON_LOWER && i == gun;
                on[k].n = h->lower_n;
            }
            if (played(&on[k], i, PRESS_LOWER, now)) pad->buttons |= on[k].button;
        }

        const bool fires = i == gun && now < atomic_load(&s.on_foot);
        play_control *const its = &on[ON_TRIGGER];
        if (h->trigger <= LOOSE) its->rested = true;
        // A gun's first pull counts as early as any trigger, and is then let go of as one, until it was a firm one.
        const float from = fires && !(its->rested && !empty) ? FIRES : PULLED;
        const bool pulls = h->trigger > (its->down ? fires && its->firm ? RESTS : LOOSE : from);
        if (i == gun) { // fires: it waits for nothing
            if (h->trigger <= LOOSE) p->finger = 0;
            else if (!p->finger) p->finger = now;
            const bool rested = its->rested, pulled = press(its, pulls, now), down = its->down;
            if (down && (h->trigger > FIRES || !fires)) its->firm = true; // the gas is none of a gun's first pulls
            if (pulled && !rested) p->finger = now;
            if (empty) { // it fires nothing. A trigger alone is still the game's, a moment later: the grip may be closing with it
                play_control *t = &on[ON_TRIGGER];
                p->shot = (play_shot){0};
                if (pulled) t->waiting = t->fist = true;
                if (t->fist && grip->down) t->waiting = false, t->taken = t->down;
                if (t->waiting && now - t->since > WAIT_NS) {
                    t->waiting = false;
                    if (!t->down) t->until = now + PULSE_NS;
                }
                if ((down && !t->waiting && !t->taken) || now < t->until) pad->right_trigger = 1;
                continue;
            }
            if (p->ring.wheel && fires && pulled) p->ring.wheel = false, on[ON_TRIGGER].taken = true; // it takes the weapon, and is no shot
            const bool open = fires && now < atomic_load(&s.open);
            if (open && down) on[ON_TRIGGER].taken = true; // still held when the gun is loaded it is no shot either
            if (open || on[ON_TRIGGER].taken) {
                p->shot = (play_shot){0};
                continue;
            }
            if (!fires) p->shot.on = false;
            const int64_t finger = p->finger && now - p->finger < SLOW_NS ? p->finger : now;
            if (fires ? shoot(&p->shot, pulled, down, h->trigger, finger, p->aims && now - p->aims >= AIMED_NS, now) : down) pad->right_trigger = fires ? 1 : h->trigger;
            continue;
        }
        play_control *closed = &on[ON_CLOSED], *trigger = &on[ON_TRIGGER];
        if (closed->down && closed->n != h->closed_n) closed->down = false;
        if (press(closed, h->closed, now)) closed->waiting = true, closed->n = h->closed_n, closed->button = rings && controllers_wanted() && !menu ? 0 : PENGVIN_PAD_LEFT_SHOULDER, closed->grabs = !closed->button;
        if (empty && closed->down && h->trigger > FIRES) closed->taken = true, closed->waiting = false; // a fist is both
        const bool slips = now < atomic_load(&s.open) && now - closed->since < SLIP_NS;
        const bool early = empty && closed->down && now - closed->since < WAIT_NS; // the trigger may come, and make it a fist
        if (!early && played(closed, i, PRESS_CLOSED, now) && !slips) {
            if (h->bare) pad->left_trigger = 1;
            else pad->buttons |= closed->button;
        }
        // Reach and squeeze: on foot, where the reload has nothing to take, hold or pull, the grip that only reloads is a grab at
        // what lies there. One short L1, however long the hand stays closed: held, L1 would open the weapon wheel.
        // It is decided once, when it is known whose the squeeze is: one made in a car is no grab on the pavement later.
        if (closed->grabs && !closed->grabbed && !closed->waiting && !early) {
            closed->grabbed = true;
            if (!closed->taken && !h->bare && now < atomic_load(&s.on_foot) && atomic_load(&s.away) == closed->n + 1) {
                closed->grab_until = now + GRAB_NS;
                atomic_fetch_add(&s.grabs, 1);
            }
        }
        if (now < closed->grab_until ) pad->buttons |= PENGVIN_PAD_LEFT_SHOULDER;
        if (h->bare) continue; // its trigger is what closes
        // A fist closes the trigger too. While the hand holds ammunition that is not aiming, and where a grip would take
        // some it may be the beginning of one: it waits for the grip a moment, and is the grip's even if that comes late.
        if (press(trigger, pulls, now)) {
            trigger->taken = closed->taken;
            trigger->waiting = trigger->fist = !trigger->taken && (empty || now < atomic_load(&s.near));
        }
        if ((trigger->fist) && closed->taken) {
            if (trigger->down && !trigger->taken) atomic_fetch_add(&s.kept, 1);
            trigger->waiting = false, trigger->taken = trigger->down;
        }
        if (trigger->waiting && !closed->waiting && now - trigger->since > WAIT_NS) {
            trigger->waiting = false;
            if (!trigger->down) trigger->until = now + PULSE_NS;
        }
        if (trigger->down && !trigger->waiting && !trigger->taken) pad->left_trigger = fmaxf(pad->left_trigger, h->trigger);
        if (now < trigger->until) pad->left_trigger = 1;
    }

    const play_control *aims = &p->on[!gun][ON_TRIGGER];
    if (aims->down && aims->since == now) atomic_fetch_add(&s.aims, 1);
    // Who runs or picks a weapon does not aim: the game would take the one for the other.
    static int64_t busy; // the pad's thread
    if (pad->buttons & (PENGVIN_PAD_LEFT_SHOULDER | PENGVIN_PAD_A)) busy = now + BUSY_NS;
    const int64_t up = atomic_load(&s.raised), foot = atomic_load(&s.on_foot);
    const bool open = now < atomic_load(&s.open);
    if (now < up && now < foot && !open && !empty && now >= busy) pad->left_trigger = 1, p->raised = true;
    else p->let = !up ? LET_LOWERED : now >= up ? LET_LATE : now >= foot ? foot ? LET_LATE : atomic_load(&s.why) : open ? LET_OPEN : empty ? LET_EMPTY : LET_BUSY;

    // The gun hand's grip. With the trigger, and empty hands, it is a fist.
    if (!view->hand[gun].awake) return;
    if (empty && p->on[gun][ON_TRIGGER].down) grip->taken = grip->down;
    if (grip->down && !grip->taken) pad->buttons |= PENGVIN_PAD_RIGHT_SHOULDER;
}

void play_update(play *p, const play_view *view, bool left_handed, int64_t now, pengvin_pad_t *pad) {
    const bool was = p->shot.on && p->shot.out, aimed = p->raised;
    p->raised = false, p->let = LET_HANDS;
    update(p, view, left_handed, now, pad);
    if (aimed && !p->raised) atomic_fetch_add(&s.let_go[p->let], 1);
    // On foot R1 is cover, and a hand that holds a gun is closed. One that was closed there is no R1 in the menu or the car that follows, either.
    if (!(pad->buttons & PENGVIN_PAD_RIGHT_SHOULDER) || p->recentring) p->no_cover = false;
    else if (now < atomic_load(&s.on_foot)) p->no_cover = true;
    if (p->no_cover ) pad->buttons &= ~(uint32_t)PENGVIN_PAD_RIGHT_SHOULDER;
    atomic_store(&s.wheel, p->ring.wheel);
    hands_click(p->ring.wheel && now < p->ring.told, p->dpad && (now < p->dpad_told || (p->crosses && now - p->crossed > PUZZLES_NS)));
    if (p->shot.on && p->shot.out && !was) {
        atomic_store(&s.shot_finger, p->shot.from);
        atomic_store(&s.shot_aims, p->aims);
        atomic_store(&s.shot_at, now);
    }
    if (!(pad->left_trigger > 0.5f)) p->aims = 0;
    else if (!p->aims) p->aims = now;
    atomic_store(&s.aims_since, p->aims);
}

void play_switch(play *p, bool away, int64_t now) {
    const bool moment = !away && now - p->aside_at < ASIDE_NS;
    if (away) atomic_fetch_add(&s.asides, 1);
    if (away) memcpy(p->aside, p->on, sizeof p->aside), p->aside_at = now;
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < ON_ALL; k++) {
            const bool same = moment && p->aside[i][k].down && !p->on[i][k].armed; // it was not seen open meanwhile
            p->on[i][k] = same ? p->aside[i][k] : (play_control){0};
        }
    p->shot = (play_shot){0};
    if (away) p->ring_aside = p->ring;
    p->ring = moment ? p->ring_aside : (play_ring){0};
}

void play_with_ring(bool on) { atomic_store(&s.ring, on); }
void play_elsewhere(bool on) { atomic_store(&s.elsewhere, on); }

// ---- The game's thread

// Whether the reload would do anything with this press: it is asked on a copy.
static bool matters(const reload_input *in, const reload *motion, int hand, press_kind kind, bool *refused) {
    reload_output with, without;
    reload a = *motion, b = *motion;
    reload_input pressed = *in, open = *in;
    if (kind == PRESS_LOWER) pressed.view.hand[hand].button = true, open.view.hand[hand].button = false;
    else pressed.view.hand[hand].squeeze = 1, open.view.hand[hand].squeeze = 0;
    reload_update(&a, &pressed, &with);
    reload_update(&b, &open, &without);
    *refused = with.cue == CUE_REFUSE || with.cue == CUE_MISS;
    return a.step != b.step || a.pulling != b.pulling || with.cue != without.cue || with.load != without.load;
}

// While the game is paused its clock stands still, and A is a menu's.
static void look_at_clock(void) {
    uint64_t now[1] = {0};
    const int64_t at = now_ns();
    if (!host->natives.invoke(GET_GAME_TIMER, NULL, 0, now, 1)) now[0] = s.clock + 1; // no answer: it runs
    s.same = now[0] == s.clock;
    s.clock = now[0];
    if (!s.same || !s.moved) s.moved = at, s.row = 0;
    else if (++s.row > s.row_most) s.row_most = s.row;
    s.stands = s.same && (s.row >= STOOD_TICKS && at - s.moved >= STOOD_NS);
    atomic_store(&s.still, s.stands);
}

void play_share(reload_input *in, const reload *motion) {
    play_view v;
    if (!controllers_seen(&v)) return; // not playing with them: the reload has them to itself, as ever
    s.asked = true;
    const int gun = in->left_handed ? 0 : 1, other = !gun;
    const play_hand *g = &v.hand[gun], *o = &v.hand[other];
    reload_hand *gun_hand = &in->view.hand[gun], *free_hand = &in->view.hand[other];
    in->keeps_last = g->awake;
    look_at_clock();
    const bool menu = s.stands || atomic_load(&s.elsewhere); // then nothing is for the reload
    bool refused = false;

    // What opens the gun, and closes it. Opening it is all that could be meant for the game instead.
    const bool pressed = s.judged[gun][PRESS_LOWER] != g->lower_n; // since the last look, maybe let go of again
    s.judged[gun][PRESS_LOWER] = g->lower_n;
    if (pressed) {
        const bool takes = gun == 1 && (atomic_load(&s.wheel) || atomic_load(&s.wheel_a) == g->lower_n + 1); // a weapon in the wheel
        bool ours = !takes && matters(in, motion, gun, PRESS_LOWER, &refused) && !menu;
        if (motion->step == RELOAD_REST) {
            const play_hand *left = &v.hand[0];
            const bool walks = left->x * left->x + left->y * left->y > WALKS * WALKS;
            ours = ours && !walks;
        }
        controllers_settle(gun, PRESS_LOWER, g->lower_n, ours ? PRESS_RELOAD : PRESS_GAME);
    }
    const bool button = controllers_settle(gun, PRESS_LOWER, g->lower_n, PRESS_OPEN) == PRESS_RELOAD;
    gun_hand->button = (g->lower || pressed) && button;

    // What takes ammunition, holds it and pulls the slide. Where it can only be refused it aims, and the reload sees it for
    // this one moment, to say so.
    const bool carries = (motion->step == RELOAD_CARRY) ;
    const bool closes = s.judged[other][PRESS_CLOSED] != o->closed_n;
    s.judged[other][PRESS_CLOSED] = o->closed_n;
    bool answer = false;
    if (closes) {
        const bool matter = matters(in, motion, other, PRESS_CLOSED, &refused);
        const bool ours = !menu && (carries || (matter && !refused));
        // Nothing of the reload's is there, and the hand is neither where a pouch is nor at the gun; before it is settled.
        if (!ours && !matter && motion->step == RELOAD_REST && !menu && (!motion->at_hip && !motion->at_gun)) {
            if (atomic_exchange(&s.away, o->closed_n + 1) != o->closed_n + 1 && s.told_away++ < 40 && motion->over_known)
                say(PENGVIN_LOG_INFO, "pad: the free hand closed away from the pouch and the gun, %.2f m to its side, %.2f below the eyes, %.2f before them: a grab (L1) on foot",
                    (double)motion->beside.x, (double)-motion->beside.y, (double)motion->beside.z);
        }
        controllers_settle(other, PRESS_CLOSED, o->closed_n, ours ? PRESS_RELOAD : PRESS_GAME);
        answer = refused && !menu;
    }
    const bool took = controllers_settle(other, PRESS_CLOSED, o->closed_n, PRESS_OPEN) == PRESS_RELOAD;
    if (o->closed && !took && !answer) free_hand->squeeze = 0;
    const bool near = !o->closed && !motion->squeezed && !menu && matters(in, motion, other, PRESS_CLOSED, &refused) && !refused;
    atomic_store(&s.near, near ? now_ns() + WAIT_NS : 0);
}

void play_fists(bool empty) { atomic_store(&s.empty, empty ? now_ns() + FOOT_LASTS_NS : 0); }
bool play_punch(void) {
    play_view v;
    if (!controllers_seen(&v) || atomic_load(&s.elsewhere) || s.stands) return false;
    atomic_store(&s.punch_turn, atomic_load(&s.turns));
    atomic_store(&s.punched, now_ns());
    return true;
}
void play_waited(int64_t gap) {
    if (gap > atomic_load(&s.asked_most)) atomic_store(&s.asked_most, gap);
}
// The game stops aiming although it has been told to for a while, and still is: that is none of the gamepad's doing.
void play_game_aims(int aims) {
    const int64_t since = atomic_load(&s.aims_since);
    const bool told = since && now_ns() - since >= AIMED_NS && aims >= 0;
    if (told) atomic_fetch_add(&s.aimed, 1);
    if (told && s.game_aimed && !aims) atomic_fetch_add(&s.drops, 1);
    s.game_aimed = told && aims > 0;
}
void play_raised(bool up) {
    if (up && now_ns() > atomic_load(&s.raised)) atomic_fetch_add(&s.points, 1);
    atomic_store(&s.raised, up ? now_ns() + FOOT_LASTS_NS : 0);
}
void play_gun_open(bool open) { atomic_store(&s.open, open ? now_ns() + FOOT_LASTS_NS : 0); }

bool play_waits(void) { return atomic_load(&s.waits); }

// How long it is from the finger to the shot, and for the log where that time goes.
static void time_the_shot(int64_t now, bool known, bool fires) {
    const int rounds = weapon_fired();
    const int64_t at = atomic_load(&s.shot_at);
    if (at != s.pull_at) {
        s.pull_at = at;
        const int64_t finger = atomic_load(&s.shot_finger), aims = atomic_load(&s.shot_aims);
        if (s.pull.at && finger == s.pull.finger) s.pull.at = at, s.again++; // the same, shown anew
        else {
            s.nothing += s.pull.at != 0;
            s.pull.finger = finger < at ? finger : at, s.pull.first = s.pull.at = at, s.pull.said = 0;
            s.pull.aimed = aims && at - aims >= AIMED_NS;
            s.pull.rounds = s.gone, s.pull.ticks = 0;
        }
    }
    if (rounds > s.gone) atomic_store(&s.round_at, now);
    s.gone = rounds;
    if (s.pull.at) {
        s.pull.ticks++;
        if (!s.pull.said && (fires || !known)) s.pull.said = now;
        if (rounds > s.pull.rounds) {
            if (!s.pull.said) s.pull.said = now;
            const int k = s.pull.aimed;
            s.times[k].shots++, s.times[k].ticks += (unsigned)s.pull.ticks;
            s.times[k].finger += s.pull.first - s.pull.finger, s.times[k].said += s.pull.said - s.pull.first, s.times[k].round += now - s.pull.said;
            if (now - s.pull.finger > s.times[k].most) s.times[k].most = now - s.pull.finger;
            const int64_t took = now - s.pull.at, usual = atomic_load(&s.usual);
            if (s.pull.aimed) atomic_store(&s.usual, took > usual ? took : usual + (took - usual) / 2);
            atomic_store(&s.gone_at, s.pull.at);
            s.pull.at = 0;
        } else if (now - s.pull.at > NO_SHOT_NS) s.nothing++, s.pull.at = 0;
    }
    atomic_store(&s.waits, s.pull.at != 0);
}

static void tell_the_times(void) {
    for (int k = 1; k >= 0; k--) {
        const unsigned n = s.times[k].shots;
        if (!n) continue;
        const double ms = 1e-6 / n;
        say(PENGVIN_LOG_INFO, "pad: pull to shot, 10 s, %s: %u shots; from the finger to the pad %.0f ms, until the game says it fires %.0f, until the round is gone %.0f; "
                              "in all %.0f ms and %.1f frames of the game on average, %.0f ms at most",
            k ? "aim held before" : "aim not held yet", n, (double)s.times[k].finger * ms, (double)s.times[k].said * ms, (double)s.times[k].round * ms,
            (double)(s.times[k].finger + s.times[k].said + s.times[k].round) * ms, (double)s.times[k].ticks / n, (double)s.times[k].most * 1e-6);
    }
    if (s.nothing || s.again) say(PENGVIN_LOG_INFO, "pad: pull to shot, 10 s: %u pulls without a round gone, %u times one was pulled anew for a gun that was not ready", s.nothing, s.again);
    memset(s.times, 0, sizeof s.times);
    s.nothing = s.again = 0;
}

// Whether the trigger is a gun's, and for the log what the game made of it. After the reload's part of the tick.
static void look_at_trigger(int64_t now) {
    atomic_fetch_add(&s.turns, 1);
    if (!s.before.hand[0].awake && !s.before.hand[1].awake) { // nobody plays with them
        atomic_store(&s.why, LET_HANDS);
        atomic_store(&s.on_foot, 0);
        s.looked = 0;
        s.fires = false;
        s.pull.at = 0, atomic_store(&s.waits, false), atomic_store(&s.loaded, 0);
        return;
    }
    if (!s.asked) look_at_clock();
    if (now - s.looked >= FOOT_NS) s.foot = game_on_foot(), s.looked = now;
    const bool elsewhere = atomic_load(&s.elsewhere), fires = s.foot && !s.stands && !elsewhere;
    atomic_fetch_add(&s.ticks, 1), atomic_fetch_add(&s.stood, s.same), atomic_fetch_add(&s.off_foot, !s.foot);
    if (!fires) atomic_store(&s.why, elsewhere ? LET_ELSEWHERE : s.stands ? LET_CLOCK : LET_FOOT); // before on_foot: who sees that at 0 reads this
    atomic_store(&s.on_foot, fires ? now + FOOT_LASTS_NS : 0);

    const uint64_t attack[] = {0, INPUT_ATTACK};
    uint64_t is[1] = {0};
    if (fires && !host->natives.invoke(IS_CONTROL_PRESSED, attack, 2, is, 1)) s.saw = -1;
    if (s.saw >= 0) s.saw += (is[0] & 0xFF) && !s.fires;
    s.fires = (is[0] & 0xFF) != 0;
    if (fires && s.saw >= 0) atomic_store(s.fires ? &s.said_fire : &s.said_rest, now);
    const uint32_t loaded = fires && controllers_wanted() ? weapon_loaded() : 0;
    if (loaded && loaded != s.gun) s.gun = loaded, atomic_store(&s.usual, 0);
    atomic_store(&s.loaded, loaded);
    if (controllers_wanted()) time_the_shot(now, s.saw >= 0, s.fires);
    else s.pull.at = 0, atomic_store(&s.waits, false); // nobody counts the rounds
    if (now - s.told < TOLD_NS) return;
    s.told = now;
    tell_the_times();
    const unsigned pulls = atomic_exchange(&s.pulls, 0), lost = atomic_exchange(&s.lost, 0), light = atomic_exchange(&s.lightest, 1000),
                   loose = atomic_exchange(&s.loosest, 0), half = atomic_exchange(&s.half[0], 0), rests = atomic_exchange(&s.half[1], 0);
    char saw[16] = "?", rounds[16] = "?";
    if (s.saw >= 0) snprintf(saw, sizeof saw, "%d", s.saw);
    if (controllers_wanted()) snprintf(rounds, sizeof rounds, "%d", weapon_fired() - s.rounds);
    s.rounds = weapon_fired();
    s.saw = 0;
    if (pulls || half)
        say(PENGVIN_LOG_INFO, "pad: the trigger, 10 s: %u pulls, the game saw %s, rounds gone %s; lightest pull %.2f, let go to %.2f at most; "
                              "not counted: %u half pulls, %u half releases; controller lost %u times",
            pulls, saw, rounds, (double)light / 1000, (double)loose / 1000, half, rests, lost);
    const unsigned wheels = atomic_exchange(&s.wheels, 0), off = atomic_exchange(&s.dpads[0], 0), on = atomic_exchange(&s.dpads[1], 0);
    const unsigned grabs = atomic_exchange(&s.grabs, 0);
    if (wheels || off || on || grabs)
        say(PENGVIN_LOG_INFO, "pad: the right stick's click, 10 s: the weapon wheel %u times, the D-pad on %u times and off %u times; the free hand grabbed %u times (L1)", wheels, on, off, grabs);
    const unsigned shorts = atomic_exchange(&s.shorts, 0);
    if (shorts || off || on) say(PENGVIN_LOG_INFO, "pad: the left Menu button, 10 s: it had the D-pad on %u times and off %u times; the right stick's click was too short for the weapon wheel %u times, and did nothing", on, off, shorts);
    const unsigned lowers = atomic_exchange(&s.lowers, 0), starts = atomic_exchange(&s.pairs[1], 0), selects = atomic_exchange(&s.pairs[0], 0), took = atomic_exchange(&s.took, 0);
    if (lowers || starts || selects || took)
        say(PENGVIN_LOG_INFO, "pad: the buttons, 10 s: A %u times, A+B together %u times (Start), X+Y together %u times (Select); A took a weapon from the wheel %u times",
            lowers, starts, selects, took);
    const unsigned aims = atomic_exchange(&s.aims, 0), kept = atomic_exchange(&s.kept, 0), points = atomic_exchange(&s.points, 0);
    if (aims || points)
        say(PENGVIN_LOG_INFO, "pad: aiming, 10 s: %u times with the other hand's trigger, %u of them kept for the reload or a fist, %u by raising the gun", aims, kept, points);
    unsigned let[LETS], lets = 0;
    for (int k = 0; k < LETS; k++) lets += let[k] = atomic_exchange(&s.let_go[k], 0);
    const unsigned drops = atomic_exchange(&s.drops, 0), aimed = atomic_exchange(&s.aimed, 0), ticks = atomic_exchange(&s.ticks, 0), stood = atomic_exchange(&s.stood, 0),
                   off_foot = atomic_exchange(&s.off_foot, 0), asides = atomic_exchange(&s.asides, 0);
    const int64_t asked_most = atomic_exchange(&s.asked_most, 0), tick_most = s.tick_most;
    const unsigned row_most = s.row_most;
    s.tick_most = 0, s.row_most = 0;
    if (!lets && !drops && !(now < atomic_load(&s.raised))) return;
    say(PENGVIN_LOG_INFO, "pad: the raised gun's aim, 10 s: let go of %u times: the gun lowered %u, the hands unseen %u, the game's tick late %u, PengVIn asking no more %u, "
                          "the game's clock standing %u, not on foot %u, the gun open %u, empty hands %u, running or the weapon wheel %u; "
                          "the game stopped aiming %u times in %u ticks with the aim held",
        lets, let[LET_LOWERED], let[LET_HANDS], let[LET_LATE], let[LET_ELSEWHERE], let[LET_CLOCK], let[LET_FOOT], let[LET_OPEN], let[LET_EMPTY], let[LET_BUSY], drops, aimed);
    say(PENGVIN_LOG_INFO, "pad: timing, 10 s: the game's clock stood in %u of %u ticks, at most %u in a row, and the player was not on foot in %u; ticks up to %.0f ms apart; "
                          "PengVIn asked for the pads up to %.0f ms apart, and what is pressed went to somebody else %u times",
        stood, ticks, row_most, off_foot, (double)tick_most * 1e-6, (double)asked_most * 1e-6, asides);
}

void play_tick(bool after) {
    if (!after) {
        s.asked = false;
        controllers_held(&s.before);
        return;
    }
    // The reload never looked: it has no use for the hands now, and what was pressed is the game's at once.
    for (int i = 0; i < 2 && !s.asked; i++) {
        if (s.before.hand[i].closed) controllers_settle(i, PRESS_CLOSED, s.before.hand[i].closed_n, PRESS_GAME);
        if (s.before.hand[i].lower) controllers_settle(i, PRESS_LOWER, s.before.hand[i].lower_n, PRESS_GAME);
    }
    const int64_t now = now_ns(), last = atomic_exchange(&s.ticked, now);
    if (last && now - last > s.tick_most) s.tick_most = now - last;
    look_at_trigger(now);
}
