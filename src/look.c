// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The places and what is at them, for the game's version 1.0.2.1:
//
//   LOOK_UPDATE(component)   updates a look; the look's state is at [component + 0x58] + 0x1250
//   AGGREGATE(state + 0xa70) adds up the frame's input into two angles there, by which the state is then turned
//
//   LOOK_AT_SET(state, angles) puts a look where the game wants it: its help with aiming does, over whatever the player did
//
// PengVIn patches the calls of them, so this holds the functions themselves; a mouse goes on working. The game may leave
// the angles of the last frame in place and only multiply them, so what this wrote is taken out again once it is done.
//
// While the player aims the camera may follow another look than the player's own: PengVIn's mouse changes over too. Here the
// one is taken that is still updated and that the camera is at; if the camera then does not go where it is turned, the next.
#define _GNU_SOURCE
#include "look.h"
#include "module.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TITLE_TIMESTAMP 1794606036u // 1.0.2.1
#define LOOK_UPDATE 0x098A6D0u
#define AGGREGATE 0x0E4E3D0u
#define LOOK_AT_SET 0x5720C90u
#define GAME_CLOCK 0xABBEF40u // milliseconds
#define STATE 0x1250u         // from the look's owner
#define ANGLES 0xA70u         // from the state: yaw and pitch to turn by, in radians
#define YAW 0x10u             // from the state, and the pitch after it
#define FACTORS 0x20u         // from the angles: two pairs, 0x10 apart, that the game multiplies them by
#define LAST_INPUT 0x90u      // from the angles: the clock at the player's last input, and whether there is one now. Without
#define MOVES 0x94u           // them the game takes the look back to the middle by itself

#define LOOKS 8
#define FRESH_NS 60000000     // a look that is not updated for this long is not the one
#define HELD_NS 100000000     // so long after it was turned the game does not put it elsewhere
#define SWAYS 0.035f          // radians: the camera sways by as much around where its look is
#define FAR_OFF 0.45f         // a look whose numbers are so far from the camera's is another's
#define STEADY_FRAMES 6
#define PROVEN_NS 700000000 // a look that was turned for so long, and was not given up, is the one
#define CORRECTIONS 2      // of one look in one aim

typedef struct {
    uintptr_t state; // 0: none
    bool players, failed, known; // known: by how much its numbers are not the camera's
    float now[2], apart[2], rested[4];
    float left[2]; // what was written last, 0 when it is gone
    int rests;     // updates that nothing of it has moved
    float before[2]; // `apart` as it was when this one began to be turned
    unsigned seen; // updates since the player began to aim
    int64_t at;
} a_look;

static struct {
    look_wish wish;
    uintptr_t clock;
    atomic_uint turns, kept, again, next; // kept: how often the game was kept from putting it elsewhere
    _Atomic uintptr_t turned;             // the look that was turned last, and when
    _Atomic int64_t turned_at;
    _Atomic float camera[2], more[2]; // more: what the camera is still off by when all rests, not yet in `apart`
    // The game's thread that updates the looks.
    a_look looks[LOOKS];
    uintptr_t good;    // the one the camera is known to go with
    int64_t since;     // it is turned
    unsigned agains, nexts;
    // The camera threads'.
    float asked[STEADY_FRAMES][2], was[STEADY_FRAMES][2];
    unsigned frames;
    int corrections;
    _Atomic float to[2];
    atomic_bool other; // there is another look to try
    // For the log, which never waits for the game's thread: a number out of the middle of a change does no harm there.
    _Atomic float told_at[LOOKS][2];
    atomic_uint told_seen[LOOKS], told_kind[LOOKS];
} l;

// The assembly's own. The game's functions take what they are given in registers: PengVIn calls them so. What the second gives
// back is kept for whoever else calls it.
__attribute__((visibility("hidden"))) uintptr_t pvvr_look_update, pvvr_aggregate, pvvr_look_owner, pvvr_look_set;
void pvvr_on_look_update(void);
void pvvr_on_aggregate(void);
__attribute__((ms_abi, used, visibility("hidden"))) void pvvr_aggregated(uintptr_t angles);

