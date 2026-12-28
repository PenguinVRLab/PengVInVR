// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The PengVInVR module's entry point. It runs in an unpatched PengVIn, as a native mod.

#define _GNU_SOURCE
#include "aim.h"
#include "body.h"
#include "hands.h"
#include "head.h"
#include "own_hands.h"
#include "module.h"
#include "play.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

const pengvin_host_api_t *host;
static atomic_bool closed; // a thread the headset runtime holds can outlive the module's shutdown

pengvin_utf8_t text(const char *s) {
    return (pengvin_utf8_t){(const uint8_t *)s, strlen(s)};
}

void say(pengvin_log_level_t level, const char *format, ...) {
    if (atomic_load(&closed)) return;
    char line[4608]; // a whole path: PengVIn drops a line cut inside a letter
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    host->log(host->ctx, level, text(line));
}

void toast(const char *line, uint32_t ms) {
    if (!atomic_load(&closed)) host->toast(host->ctx, text(line), ms);
}

bool add_hotkey(const char *id, const char *label, const char *help, uint8_t key, pengvin_action_fn pressed) {
    const pengvin_action_desc_t action = {
        .size = sizeof action,
        .id = text(id),
        .label = text(label),
        .description = text(help),
        .default_key = {key, PENGVIN_MOD_CTRL},
        .consume = true,
        .callback = pressed,
    };
    return host->actions.register_action(host->actions.ctx, &action) != 0;
}

// What the module costs the game's script thread: our own work and every question the game answers there. Only the game
// can say what a question costs, so the log does, every TOLD_EVERY seconds of it.
#define TOLD_EVERY 10.0
static struct { double game; int64_t sum, most, reload, reload_most; unsigned frames; } cost; // the script thread's

static int64_t tick_ns(void) {
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static void count_cost(int64_t whole, int64_t reload, double dt) {
    cost.sum += whole, cost.reload += reload, cost.frames++;
    if (whole > cost.most) cost.most = whole;
    if (reload > cost.reload_most) cost.reload_most = reload;
    cost.game += dt > 0 && dt < 0.1 ? dt : 0.1; // a long pause, or no number at all
    if (cost.game < TOLD_EVERY) return;
    say(PENGVIN_LOG_INFO, "cost: %.3f ms of a frame on average, %.3f at most, in %u frames; of that the reload %.3f and %.3f",
        (double)cost.sum / cost.frames / 1e6, (double)cost.most / 1e6, cost.frames, (double)cost.reload / cost.frames / 1e6,
        (double)cost.reload_most / 1e6);
    memset(&cost, 0, sizeof cost);
}

static void on_tick(uintptr_t user, uint32_t frame, double dt, bool player_ready) {
    (void)user, (void)frame;
    const int64_t began = tick_ns();
    frame_tap_tick(dt);
    screen_tick();
    aim_tick(dt);
    body_tick(dt);
    camera_tick(dt, player_ready);
    arms_tick(dt, player_ready);
    play_game_aims(head_ped_aims());
    play_tick(false);
    const int64_t before = tick_ns();
    weapon_tick(dt, player_ready);
    const int64_t after = tick_ns();
    play_tick(true);
    pad_tick();
    own_hands_tick(dt, player_ready);
    fists_tick(dt, player_ready);
    guns_tick(dt);
    hands_tick(player_ready);
    count_cost(tick_ns() - began, after - before, dt);
}

// PengVIn gives the whole exit 4 s, the game's own work included.
struct timespec soon(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_nsec += 500000000;
    t.tv_sec += 1 + t.tv_nsec / 1000000000;
    t.tv_nsec %= 1000000000;
    return t;
}

static void on_shutdown(uintptr_t user) {
    (void)user;
    pad_stop(NULL), screen_stop(NULL), frame_tap_stop(NULL); // all at once, and one wait for all of them
    struct timespec until = soon();
    pad_stop(&until);
    screen_stop(&until);
    frame_tap_stop(&until);
    atomic_store(&closed, true);
}

__attribute__((visibility("default"))) bool pengvin_mod_entry(const pengvin_host_api_t *h,
                                                              pengvin_mod_callbacks_t *callbacks) {
    if (!h || !callbacks || h->abi_version != PENGVIN_MOD_ABI_VERSION ||
        h->size < offsetof(pengvin_host_api_t, fibers) || callbacks->size < sizeof *callbacks)
        return false;
    host = h;
    if (!frame_tap_start()) return false;
    if (!screen_start()) {
        const struct timespec until = soon();
        frame_tap_stop(NULL);
        frame_tap_stop(&until);
        return false;
    }
    camera_start();
    aim_start();
    weapon_start();
    pad_start();
    arms_start();
    hands_start();
    own_hands_start();
    fists_start();
    guns_start();
    callbacks->tick = on_tick;
    callbacks->on_gamepad = pad_asked;
    callbacks->shutdown = on_shutdown;
    say(PENGVIN_LOG_INFO, "ready");
    return true;
}
