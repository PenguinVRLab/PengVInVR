// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The game's final camera: head look and the field of view (head.c) are put into it here, and the camera probe
// Ctrl+F10 steps through known changes, one at a time, and the log says what
// the game wrote and what was drawn with. It answers whether culling, shadows and hair follow.
//
// Threads: the hooks run on the game's camera threads and never wait. The hotkey and the tick talk to them through
// atomics only.
//
// Both hook sites hold the same block. The change is always made to what the game wrote, never to our own result, so
// passing both sites adds it once. Both get the same change in one frame: what the game works out in between, such as
// what is in sight, must be for the view it draws.

#define _GNU_SOURCE
#include "aim.h"
#include "code_is.h"
#include "head.h"
#include "module.h"
#include "own_hands.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

// All of these are for this one build of the game.
#define TITLE_TIMESTAMP 1794606036u // 1.0.2.1
#define CAMERA 0xA02CF40u           // the block
#define SET_CAMERA 0x5DB2BD0u       // copies a camera into the block, then returns
#define HAND_OVER 0xA81B12u         // the call that copies the block on to the view
#define COPY_CAMERA 0x53AF8B0u      // what both of them copy with

#define IS_FULL_FIRST_PERSON 0x6BA55EF6A2A154F5u

enum { RIGHT = 0, FORWARD = 4, UP = 8, POSITION = 12, FOV = 20, NEAR = 21, FAR = 22, FLOATS = 23 };
enum { OFF, TURN, TILT, ROLL, SHIFT, WIDEN, STEPS };

static const char *const NAMES[STEPS] = {"off",           "turned 10 degrees left",  "tilted 10 degrees up",
                                         "rolled 10 degrees right", "moved 0.2 m right", "15 degrees wider"};
#define ANGLE 0.17453292f // 10 degrees
#define MOVE 0.2f
#define WIDER 15.0f
#define WIDEST 120.0f

static struct {
    _Alignas(8) uint64_t gate; // PengVIn skips both hooks while this is 0
    atomic_int step;

    // The hooks' own, held one at a time by busy.
    atomic_flag busy;
    float given[FLOATS], written[FLOATS];
    bool wrote;
    head_view view; // the change, looked up at the first place and used again at the second
    bool stepping;  // a new frame, not yet seen by aim_camera
    int now;        // the probe's step, the same
    bool looked;
    int64_t looked_at;
    float *block; // PengVIn's table is not there for a hook that runs after the shutdown

    // What the hooks report. shown is guarded by version: odd while it is being written.
    atomic_uint version;
    _Atomic uint32_t shown[2][FLOATS];
    atomic_uint set, handed_over, skipped, strange;
    _Atomic int64_t apart_ns; // from the first place to the second, the longest since the last log line

    bool ready;
    double since_log;
} g = {.busy = ATOMIC_FLAG_INIT};

static void gate(bool open) { __atomic_store_n(&g.gate, open, __ATOMIC_RELEASE); }

// A camera can be changed when its axes are a rotation and its field of view is one a game would use.
static bool sane(const float c[FLOATS]) {
    for (int i = 0; i < FLOATS; i++)
        if (i % 4 != 3 && !isfinite(c[i])) return false; // 3, 7, 11 and 15 are not numbers
    for (int a = RIGHT; a <= UP; a += 4)
        for (int b = a; b <= UP; b += 4)
            if (fabsf(c[a] * c[b] + c[a + 1] * c[b + 1] + c[a + 2] * c[b + 2] - (a == b)) > 0.01f) return false;
    return c[FOV] > 1 && c[FOV] < 150;
}

// Turns axis a toward axis b.
static void rotate(float c[FLOATS], int a, int b, float angle) {
    const float cosine = cosf(angle), sine = sinf(angle);
    for (int i = 0; i < 3; i++) {
        const float from = c[a + i], to = c[b + i];
        c[a + i] = cosine * from + sine * to;
        c[b + i] = cosine * to - sine * from;
    }
}

