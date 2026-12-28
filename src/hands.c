// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The setting "Show hands", and the reload's state on its way to the headset's thread. Both sides only try the lock.

#define _GNU_SOURCE
#include "hands.h"
#include "controllers.h"
#include "module.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

#define CLICK_STALE_NS 300000000
#define ASK_NS 100000000 // between questions whether the game has the player

static struct {
    pengvin_config_id_t show, training;
    char folder[4096];
    bool taken;           // the game had the player when it was last asked,
    bool first;           // and showed the character's own hands
    int64_t asked;
    atomic_uint wanted;   // hands_show
    atomic_llong ticked;  // the game's last tick
    atomic_uint drawn, in_view, in_picture; // hands_shown
    atomic_uint click;     // 1 the wheel, 2 the D-pad
    atomic_llong clicked;  // when that was said
    atomic_bool teaches;  // training mode
    pthread_mutex_t lock; // reload
    hands_reload_state reload;
} s = {.lock = PTHREAD_MUTEX_INITIALIZER};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

void hands_reload(const reload *r, const reload_input *in, const reload_output *out, bool guided) {
    static int64_t went_in, fell, missed, slipped, slid, full;
    static reload_step was;
    static bool was_back;
    const int64_t now = now_ns();
    if (out->placed) went_in = now;
    if (out->cue == CUE_MISS) missed = now;
    if (out->full) full = now;
    const bool leans = r->over_known && !r->stale && in->view.head_known;
    if (r->step != RELOAD_OPEN) missed = 0;
    if (out->cue == CUE_SLIP) slipped = now;
    if (r->step != RELOAD_SEATED || r->pulling) slipped = 0;
    if (was_back && !r->back && out->cue == CUE_LOAD) slid = now;
    was_back = r->back;
    if (was == RELOAD_REST && in->kind == WEAPON_MAGAZINE && in->mode == RELOAD_FULL && (r->step == RELOAD_OPEN || (r->step == RELOAD_CARRY))) fell = now;
    was = r->step;
    const bool armed = in->held && in->kind != WEAPON_LEFT_TO_THE_GAME, serves = !in->stop && in->kind != WEAPON_LEFT_TO_THE_GAME;
    const hands_reload_state is = {
        .step = r->step, .mode = in->mode, .kind = in->kind, .clip = in->clip, .capacity = in->capacity, .spare = in->spare,
        .left_handed = in->left_handed, .armed = armed, .serves = serves, .in_pouch = r->in_pouch && !r->stale,
        .on_slide = r->on_slide && !r->stale, .pulling = r->pulling, .back = r->back, .pulled_from = r->pulled_from, .body = r->body, .when = now, .went_in = went_in, .fell = fell,
        .guided = guided, .missed = missed, .slipped = slipped, .slid = slid, .full = full, .pouch = in->pouch,
        .lean = {leans ? r->over.x - in->view.head.x : 0, leans ? r->over.y - in->view.head.y : 0, leans ? r->over.z - in->view.head.z : 0}};
    if (pthread_mutex_trylock(&s.lock) != 0) return; // the next tick says it again
    s.reload = is;
    pthread_mutex_unlock(&s.lock);
}

void hands_see_reload(hands_reload_state *last) {
    if (pthread_mutex_trylock(&s.lock) != 0) return;
    *last = s.reload;
    pthread_mutex_unlock(&s.lock);
}

hands_shown hands_carry_shown(void) {
    return (hands_shown){atomic_exchange(&s.drawn, 0), atomic_exchange(&s.in_view, 0), atomic_exchange(&s.in_picture, 0)};
}
void hands_carry_drawn(bool in_view, bool in_picture) {
    atomic_fetch_add(&s.drawn, 1);
    if (in_view) atomic_fetch_add(&s.in_view, 1);
    if (in_picture) atomic_fetch_add(&s.in_picture, 1);
}

void hands_click(bool wheel, bool dpad) {
    atomic_store(&s.click, (wheel ? 1u : 0u) | (dpad ? 2u : 0u));
    atomic_store(&s.clicked, now_ns());
}

// Of the weapon wheel only a player in training is told. A stick that does not walk is explained to everybody.
hands_click_state hands_see_click(void) {
    const unsigned is = now_ns() - atomic_load(&s.clicked) < CLICK_STALE_NS ? atomic_load(&s.click) : 0;
    return (hands_click_state){.wheel = (is & 1) && atomic_load(&s.teaches), .dpad = is & 2};
}

hands_show hands_wanted(void) {
    const hands_show show = now_ns() - atomic_load(&s.ticked) < STALE_NS ? (hands_show)atomic_load(&s.wanted) : SHOW_NOTHING;
    const hands_click_state r = hands_see_click();
    return !show && (r.wheel || r.dpad) ? SHOW_WORDS : show;
}

const char *hands_folder(void) { return s.folder; }

bool hands_training(void) { return !s.training || host->config.get_bool(host->config.ctx, s.training); }

void hands_tick(bool player_ready) {
    const int64_t now = now_ns();
    uint32_t show = s.show ? host->config.get_choice(host->config.ctx, s.show) : SHOW_NOTHING;
    if (show >= SHOW_CHOICES || !player_ready) show = SHOW_NOTHING;
    // Only this thread writes the reload's state. Without the reload by hand there is nothing of it to show.
    const bool reloads = s.reload.when && now - s.reload.when <= STALE_NS;
    const uint32_t things = reloads && hands_training() ? SHOW_RELOAD : SHOW_NOTHING;
    if (show == SHOW_RELOAD) show = things;
    if (show) { // the controllers are read only while a feature that uses them is on
        reload_view v;
        controllers_see(&v);
        if (!v.hand[0].held && !v.hand[1].held) show = SHOW_NOTHING;
    }
    if (show && now - s.asked >= ASK_NS) {
        s.taken = game_has_player();
        s.first = game_in_first_person();
        s.asked = now;
    }
    if (show == SHOW_ALL && s.first) show = things; // no second pair of hands, and no second gun
    atomic_store(&s.teaches, hands_training());
    atomic_store(&s.wanted, show && s.taken ? SHOW_NOTHING : show);
    atomic_store(&s.ticked, now);
}

void hands_start(void) {
    // PengVIn's table may not be read from the headset's thread once the game quits.
    snprintf(s.folder, sizeof s.folder, "%.*s", (int)host->mod_dir.len, (const char *)host->mod_dir.data);
    const pengvin_config_api_t *c = &host->config;
    s.training = c->register_bool(c->ctx, text("training_mode"), text("Training mode"),
                                  text("For learning the reload by hand. Draws bright magazines at your waist and in your hand, says what to do next, and shows "
                                       "where the magazine goes and where to take the slide. Off: nothing of that, and you reload by feel. The controllers "
                                       "buzz either way."), true, NULL, 0);
    const pengvin_utf8_t shows[SHOW_CHOICES] = {text("Off"), text("Only what a reload needs"), text("That, gloves and a plain gun")};
    s.show = c->register_choice(c->ctx, text("show_hands"), text("Show hands"),
                                text("With VR controllers, drawn over the game's screen. A reload by hand needs the ammunition, the "
                                     "pouch and where it goes. The gloves and the plain gun follow your hands. In first person the "
                                     "character's own hands are in the picture, so there only what a reload needs is drawn, and that only in training mode."),
                                shows, SHOW_CHOICES, SHOW_ALL, NULL, 0);
}