__asm__(".text\n"
        ".hidden pvvr_on_look_update\n.globl pvvr_on_look_update\n.type pvvr_on_look_update, @function\n"
        "pvvr_on_look_update:\n"
        "    mov 0x58(%rcx), %rax\n"
        "    mov %rax, pvvr_look_owner(%rip)\n"
        "    jmp *pvvr_look_update(%rip)\n"
        ".hidden pvvr_on_aggregate\n.globl pvvr_on_aggregate\n.type pvvr_on_aggregate, @function\n"
        "pvvr_on_aggregate:\n"
        "    push %rbx\n"
        "    mov %rcx, %rbx\n"
        "    sub $0x30, %rsp\n"
        "    call *pvvr_aggregate(%rip)\n"
        "    mov %rax, 0x20(%rsp)\n"
        "    movsd %xmm0, 0x28(%rsp)\n"
        "    mov %rbx, %rcx\n"
        "    call pvvr_aggregated\n"
        "    mov 0x20(%rsp), %rax\n"
        "    movsd 0x28(%rsp), %xmm0\n"
        "    add $0x30, %rsp\n"
        "    pop %rbx\n"
        "    ret\n");

static float number(uintptr_t at) { float v; memcpy(&v, (const void *)at, sizeof v); return v; }
static void put(uintptr_t at, float v) { memcpy((void *)at, &v, sizeof v); }

static float around(float angle) { return remainderf(angle, 6.28318531f); }
static int64_t now_ns(void) {
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}
static void off(const a_look *k, float by[2]) { // its numbers against the camera's
    by[0] = around(k->now[0] - atomic_load(&l.camera[0])), by[1] = k->now[1] - atomic_load(&l.camera[1]);
}

// The look that is updated now; NULL: these are no look's angles.
static a_look *look_of(uintptr_t state, bool players, int64_t now) {
    a_look *k = NULL, *oldest = &l.looks[0];
    for (int i = 0; i < LOOKS && !k; i++) {
        if (l.looks[i].state == state) k = &l.looks[i];
        else if (l.looks[i].at < oldest->at) oldest = &l.looks[i];
    }
    float is[2];
    if (k) for (int i = 0; i < 2; i++) is[i] = number(state + YAW + 4u * (unsigned)i);
    else if (!host->memory.read(state + YAW, (uint8_t *)is, sizeof is)) return NULL; // whose angles these are nobody has said
    if (!(fabsf(is[0]) < 7 && fabsf(is[1]) < 1.7f)) return NULL;
    if (!k) k = oldest, *k = (a_look){.state = state};
    k->players = players, k->at = now, k->seen++;
    memcpy(k->now, is, sizeof is);
    const int at = (int)(k - l.looks);
    for (int i = 0; i < 2; i++) atomic_store_explicit(&l.told_at[at][i], is[i], memory_order_relaxed);
    atomic_store_explicit(&l.told_seen[at], k->seen, memory_order_relaxed);
    atomic_store_explicit(&l.told_kind[at], 1u + players + 2u * k->failed, memory_order_relaxed);
    return k;
}

// Nobody has said whether the numbers behind a look count from where the camera does. Compared while both rest.
static void compare(a_look *k) {
    const float is[4] = {k->now[0], k->now[1], atomic_load(&l.camera[0]), atomic_load(&l.camera[1])};
    bool moved = false;
    for (int i = 0; i < 4; i++) moved |= !(fabsf(around(is[i] - k->rested[i])) < 0.001f), k->rested[i] = is[i];
    k->rests = moved ? 0 : k->rests + 1;
    float by[2];
    off(k, by);
    if (k->rests != 10 || !(k->players || fabsf(by[0]) + fabsf(by[1]) < FAR_OFF)) return;
    if (!k->known) say(PENGVIN_LOG_INFO, "look: the numbers of %s are %.1f, %.1f degrees from the camera's", k->players ? "the player's look" : "another look", (double)by[0] * 57.29578, (double)by[1] * 57.29578);
    k->known = true;
    for (int i = 0; i < 2; i++) k->apart[i] = fabsf(by[i]) < SWAYS ? 0 : by[i];
}

