// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// What becomes of somebody whom a fist met. Taking health from a person only changes a
// number: nobody in the game sees an attack in that. So the blow is dealt the way the game itself deals one, as harm done by the
// player with bare hands, with a shove and a cry. Then it is watched: whether health went, whether the head moved, whether they
// fight or run. What the game does not do by itself is asked of it, one thing after the other, and what does nothing is left out
// from then on. The log says of each hit what came of it.
//
// All of it is on the game's script thread.
#define _GNU_SOURCE
#include "people.h"

#include <stddef.h>
#include <stdio.h>

// Names, numbers and arguments.
#define APPLY_DAMAGE_TO_PED 0x29C0E72B968EA831u // (person, how much, 0, by whom, no, with what)
#define PLAY_PAIN 0xFC75A31343651E99u           // (person, 1, 0.0, no, no)
#define APPLY_FORCE_TO_ENTITY 0xCCC0F63B0EA170A2u // (thing, 1, force, where 0 0 0, 0, no, yes, yes, no, yes): metres a second more
#define TASK_COMBAT_PED 0xF8453B7B0E991B7Bu     // (person, whom, 0, 0, 0, 0)
#define TASK_FLEE_PED 0x9202831602BAE8A5u       // (person, from whom, 0, 0)
#define TRIGGER_FLINCH_AT_COORD 0x7021A23EF6E8E590u // (person, away from where, 0)
#define SET_ENTITY_HEALTH 0x742054EA53D89812u   // (thing, health, by whom, not if nothing can harm it, 0)
#define REQUEST_RAGDOLL 0x54B629567F80CD9Au     // (person, how) yes or no
#define GET_ENTITY_HEALTH 0x158C3F087DC97878u
#define GET_ENTITY_MAX_HEALTH 0x92E8F3C3EA28A89Fu // (thing, 0)
#define GET_ENTITY_MODEL 0x6DEF2C9A2589560Cu      // 64 bits
#define GET_ENTITY_POPULATION_TYPE 0x492847A4521D779Du // 1 to 5: people of the street, not of a story or a mission
#define HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY 0xEEBC537984918413u // (thing, by whom, yes, no)
#define IS_PED_HUMAN 0x566D8862467FF9E2u
#define IS_PED_RAGDOLL 0xA7E3A4AAB81B1688u
#define IS_PED_IN_COMBAT 0x9959D871B7A60E03u // (person, with whom)
#define IS_PED_FLEEING 0xC7E07B7D44331FF4u
#define IS_PED_RESPONDING_TO_THREAT 0xBCC0D32988ADA440u
#define BARE_HANDS 0x5595784Fu

#define ROWS 3
#define TOOK 0.05          // seconds after a hit until health must have gone
#define SHOWS_BY 0.15      // and until the body must show it, else the next thing is tried
#define SHOWS 0.08f        // it does when the head moved so far, metres, from where it was over the feet
#define WATCHED 1.2        // so long the head is looked at
#define LOOK_BACK 0.8      // what became of the health, for the log
#define MIND 0.5           // until somebody must fight or run by themselves, else they are told to
#define SLOW_MIND 1.5      // somebody who looks threatened gets longer, and so does the game's own punch, which has yet to land
#define ASK_MIND 0.12
#define OBEYS 0.7          // after being told
#define DOWN_LONGEST 6.0
#define FORGOTTEN 3.0      // somebody who was told so long ago, and is hit again, may be told again
#define STUMBLE_SPEED 2.0f // a lighter hit makes nobody stumble
#define TRIES 5            // of something that shows in fewer than one of so many: it is not waited for any more

enum { BLOW, FLINCH, STUMBLE, WAYS };
enum { NOTHING, FIGHT, RUN };
enum { DEALS, CRIES, SHOVES, FLINCHES, TELL_FIGHT, TELL_RUN, TAKES, FIRSTS };
static const char *const FIRST[FIRSTS] = {"the first blow dealt as the player's own", "the first cry", "the first shove", "the first flinch", "the first one told to fight back",
                                          "the first one told to run", "the first one that takes health by itself"};

typedef struct {
    bool on, took, shown, told, stopped; // stopped: nothing more is done to show it
    person who;
    blow b;
    double first, when, since, looked; // the first of several hits; this one; the last way to show it; last looked at the mind
    double asked;                      // when told to fight or run
    int health, left, most, way, wish;
    float rest[3], moved;
    const char *end; // what they made of it
} row;

static struct {
    double time;
    row row[ROWS];
    int tried[WAYS], seen[WAYS], ignored, dealt;
    bool told[FIRSTS];
    uint64_t me[2];
} s;