static void change(float c[FLOATS], int step) {
    switch (step) {
        case TURN: rotate(c, RIGHT, FORWARD, ANGLE); break;
        case TILT: rotate(c, FORWARD, UP, ANGLE); break;
        case ROLL: rotate(c, UP, RIGHT, ANGLE); break;
        case SHIFT:
            for (int i = 0; i < 3; i++) c[POSITION + i] += MOVE * c[RIGHT + i];
            break;
        case WIDEN: c[FOV] = fmaxf(c[FOV], fminf(c[FOV] + WIDER, WIDEST)); break;
    }
}

// Our field of view must not be taken for one the game writes, and the game can move its own by exactly as much as we do
// (from 50 to 65 with the probe's 15 degrees). The last bit, 0.000008 degrees at most, tells them apart.
static void mark(float *fov, float given) {
    uint32_t bits, was;
    memcpy(&bits, fov, 4), memcpy(&was, &given, 4);
    if (bits == was) return;
    bits |= 1;
    if (bits == was) bits ^= 2;
    memcpy(fov, &bits, 4);
}

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static void look_up(bool first) {
    const int64_t now = now_ns();
    if (!first && g.looked) {
        if (now - g.looked_at > atomic_load_explicit(&g.apart_ns, memory_order_relaxed))
            atomic_store_explicit(&g.apart_ns, now - g.looked_at, memory_order_relaxed);
    } else {
        head_now(&g.view), g.stepping = true;
        const int step = atomic_load_explicit(&g.step, memory_order_relaxed);
        if (step != g.now) head_stepped();
        g.now = step;
        g.looked_at = now;
    }
    g.looked = first; // a second place without a first one is a frame of its own: the game's camera stands still
}