// The look to turn. The one that worked, or the player's own, or another that the camera is at.
static a_look *choose(int64_t now) {
    a_look *best = NULL;
    float least = FAR_OFF;
    int others = 0;
    for (int i = 0; i < LOOKS; i++) {
        a_look *k = &l.looks[i];
        if (!k->state || k->failed || now - k->at > FRESH_NS) continue;
        float by[2];
        off(k, by);
        const float far = k->state == l.good ? -2 : k->players ? -1 : fabsf(by[0]) + fabsf(by[1]);
        if (far >= least ) continue;
        if (best) others++;
        least = far, best = k;
    }
    for (int i = 0; i < LOOKS; i++) {
        float by[2];
        off(&l.looks[i], by);
        others += best && &l.looks[i] != best && l.looks[i].state && !l.looks[i].failed && now - l.looks[i].at <= FRESH_NS && (l.looks[i].players || fabsf(by[0]) + fabsf(by[1]) < FAR_OFF);
    }
    atomic_store(&l.other, others > 0);
    return best;
}

__attribute__((ms_abi)) void pvvr_aggregated(uintptr_t angles) {
    const uintptr_t owner = pvvr_look_owner, state = angles - ANGLES;
    const int64_t now = now_ns();
    a_look *k = look_of(state, owner && state == owner + STATE, now);
    if (!k) return;
    const unsigned again = atomic_load(&l.again), next = atomic_load(&l.next);
    if (again != l.agains) for (int i = 0; i < LOOKS; i++) l.looks[i].failed = false, l.looks[i].seen = 0;
    if (next != l.nexts)
        for (int i = 0; i < LOOKS; i++)
            if (l.looks[i].state == atomic_load(&l.turned)) l.looks[i].failed = true, l.good = 0, memcpy(l.looks[i].apart, l.looks[i].before, sizeof l.looks[i].apart);
    l.agains = again, l.nexts = next;
    float to[2];
    const bool wanted = l.wish(&to[0], &to[1]) && isfinite(to[0]) && isfinite(to[1]);
    if (!wanted) compare(k);
    if (wanted && (choose(now) == k)) {
        if (!k->known) { // it was never seen at rest: as the camera is now
            float by[2];
            off(k, by);
            for (int i = 0; i < 2; i++) k->apart[i] = fabsf(by[i]) < SWAYS ? 0 : by[i];
            k->known = true;
        }
        const bool anew = atomic_load(&l.turned) != state || now - atomic_load(&l.turned_at) > HELD_NS;
        if (anew) memcpy(k->before, k->apart, sizeof k->before), l.since = now;
        for (int i = 0; i < 2; i++) {
            const float more = atomic_exchange(&l.more[i], 0);
            k->apart[i] += anew ? 0 : more;
        }
        const float by[2] = {around(to[0] + k->apart[0] - k->now[0]), to[1] + k->apart[1] - k->now[1]};
        uint32_t clock;
        memcpy(&clock, (const void *)l.clock, sizeof clock);
        memcpy((void *)(angles + LAST_INPUT), &clock, sizeof clock);
        *(uint8_t *)(angles + MOVES) = 1;
        for (int i = 0; i < 2; i++) put(angles + 4u * (unsigned)i, by[i]), k->left[i] = by[i], atomic_store(&l.to[i], to[i]);
        if (now - l.since > PROVEN_NS) l.good = state;
        atomic_store(&l.turned, state), atomic_store(&l.turned_at, now);
        atomic_fetch_add_explicit(&l.turns, 1, memory_order_relaxed);
        return;
    }
    for (int i = 0; i < 2; i++) {
        const uintptr_t at = angles + 4u * (unsigned)i, factor = angles + FACTORS + 4u * (unsigned)i;
        const float rest = k->left[i] * number(factor) * number(factor + 0x10);
        if (k->left[i] != 0 && fabsf(number(at) - rest) <= 0.001f * fabsf(rest)) put(at, 0);
        k->left[i] = 0;
    }
}

// The game's help with aiming, and whatever else puts a look somewhere.
typedef __attribute__((ms_abi)) void (*set_fn)(uintptr_t state, uintptr_t angles);
__attribute__((ms_abi)) static void on_look_at_set(uintptr_t state, uintptr_t angles) {
    if (state == atomic_load(&l.turned) && now_ns() - atomic_load(&l.turned_at) < HELD_NS) atomic_fetch_add(&l.kept, 1);
    else ((set_fn)pvvr_look_set)(state, angles);
}