// The children of the story, by their models. A fact about the game's data.
static const uint64_t CHILDREN[] = {0x0c35475ba077197du, 0x180f4a1fcba671d1u, 0x1e0657d18fecfd68u, 0x372f027e73771625u, 0x4139e30af99494b2u, 0x5640fc525a6c67c8u,
                                    0x5c23677fdad9f94au, 0x6203a0911ec9ed9fu, 0x669280337599ef83u, 0x6f31987ffd4073cau, 0x7a7c358777e165acu, 0xab96ad1e06cf4c34u,
                                    0xabf0779886518a80u, 0xd10733beee09ddd1u, 0xea64bd339fbed457u, 0xff2c0baff73f3582u};

bool struck_child(const uint64_t id[2]) {
    uint64_t model[1] = {0};
    if (!ask(GET_ENTITY_MODEL, id, 2, model, 1)) return false;
    for (size_t i = 0; i < sizeof CHILDREN / sizeof *CHILDREN; i++) if (CHILDREN[i] == model[0]) return true;
    return false;
}

static void first(int what) { // before a call that may end the game: should it end there, the log's last line names it
    if (!s.told[what]) say(PENGVIN_LOG_INFO, "fists: %s", FIRST[what]);
    s.told[what] = true;
}
static uint64_t bits(float x) { uint32_t b; memcpy(&b, &x, 4); return b; }
static uint64_t two(float x, float y) { return bits(x) | bits(y) << 32; }
static int health_of(const person *p, bool most) {
    const uint64_t args[] = {p->id[0], p->id[1], 0};
    uint64_t r[1] = {0};
    return ask(most ? GET_ENTITY_MAX_HEALTH : GET_ENTITY_HEALTH, args, most ? 3 : 2, r, 1) ? (int32_t)r[0] : -1;
}
static bool with_me(uint64_t hash, const person *p, size_t count) {
    const uint64_t args[6] = {p->id[0], p->id[1], s.me[0], s.me[1], 1, 0};
    uint64_t r[1] = {0};
    return ask(hash, args, count, r, 1) && r[0] & 0xFF;
}
static bool head_over_feet(const person *p, float out[3]) {
    float head[3], feet[3];
    if (p->head < 0 || !place(GET_ENTITY_COORDS, p->id, 0, feet) || !place(GET_WORLD_POSITION_OF_ENTITY_BONE, p->id, (uint32_t)p->head, head) || apart(head, feet) > 2.5f) return false;
    for (int i = 0; i < 3; i++) out[i] = head[i] - feet[i];
    return true;
}

static void take_health(row *r) {
    first(TAKES);
    uint64_t none[1];
    const uint64_t args[] = {r->who.id[0], r->who.id[1], (uint32_t)r->left, s.me[0], s.me[1], true, 0};
    ask(SET_ENTITY_HEALTH, args, 7, none, 1);
}
static void go_down(const row *r, int32_t least, int32_t most) {
    _Alignas(16) struct { uint32_t kind; int32_t least, most, mode; uint8_t between[0x40]; uint32_t bone; uint8_t more[0x1C]; uint64_t by[2]; } how = {
        .kind = 0xE7A8CDF1u /* script */, .least = least, .most = most, .by = {s.me[0], s.me[1]}};
    _Static_assert(sizeof how == 0x80 && offsetof(__typeof__(how), bone) == 0x50 && offsetof(__typeof__(how), by) == 0x70, "as the game has it");
    const uint64_t down[] = {r->who.id[0], r->who.id[1], (uint64_t)(uintptr_t)&how};
    uint64_t none[1];
    ask(REQUEST_RAGDOLL, down, 3, none, 1);
}

// Whether something that should show a hit is worth waiting for.
static bool useless(int way) { return s.tried[way] >= TRIES && s.seen[way] * TRIES < s.tried[way]; }

static void show(row *r, int way) {
    uint64_t none[1];
    r->way = way, r->since = s.time, s.tried[way] += r->who.head >= 0; // it counts where it could be seen
    if (way == STUMBLE) go_down(r, 150, 450);
    if (way != FLINCH) return;
    float at[3];
    if (!place(GET_ENTITY_COORDS, r->who.id, 0, at)) return;
    first(FLINCHES);
    const uint64_t args[] = {r->who.id[0], r->who.id[1], two(at[0] - r->b.way[0], at[1] - r->b.way[1]), bits(at[2] + 0.5f), 0};
    ask(TRIGGER_FLINCH_AT_COORD, args, 5, none, 1);
}
static void next_way(row *r) {
    for (int way = r->way + 1; way < WAYS; way++) {
        if ((way == STUMBLE && r->b.speed < STUMBLE_SPEED) || useless(way)) continue;
        show(r, way);
        return;
    }
    r->stopped = true;
}