static void publish(void) {
    atomic_fetch_add_explicit(&g.version, 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (int i = 0; i < FLOATS; i++) {
        uint32_t bits[2];
        memcpy(&bits[0], &g.given[i], 4);
        memcpy(&bits[1], &g.written[i], 4);
        for (int k = 0; k < 2; k++) atomic_store_explicit(&g.shown[k][i], bits[k], memory_order_relaxed);
    }
    atomic_fetch_add_explicit(&g.version, 1, memory_order_release);
}

static bool look(float given[FLOATS], float written[FLOATS]) {
    for (int attempt = 0; attempt < 100; attempt++) {
        const unsigned before = atomic_load_explicit(&g.version, memory_order_acquire);
        if (before == 0) return false;
        for (int i = 0; i < FLOATS; i++) {
            const uint32_t a = atomic_load_explicit(&g.shown[0][i], memory_order_relaxed);
            const uint32_t b = atomic_load_explicit(&g.shown[1][i], memory_order_relaxed);
            memcpy(&given[i], &a, 4);
            memcpy(&written[i], &b, 4);
        }
        atomic_thread_fence(memory_order_acquire);
        if (before % 2 == 0 && atomic_load_explicit(&g.version, memory_order_relaxed) == before) return true;
    }
    return false;
}

// Called after the game sets the block, and before it hands the block on.
static void on_camera(uintptr_t site, pengvin_regs_t *regs) {
    (void)regs;
    atomic_fetch_add_explicit(site == SET_CAMERA ? &g.set : &g.handed_over, 1, memory_order_relaxed);
    if (atomic_flag_test_and_set_explicit(&g.busy, memory_order_acquire)) {
        atomic_fetch_add_explicit(&g.skipped, 1, memory_order_relaxed);
        return;
    }
    look_up(site == SET_CAMERA);
    float *block = g.block;
    float given[FLOATS]; // kept only when it is a camera: the game can come back to the one before
    memcpy(given, g.given, sizeof given);
    // Rotation, position with its sector, and the rest apart: the game may write one of them again without the others.
    static const struct { int from, to; } PARTS[] = {{RIGHT, POSITION}, {POSITION, 16}, {16, FOV}, {FOV, FOV + 1}, {NEAR, FLOATS}};
    // Bytes, not numbers: some of these floats are not numbers.
    const bool whole = false;
    for (size_t i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++) {
        const int from = PARTS[i].from;
        const size_t bytes = (size_t)(PARTS[i].to - from) * sizeof *block;
        if (whole || !g.wrote || memcmp(block + from, g.written + from, bytes) != 0)
            memcpy(given + from, block + from, bytes);
    }
    if (sane(given)) {
        memcpy(g.given, given, sizeof given);
        memcpy(g.written, g.given, sizeof g.written);
        head_view view = g.view; // aiming by hand turns it for this camera only
        head_fitted(&view, g.given[FOV]);
        aim_camera(&view, g.written, g.given, g.stepping);
        g.stepping = false;
        head_apply(&view, g.written, &g.written[FOV]);
        change(g.written, g.now);
        for (int i = 0; i < FLOATS; i++) // whatever went into it: the game never gets a number that is none
            if (i % 4 != 3 && !isfinite(g.written[i])) memcpy(g.written, g.given, sizeof g.written);
        mark(&g.written[FOV], g.given[FOV]);
        memcpy(block, g.written, sizeof g.written);
        g.wrote = true;
        float at[2];
        const bool marked = aim_mark(g.written, g.given, g.written[FOV], at);
        float hands[2][HAND_NUMBERS];
        head_hands(own_hands_shown(hands), hands);
        head_drew(g.written[FOV], marked ? at : NULL);
        float in_room[4];
        head_room(in_room);
        own_hands_camera(g.written, g.given, in_room);
        publish();
    } else {
        atomic_fetch_add_explicit(&g.strange, 1, memory_order_relaxed);
    }
    atomic_flag_clear_explicit(&g.busy, memory_order_release);
}

static void on_hotkey(uintptr_t user, pengvin_action_id_t id) {
    (void)user, (void)id;
    const int step = (atomic_load(&g.step) + 1) % STEPS;
    atomic_store(&g.step, step);
    // Off leaves the hooks running until the tick has seen the game's own camera put back.
    if (step != OFF) gate(true);
    head_probe(true);
    char line[96];
    snprintf(line, sizeof line, "Camera probe: %s", NAMES[step]);
    toast(line, 3000);
    say(PENGVIN_LOG_INFO, "camera: probe %s", NAMES[step]);
}

static double degrees(double radians) { return radians * 57.29577951308232; }

static void describe(const char *whose, const float c[FLOATS]) {
    int16_t sector[2];
    memcpy(sector, &c[15], 4);
    say(PENGVIN_LOG_INFO,
        "camera: %s: heading %.2f pitch %.2f roll %.2f, at %.3f %.3f %.3f, fov %.2f, near %.3f far %.0f", whose,
        degrees(atan2(-c[FORWARD], c[FORWARD + 1])), degrees(asin(fmax(-1, fmin(1, c[FORWARD + 2])))),
        degrees(atan2(-c[RIGHT + 2], c[UP + 2])), c[POSITION] + 32.0 * sector[0], c[POSITION + 1] + 32.0 * sector[1],
        c[POSITION + 2], c[FOV], c[NEAR], c[FAR]);
}

// Once a second while the probe is on. A game camera that wanders by itself then would mean it reads our change back.
// Every five seconds with head look or the field of view alone.
void camera_tick(double dt, bool player_ready) {
    if (!g.ready) return;
    float given[FLOATS], written[FLOATS];
    const bool seen = look(given, written), wanted = head_tick(dt, player_ready, seen ? given[FOV] : 0);
    if (wanted) gate(true);
    if (!__atomic_load_n(&g.gate, __ATOMIC_ACQUIRE)) return;
    head_measure();
    if (!wanted && atomic_load(&g.step) == OFF && seen && memcmp(given, written, sizeof given) == 0) {
        gate(false);
        // The hotkey may have come in between.
        if (atomic_load(&g.step) != OFF) gate(true);
        else head_probe(false), say(PENGVIN_LOG_INFO, "camera: the game's own camera is back");
        return;
    }
    g.since_log += dt;
    if (g.since_log < (atomic_load(&g.step) == OFF && wanted ? 5 : 1)) return;
    g.since_log = 0;
    uint64_t first_person = 0;
    const bool known = host->natives.invoke(IS_FULL_FIRST_PERSON, NULL, 0, &first_person, 1);
    say(PENGVIN_LOG_INFO, "camera: %s, %s; set %u, handed over %u, skipped %u, not a camera %u",
        NAMES[atomic_load(&g.step)], !known ? "view unknown" : first_person & 1 ? "first person" : "not first person",
        atomic_exchange(&g.set, 0), atomic_exchange(&g.handed_over, 0), atomic_exchange(&g.skipped, 0),
        atomic_exchange(&g.strange, 0));
    if (!seen) return;
    describe("game ", given);
    describe("drawn", written);
    say(PENGVIN_LOG_INFO, "camera: the two places are up to %.1f ms apart", (double)atomic_exchange(&g.apart_ns, 0) / 1e6);
}

// Where the picture is drawn from: right, forward and up, and the place in the world. While the probe is on that is what
// it wrote, else what the game has in the block now. False when it is no camera, or was being written all the time.
bool camera_drawn(float axes[3][3], double at[3]) {
    if (host->title_timestamp != TITLE_TIMESTAMP) return false;
    float game[FLOATS], c[FLOATS];
    bool whole = __atomic_load_n(&g.gate, __ATOMIC_ACQUIRE) && look(game, c);
    for (int attempt = 0; attempt < 10 && !whole; attempt++)
        whole = host->memory.read(host->title_base + CAMERA, (uint8_t *)c, sizeof c) &&
                host->memory.read(host->title_base + CAMERA, (uint8_t *)game, sizeof game) && memcmp(c, game, sizeof c) == 0;
    if (!whole || !sane(c)) return false;
    int16_t sector[2] = {0, 0};
    memcpy(sector, &c[15], sizeof sector);
    for (int i = 0; i < 3; i++) {
        axes[0][i] = c[RIGHT + i], axes[1][i] = c[FORWARD + i], axes[2][i] = c[UP + i];
        at[i] = c[POSITION + i] + (i < 2 ? 32.0 * sector[i] : 0);
    }
    return true;
}

static bool holds(uint32_t at, const uint8_t *want, size_t bytes) {
    uint8_t got[16];
    return bytes <= sizeof got && host->memory.read(host->title_base + at, got, bytes) && memcmp(got, want, bytes) == 0;
}

// Without the probe the module still works, so nothing here fails the start.
void camera_start(void) {
    head_start();
    uint8_t set[10]; // its first two instructions: enough for PengVIn's jump, and whole
    if (host->title_timestamp != TITLE_TIMESTAMP) {
        say(PENGVIN_LOG_WARN, "camera: not the game version this was made for (%u): no camera probe",
            host->title_timestamp);
        say(PENGVIN_LOG_WARN, "head look: not for this game version either, nor the field of view");
        return;
    }
    const uintptr_t base = host->title_base;
    g.block = (float *)(base + CAMERA);
    const uint32_t to = COPY_CAMERA - (HAND_OVER + 5);
    const uint8_t CALL_BYTES[] = {0xE8, (uint8_t)to, (uint8_t)(to >> 8), (uint8_t)(to >> 16), (uint8_t)(to >> 24)};
    // Both looked at before either is hooked: a hook cannot be taken back, and holds its place against other mods.
    if (!code_is(SET_CAMERA, sizeof set, 0x5E8045A01E87D4CAu, set) || !holds(HAND_OVER, CALL_BYTES, sizeof CALL_BYTES) ||
        !host->hooks.stage_entry(host->hooks.ctx, base + SET_CAMERA, set, sizeof set, NULL, on_camera,
                                 SET_CAMERA, &g.gate) ||
        !host->hooks.stage_call(host->hooks.ctx, base + HAND_OVER, base + COPY_CAMERA, on_camera, NULL, HAND_OVER,
                                &g.gate, false)) {
        say(PENGVIN_LOG_WARN, "camera: the game's camera code is changed or taken by another mod: no camera probe");
        say(PENGVIN_LOG_WARN, "head look: not without that code either, nor the field of view");
        return;
    }
    if (!add_hotkey("camera_probe", "Camera probe", "Steps through test changes to the game's camera.", PENGVIN_VK_F10,
                    on_hotkey)) {
        say(PENGVIN_LOG_WARN, "camera: the hotkey was refused: no camera probe");
    }
    g.ready = true;
}