void look_camera(float yaw, float pitch) {
    atomic_store(&l.camera[0], yaw), atomic_store(&l.camera[1], pitch);
    // Where hand and camera both rest, what is between them is no lag: the numbers count from somewhere else than was thought.
    const unsigned at = l.frames++ % STEADY_FRAMES;
    l.was[at][0] = yaw, l.was[at][1] = pitch;
    for (int i = 0; i < 2; i++) l.asked[at][i] = atomic_load(&l.to[i]);
    if (now_ns() - atomic_load(&l.turned_at) > HELD_NS) { l.frames = 0; return; }
    if (l.frames < STEADY_FRAMES || l.corrections >= CORRECTIONS) return;
    for (int i = 0; i < STEADY_FRAMES; i++)
        for (int k = 0; k < 2; k++) if (fabsf(around(l.asked[i][k] - l.asked[at][k])) > 0.012f || fabsf(around(l.was[i][k] - l.was[at][k])) > 0.004f) return;
    const float by[2] = {around(l.asked[at][0] - yaw), l.asked[at][1] - pitch};
    if (fabsf(by[0]) + fabsf(by[1]) < 0.009f || fabsf(by[0]) + fabsf(by[1]) > FAR_OFF) return;
    for (int i = 0; i < 2; i++) atomic_store(&l.more[i], by[i]);
    l.frames = 0, l.corrections++;
}

void look_again(void) {
    atomic_fetch_add(&l.again, 1);
    l.corrections = 0;
}

bool look_next(void) {
    l.corrections = 0;
    atomic_fetch_add(&l.next, 1);
    return atomic_load(&l.other);
}

void look_tell(void) {
    char line[320] = "";
    for (int i = 0; i < LOOKS; i++) {
        const unsigned kind = atomic_load(&l.told_kind[i]);
        const size_t end = strlen(line);
        if (kind) snprintf(line + end, sizeof line - end, "%s %s%u times at %.1f, %.1f", end ? ";" : "", (kind - 1) & 1 ? "the player's " : "", atomic_load(&l.told_seen[i]),
                           (double)atomic_load(&l.told_at[i][0]) * 57.29578, (double)atomic_load(&l.told_at[i][1]) * 57.29578);
    }
    say(PENGVIN_LOG_INFO, "look: updated while aiming:%s; the camera is at %.1f, %.1f; kept from being put elsewhere %u times", line,
        (double)atomic_load(&l.camera[0]) * 57.29578, (double)atomic_load(&l.camera[1]) * 57.29578, atomic_load(&l.kept));
}

static bool hold(uint32_t at, void (*detour)(void), uintptr_t *original) {
    const pengvin_detour_desc_t d = {.size = sizeof d, .target = host->title_base + at, .detour = (uintptr_t)detour, .out_original = original};
    uint64_t handle = 0;
    const uint32_t said = host->detours.install(host->detours.ctx, &d, &handle);
    if (said != PENGVIN_HOOK_OK) say(PENGVIN_LOG_WARN, "look: the game's function at %x cannot be held (%u)", at, said);
    return said == PENGVIN_HOOK_OK;
}

bool look_start(look_wish wish) {
    if (host->title_timestamp != TITLE_TIMESTAMP || host->size < offsetof(pengvin_host_api_t, detours) + sizeof host->detours || !host->detours.install) {
        say(PENGVIN_LOG_WARN, "look: not with this version of the game or of PengVIn");
        return false;
    }
    l.wish = wish;
    l.clock = host->title_base + GAME_CLOCK;
    // The owner is seen first: with only the second one held nothing would ever be turned.
    if (!hold(LOOK_UPDATE, pvvr_on_look_update, &pvvr_look_update) || !hold(AGGREGATE, pvvr_on_aggregate, &pvvr_aggregate)) return false;
    hold(LOOK_AT_SET, (void (*)(void))on_look_at_set, &pvvr_look_set); // without it the game's help may win, and the log says so
    return true;
}

unsigned look_turns(void) { return atomic_load_explicit(&l.turns, memory_order_relaxed); }