// The fist's own force: a share of what this person can have at most.
static void deal(row *r) {
    const blow *b = &r->b;
    if (r->health <= 0) return;
    const float hard = fminf((b->speed - PUNCH_SPEED) / (HARD_SPEED - PUNCH_SPEED), 1), share = (0.04f + 0.05f * hard) * (b->head ? 1.6f : 1);
    const int less = (int)lroundf(fmaxf((float)r->most * share, 1));
    r->left = r->health > less ? r->health - less : 0;
    uint64_t none[1];
    const uint64_t *id = r->who.id;
    if (s.ignored >= 3 && !s.dealt) { // the game takes no such blow
        take_health(r);
        r->took = true;
    } else {
        first(DEALS);
        const uint64_t args[] = {id[0], id[1], (uint32_t)less, 0, s.me[0], s.me[1], 0, BARE_HANDS};
        ask(APPLY_DAMAGE_TO_PED, args, 8, none, 1);
    }
    s.tried[BLOW] += r->who.head >= 0;
    first(CRIES);
    const uint64_t cry[] = {id[0], id[1], 1, bits(0), 0, 0};
    ask(PLAY_PAIN, cry, 6, none, 1);
    if (b->way[0] != 0 || b->way[1] != 0) {
        first(SHOVES);
        const float push = 1.5f + 2.5f * hard;
        const uint64_t shove[] = {id[0], id[1], 1, two(b->way[0] * push, b->way[1] * push), bits(0), 0, 0, 0, 0, 1, 1, 0, 1};
        ask(APPLY_FORCE_TO_ENTITY, shove, 13, none, 1);
    }
    if ((b->head && b->speed >= HARD_SPEED) || r->left * 3 < r->most) {
        go_down(r, 900, 1800);
        r->stopped = true; // that shows enough
    } else if (useless(BLOW))
        next_way(r);
}

static void tell_health(row *r) {
    r->told = true;
    const int now = health_of(&r->who, false);
    say(PENGVIN_LOG_INFO, "fists: the %s fist met somebody's %s at %.1f m/s: health %d of %d before, %d now%s", r->b.side ? "right" : "left", r->b.head ? "head" : "body",
        (double)r->b.speed, r->health, r->most, now, now >= r->health ? "; it did no harm" : "");
}
static void close_row(row *r) {
    static const char *const BY[WAYS] = {"from the hit itself", "with the flinch", "with the stumble"};
    r->on = false;
    if (!is(DOES_ENTITY_EXIST, r->who.id)) return;
    if (!r->told) tell_health(r);
    char moved[48];
    snprintf(moved, sizeof moved, "%.0f cm", (double)r->moved * 100);
    say(PENGVIN_LOG_INFO, "fists: the head moved %s%s%s; %s; %s", r->who.head < 0 ? "nobody knows how far" : moved, r->shown ? ", " : "", r->shown ? BY[r->way] : "", r->end,
        with_me(HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY, &r->who, 6) ? "the game counts it as the player's" : "the game does not count it as the player's");
}

void struck_by(const person *p, const blow *b) {
    if (!ask(PLAYER_PED_ID, NULL, 0, s.me, 2) || !(s.me[0] | s.me[1])) return;
    row *r = NULL, was = {0};
    for (int i = 0; i < ROWS; i++) if (s.row[i].on && !memcmp(s.row[i].who.id, p->id, sizeof p->id)) r = &s.row[i];
    if (r) {
        if (!r->told) tell_health(r);
        was = *r;
        if (s.time - was.asked > FORGOTTEN) was.wish = NOTHING;
    }
    for (int i = 0; i < ROWS && !r; i++) if (!s.row[i].on) r = &s.row[i];
    if (!r) {
        r = &s.row[0];
        for (int i = 1; i < ROWS; i++) if (s.row[i].when < r->when) r = &s.row[i];
        r->end = "somebody else was hit", close_row(r);
    }
    *r = (row){.on = true, .who = *p, .b = *b, .first = was.on ? was.first : s.time, .when = s.time, .since = s.time, .wish = was.wish, .asked = was.asked};
    r->health = health_of(p, false), r->most = health_of(p, true);
    if (r->most < r->health) r->most = r->health;
    if (!head_over_feet(p, r->rest)) r->who.head = -1;
    r->took = !b->own;
    if (b->own) deal(r);
}

