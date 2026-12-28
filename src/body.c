// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#include "body.h"
#include "aim.h"
#include "aim_core.h"
#include "module.h"

#include <math.h>
#include <string.h>

#define PLAYER_PED_ID 0x6471F11FF69D8A77u
#define GET_ENTITY_HEADING 0x91D0AAF83DCF226Au // (thing) radians: 0 is +y, and it grows to the left
#define SET_ENTITY_HEADING 0xBA3B9AE430D463F9u // (thing, radians)
#define IS_PED_STILL 0x1070FE7F53D6DAC1u
static const uint64_t TAKEN[] = {0xA7E3A4AAB81B1688u, 0xB74019DCAC1734B0u, 0x0A8CF4A1EE838F2Eu, 0x4972AD4AA69BCBDBu,  // ragdoll, climbing, vaulting, on a ladder
                                 0x0E3B205C046D5EFDu, 0xFF5F4068312543A6u, 0xED6A4B3D621CD89Cu, 0xE152AEA6B1DF64D3u}; // falling, jumping, swimming, in a fist fight
#define ASK_EVERY 0.1   // seconds
#define DEGREES 57.29578f
#define LEAST 0.3f      // degrees that are not worth a call
#define TOLD_EVERY 5.0
#define REFUSED 30      // times in a row that the body was not where it had been put
#define AGAIN 10.0      // seconds until it is tried again: the character may just have been hurt, or died
#define TRIES 6         // of these, until it is left to the game for good

static struct {
    double wait, told;
    bool free, refused, seen;
    float put;       // where it was put last; NAN: it was not
    int astray;
    double alone[2]; // seconds for which the game, which would not have it turned, has it: walking, standing
    int times[2];
    unsigned puts, count, walked, aimed;
    float off, off_walking, off_aiming;
} b = {.put = NAN};

static bool ask(uint64_t hash, const uint64_t *args, size_t count, uint64_t *results, size_t room) {
    return host->natives.invoke && host->natives.invoke(hash, args, count, results, room);
}

static bool player(uint64_t ped[2]) {
    ped[0] = ped[1] = 0;
    return ask(PLAYER_PED_ID, NULL, 0, ped, 2) && (ped[0] | ped[1]);
}

static bool yes(uint64_t hash, const uint64_t ped[2]) {
    const uint64_t args[4] = {ped[0], ped[1]};
    uint64_t r[2] = {0};
    return ask(hash, args, 4, r, 1) && r[0] & 0xFF;
}

bool body_free(void) { return b.free; }

static void look_whether_free(const uint64_t ped[2]) {
    b.free = true;
    for (size_t i = 0; i < sizeof TAKEN / sizeof TAKEN[0] && b.free; i++) b.free = !yes(TAKEN[i], ped);
}

void body_tick(double dt) {
    if (!aim_turns_body()) { // then the game is asked nothing
        b.free = false, b.put = NAN, b.astray = 0, b.wait = 0;
        return;
    }
    uint64_t ped[2];
    b.wait -= dt > 0 ? dt : 0;
    for (int i = 0; i < 2; i++) b.alone[i] -= dt > 0 && b.alone[i] > 0 ? dt : 0;
    const bool looks = b.wait <= 0;
    float to;
    bool aims;
    const bool turns = aim_body(&to, &aims) && b.free && !b.refused;
    if (!turns) b.put = NAN, b.astray = 0;
    if (!looks && !turns) return;
    if (!player(ped)) {
        b.free = false, b.put = NAN;
        return;
    }
    if (looks) look_whether_free(ped), b.wait = ASK_EVERY;
    if (!turns || !b.free) return;

    uint64_t r[2] = {0};
    float is;
    if (!ask(GET_ENTITY_HEADING, ped, 2, r, 1)) return;
    memcpy(&is, r, 4);
    if (!isfinite(is) || fabsf(is) > 6.4f) { // no angle in radians: this is not the function it is taken for
        b.refused = true;
        say(PENGVIN_LOG_WARN, "body: the game says the character faces %g, which is not understood: the body is not turned", (double)is);
        return;
    }
    const float off = aim_wrap(to - is) * DEGREES;
    if (!b.seen) say(PENGVIN_LOG_INFO, "body: the character faces %.1f and the look is at %.1f: it is turned along from here on", (double)(is * DEGREES), (double)(to * DEGREES));
    b.seen = true;
    const bool stands = yes(IS_PED_STILL, ped);
    if (aims) b.off_aiming += fabsf(off), b.aimed++;
    else if (stands) b.off += fabsf(off), b.count++;
    else b.off_walking += fabsf(off), b.walked++;
    // Where it was put it should be, but for what the game's own steps did to it since.
    b.astray = isfinite(b.put) && fabsf(aim_wrap(b.put - is)) * DEGREES > 10 ? b.astray + 1 : 0;
    if (b.astray >= REFUSED) {
        const bool for_good = ++b.times[stands] >= TRIES;
        b.alone[stands] = for_good ? INFINITY : AGAIN;
        b.astray = 0, b.put = NAN;
        say(PENGVIN_LOG_WARN, "body: the character does not stay turned (it faces %.1f and was to face %.1f): while it %s it is left to the game %s", (double)(is * DEGREES), (double)(to * DEGREES),
            stands ? "stands" : "walks", for_good ? "from here on" : "for 10 s");
        return;
    }
    // One rule, standing, walking and aiming.
    if (fabsf(off) >= LEAST && b.alone[stands] <= 0) {
        const float in_turn = to < 0 ? to + 6.28318531f : to;
        uint64_t args[3] = {ped[0], ped[1], 0}, none[2];
        memcpy(&args[2], &in_turn, 4);
        ask(SET_ENTITY_HEADING, args, 3, none, 1);
        b.put = to, b.puts++;
    } else b.put = NAN;

    b.told += dt > 0 && dt < 0.1 ? dt : 0.1;
    if (b.told < TOLD_EVERY) return;
    say(PENGVIN_LOG_INFO, "body: standing it was %.1f degrees behind the look on average, turned %u times; walking %.1f, over %u frames; aiming %.1f, over %u",
        (double)(b.count ? b.off / (float)b.count : 0), b.puts, (double)(b.walked ? b.off_walking / (float)b.walked : 0), b.walked,
        (double)(b.aimed ? b.off_aiming / (float)b.aimed : 0), b.aimed);
    b.told = 0, b.off = b.off_walking = b.off_aiming = 0, b.count = b.walked = b.aimed = b.puts = 0;
}