// Whether the blow took health; the body shows it; and if not, what comes next.
static void watch_body(row *r) {
    const double age = s.time - r->when;
    if (!r->took && age >= TOOK) {
        r->took = true;
        if (health_of(&r->who, false) < r->health) s.dealt++;
        else {
            take_health(r);
            if (health_of(&r->who, false) < r->health && ++s.ignored == 3 && !s.dealt) say(PENGVIN_LOG_WARN, "fists: the game takes no blow dealt like that; the health goes by itself");
        }
    }
    float at[3];
    if (age > WATCHED || !head_over_feet(&r->who, at)) at[0] = NAN;
    const float moved = apart(at, r->rest);
    if (r->who.head >= 0 && isfinite(moved)) r->moved = fmaxf(r->moved, moved);
    if (!r->shown && r->moved >= SHOWS) {
        r->shown = true;
        if (r->b.own) s.seen[r->way]++;
    }
    if (r->b.own && !r->shown && !r->stopped && s.time - r->since >= SHOWS_BY) next_way(r);
}

static void tell(row *r, int now) {
    // Somebody badly hurt runs, and so do three in eight of the others, always the same.
    const bool timid = ((r->who.id[0] ^ r->who.id[1]) * 0x9E3779B97F4A7C15u) >> 61 >= 5, hurt = now * 5 < r->most * 2;
    r->wish = timid || hurt ? RUN : FIGHT, r->asked = s.time;
    first(r->wish == RUN ? TELL_RUN : TELL_FIGHT);
    const uint64_t args[8] = {r->who.id[0], r->who.id[1], s.me[0], s.me[1]};
    uint64_t none[1];
    if (r->wish == RUN) ask(TASK_FLEE_PED, args, 6, none, 1);
    else ask(TASK_COMBAT_PED, args, 8, none, 1);
}

// Whether they fight or run, and if they do neither, that they are told to. Sets r->end once it is known.
static void watch_mind(row *r) {
    const double age = s.time - r->first;
    if (age < MIND || s.time - r->when < SHOWS_BY || s.time - r->looked < ASK_MIND) return;
    r->looked = s.time;
    if (is(IS_ENTITY_DEAD, r->who.id)) { r->end = "they are dead"; return; }
    const bool fights = with_me(IS_PED_IN_COMBAT, &r->who, 4), runs = !fights && is(IS_PED_FLEEING, r->who.id);
    if ((fights || runs) ) {
        r->end = r->wish ? (fights ? "they were told to, and fight back" : "they were told to, and run") : fights ? "they fight back by themselves" : "they run by themselves";
        return;
    }
    if (r->wish) {
        if (s.time - r->asked >= OBEYS) r->end = r->wish == RUN ? "they were told to run, and do not" : "they were told to fight back, and do not";
        return;
    }
    if (is(IS_PED_RAGDOLL, r->who.id)) { // told once they are on their feet
        if (age > DOWN_LONGEST) r->end = "they are still down";
        return;
    }
    if ((!r->b.own || is(IS_PED_RESPONDING_TO_THREAT, r->who.id)) && age < SLOW_MIND) return;
    if (!r->b.own) { r->end = is(IS_PED_RESPONDING_TO_THREAT, r->who.id) ? "they feel threatened" : "they neither fight nor run"; return; }
    uint64_t kind[1] = {0};
    if (!is(IS_PED_HUMAN, r->who.id)) r->end = "an animal, left to the game";
    else if ((!ask(GET_ENTITY_POPULATION_TYPE, r->who.id, 2, kind, 1) || (uint32_t)kind[0] < 1 || (uint32_t)kind[0] > 5)) r->end = "somebody of the story, left to the game";
    else if (game_has_player()) r->end = "a scene came up";
    else tell(r, health_of(&r->who, false));
}

void struck_tick(float passed) {
    s.time += (double)passed;
    for (int i = 0; i < ROWS; i++) {
        row *r = &s.row[i];
        if (!r->on) continue;
        if (!is(DOES_ENTITY_EXIST, r->who.id)) { // the game has taken them away: nothing more is asked about them
            r->on = false;
            continue;
        }
        watch_body(r);
        if (!r->told && s.time - r->when >= LOOK_BACK) tell_health(r);
        if (!r->end) watch_mind(r);
        if (r->end && s.time - r->when >= WATCHED) close_row(r);
    }
}
void struck_forget(void) {
    for (int i = 0; i < ROWS; i++) s.row[i].on = false;
}
