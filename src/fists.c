// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Punches: on foot, in first person and with empty hands, a closed fist that moves fast and
// reaches a person is a hit. Then one of two things: the game's own punch, by its button on our gamepad, so that the game does with
// it whatever it does; or the fist itself does the harm. What becomes of that person is in struck.c. Off, or with something in the hands, the game is asked nothing.
//
// All of it is on the game's script thread. Where the fists are in the world comes from own_hands.c.
#define _GNU_SOURCE
#include "controllers.h"
#include "module.h"
#include "own_hands.h"
#include "people.h"
#include "play.h"
#include "view.h"


#define TITLE_TIMESTAMP 1794606036u // 1.0.2.1

// Names, numbers and arguments; more of them in people.h.
#define GET_PED_NEARBY_PEDS 0x8173B594DC070A03u // (person, where to, -1): the first cell there is the address of a list
#define GET_PED_BONE_INDEX 0x41A551CEC0BD72F7u // (person, the bone's name) index, below 0 for none
#define HEAD_BONE 0x34C53E77u  // skel_head
#define CHEST_BONE 0x2B3FA955u // skel_spine3

#define ASK_SECONDS 0.1f    // between questions about the player
#define PEOPLE_SECONDS 0.3f // and about who is near, while a hand is a fist
#define LISTED 24           // of the game's list so many are looked at,
#define AT_ONCE 3           // so many in one frame,
#define NEAR 3              // and so many are kept, the nearest,
#define WITHIN 2.2f         // and none further from the player's middle than this
#define LIST_MOST 512u

#define FIST 0.6f          // a grip closed so far is a fist
#define READY_SPEED 0.7f   // metres a second in the room: slower than this a fist rests
#define NO_HAND_SPEED 14.0f // from one frame to the next: the room was turned, or the headset found the hand somewhere else
#define SPEED_SECONDS 0.05f // the speed is that over at least so long
#define KNUCKLES 0.05f     // from the middle of the grip to the front of the fist
#define HEAD_ROUND 0.20f   // from the middle of the head to that front
#define BODY_ROUND 0.26f   // the same from the middle of the body,
#define BODY_LONG 0.35f    // which goes on so far below the chest
#define AGAIN 0.25f        // seconds until the same fist can hit again, and not before
#define DRAWN_BACK 0.12f   // it was drawn back so far toward the player, metres,
#define RESTED 0.15f       // or was slow for so long, seconds
#define PAST 8

enum { NO_PUNCH, GAMES_PUNCH, OWN_FORCE, CHOICES };
enum { LEFT, RIGHT };

static struct {
    pengvin_config_id_t which;
    double time;
    bool may, empty, told_first, told_pad, told_blind;
    float asked, listed; // seconds since
    person near[NEAR];
    int people;
    struct {
        struct { double when; vec at; } past[PAST]; // in the room
        int n;
        bool spent; // it has hit, and was neither drawn back nor at rest since
        double hit;
        float far, slow; // how far from the head it hit, over the ground; seconds it has been slow
    } fist[2];
} f;

static bool read_at(uintptr_t at, void *to, size_t n) { return at >= 0x10000 && host->memory.read(at, (uint8_t *)to, n); }

// The people around the player, the nearest first: a list from the game, looked through a few at a time.
static struct { uint64_t me[2], id[LISTED][2]; float here[3], away[NEAR]; int count, next; person found[NEAR]; int people; } list;

static void list_people(void) {
    list.count = list.next = list.people = 0;
    if (!ask(PLAYER_PED_ID, NULL, 0, list.me, 2) || !(list.me[0] | list.me[1]) || !place(GET_ENTITY_COORDS, list.me, 0, list.here)) return;
    _Alignas(16) volatile uint64_t block[8] = {0};
    const uint64_t args[] = {list.me[0], list.me[1], (uint64_t)(uintptr_t)block, 0xFFFFFFFFu};
    uint64_t none[1], count = 0;
    if (!ask(GET_PED_NEARBY_PEDS, args, 4, none, 1)) return;
    const uintptr_t at = (uintptr_t)block[0];
    if (!read_at(at + 0x10, &count, 8) || count > LIST_MOST) return;
    const int n = count < LISTED ? (int)count : LISTED;
    if (n && read_at(at + 0x28, list.id, (size_t)n * 16)) list.count = n;
}

static void look_at_some(void) {
    for (int k = 0; k < AT_ONCE && list.next < list.count; k++) {
        const uint64_t *id = list.id[list.next++];
        float at[3];
        if (!(id[0] | id[1]) || (id[0] == list.me[0] && id[1] == list.me[1]) || !is(DOES_ENTITY_EXIST, id) || !place(GET_ENTITY_COORDS, id, 0, at)) continue;
        const float far = apart(at, list.here);
        if (!(far < WITHIN) || is(IS_ENTITY_DEAD, id) || struck_child(id)) continue;
        person p = {.id = {id[0], id[1]}};
        for (int bone = 0; bone < 2; bone++) {
            const uint64_t of[] = {id[0], id[1], bone ? CHEST_BONE : HEAD_BONE};
            uint64_t index[1] = {0};
            *(bone ? &p.chest : &p.head) = ask(GET_PED_BONE_INDEX, of, 3, index, 1) ? (int32_t)index[0] : -1;
        }
        int i = list.people < NEAR ? list.people++ : NEAR;
        for (; i > 0 && list.away[i - 1] > far; i--)
            if (i < NEAR) list.found[i] = list.found[i - 1], list.away[i] = list.away[i - 1];
        if (i < NEAR) list.found[i] = p, list.away[i] = far;
    }
    if (list.next < list.count && f.people) return; // until this list is through, those of the last one stay
    memcpy(f.near, list.found, sizeof f.near);
    f.people = list.people;
}

// Head and chest, or where they are of somebody who stands, when the game does not say.
static bool body_of(const person *p, float head[3], float chest[3]) {
    float at[3];
    if (!is(DOES_ENTITY_EXIST, p->id) || !place(GET_ENTITY_COORDS, p->id, 0, at)) return false;
    const bool known = p->head >= 0 && p->chest >= 0 && place(GET_WORLD_POSITION_OF_ENTITY_BONE, p->id, (uint32_t)p->head, head) &&
                       place(GET_WORLD_POSITION_OF_ENTITY_BONE, p->id, (uint32_t)p->chest, chest) && apart(head, at) < 2 && apart(chest, at) < 2;
    if (known) return true;
    if (!f.told_blind) say(PENGVIN_LOG_WARN, "fists: the game does not say where somebody's head is; a standing person is taken for granted");
    f.told_blind = true;
    memcpy(head, at, 12), memcpy(chest, at, 12);
    head[2] += 0.65f, chest[2] += 0.35f;
    return true;
}

static float from_line(const float p[3], const float a[3], const float b[3]) {
    float along = 0, long2 = 0, q[3];
    for (int i = 0; i < 3; i++) along += (p[i] - a[i]) * (b[i] - a[i]), long2 += (b[i] - a[i]) * (b[i] - a[i]);
    const float k = long2 > 0 ? fminf(fmaxf(along / long2, 0), 1) : 0;
    for (int i = 0; i < 3; i++) q[i] = a[i] + k * (b[i] - a[i]);
    return apart(p, q);
}

// Whether a fist that went from one place to another met this person: 0 no, 1 the body, 2 the head. It has to come nearer: one
// that is drawn back is no punch.
static int meets(const float start[3], const float end[3], const person *p) {
    float head[3], chest[3], belly[3], from[3], to[3];
    if (!body_of(p, head, chest)) return 0;
    for (int i = 0; i < 3; i++) { // the fist may be counted from a sector's corner
        const float sectors = i < 2 ? 32 * roundf((head[i] - end[i]) / 32) : 0;
        from[i] = start[i] + sectors, to[i] = end[i] + sectors;
    }
    const float neck = apart(head, chest);
    for (int i = 0; i < 3; i++) belly[i] = chest[i] + (neck > 0.05f ? (chest[i] - head[i]) / neck : i == 2 ? -1.0f : 0) * BODY_LONG;
    for (int k = 0; k <= 4; k++) {
        float at[3];
        for (int i = 0; i < 3; i++) at[i] = from[i] + (to[i] - from[i]) * (float)k / 4;
        const float h = apart(at, head), b = from_line(at, chest, belly);
        const bool on_head = h < HEAD_ROUND, on_body = b < BODY_ROUND;
        if (!on_head && !on_body) continue;
        const float before = on_head ? apart(from, head) : from_line(from, chest, belly), after = k ? (on_head ? h : b) : (on_head ? apart(to, head) : from_line(to, chest, belly));
        if (after < before) return on_head ? 2 : 1;
    }
    return 0;
}

static void hit(const person *p, const blow *b) {
    controllers_buzz(b->side, fminf(0.4f + 0.2f * (b->speed - PUNCH_SPEED), 1), 70);
    struck_by(p, b);
    if (b->own || play_punch() || f.told_pad) return;
    f.told_pad = true;
    say(PENGVIN_LOG_WARN, "fists: the game's own punch needs \"Play with VR controllers\" to be on");
    toast("Punches: turn on \"Play with VR controllers\", or let your fists do the harm themselves.", 6000);
}

// How fast the hand moves in the room, so that a walk or a turn with the stick is no punch.
static float speed_of(int side, vec at) {
    const int n = f.fist[side].n;
    float speed = 0;
    for (int k = 1; k <= PAST && k <= n; k++) {
        const int i = (n - k) % PAST;
        const float t = (float)(f.time - f.fist[side].past[i].when);
        const vec was = f.fist[side].past[i].at;
        if (t < SPEED_SECONDS && k < PAST && k < n) continue;
        if (t > 0) speed = sqrtf((at.x - was.x) * (at.x - was.x) + (at.y - was.y) * (at.y - was.y) + (at.z - was.z) * (at.z - was.z)) / t;
        break;
    }
    f.fist[side].past[n % PAST].when = f.time, f.fist[side].past[n % PAST].at = at;
    f.fist[side].n = n + 1;
    return speed;
}

static void forget(void) {
    f.fist[LEFT].n = f.fist[RIGHT].n = 0;
    f.people = list.count = list.next = 0, f.listed = PEOPLE_SECONDS;
}

void fists_tick(double dt, bool player_ready) {
    const uint32_t which = f.which ? host->config.get_choice(host->config.ctx, f.which) : NO_PUNCH;
    const float passed = dt > 0 && dt < 0.1 ? (float)dt : 0.1f;
    f.time += (double)passed;
    f.asked += passed, f.listed += passed;
    if (which == NO_PUNCH || !player_ready) struck_forget();
    struck_tick(passed);
    reload_view v = {0};
    if (which != NO_PUNCH && player_ready) controllers_see(&v);
    if (!v.head_known || !(v.hand[LEFT].held || v.hand[RIGHT].held)) {
        play_fists(false);
        f.may = false, f.asked = ASK_SECONDS;
        forget();
        return;
    }
    if (f.asked >= ASK_SECONDS) {
        f.asked = 0;
        f.may = game_in_first_person() && game_on_foot() && !game_has_player();
        f.empty = f.may && (!weapon_in_hand(LEFT) && !weapon_in_hand(RIGHT));
    }
    play_fists(f.empty);
    if (!f.empty) {
        forget();
        return;
    }
    const bool closed[2] = {v.hand[LEFT].held && v.hand[LEFT].squeeze >= FIST, v.hand[RIGHT].held && v.hand[RIGHT].squeeze >= FIST};
    if ((closed[LEFT] || closed[RIGHT]) && f.listed >= PEOPLE_SECONDS) {
        if (!f.told_first) say(PENGVIN_LOG_INFO, "fists: asking the game who is near"); // before the first unproven call
        f.told_first = true, f.listed = 0;
        list_people();
    }
    if (list.next < list.count) look_at_some();
    for (int side = 0; side < 2; side++) {
        const reload_hand *hand = &v.hand[side];
        if (!hand->held || !sound(hand->at, hand->way)) {
            f.fist[side].n = 0;
            continue;
        }
        const int last = f.fist[side].n - 1;
        const vec was = last >= 0 ? f.fist[side].past[last % PAST].at : hand->at;
        const vec step = {hand->at.x - was.x, hand->at.y - was.y, hand->at.z - was.z};
        const float moved = sqrtf(step.x * step.x + step.y * step.y + step.z * step.z);
        if (moved > NO_HAND_SPEED * passed) f.fist[side].n = 0;
        const float speed = speed_of(side, hand->at), far = hypotf(hand->at.x - v.head.x, hand->at.z - v.head.z), out = far - hypotf(was.x - v.head.x, was.z - v.head.z);
        f.fist[side].slow = speed < READY_SPEED ? f.fist[side].slow + passed : 0;
        if ((f.fist[side].slow >= RESTED || far < f.fist[side].far - DRAWN_BACK)) f.fist[side].spent = false;
        if (!closed[side] || !(speed >= PUNCH_SPEED) || !f.people) continue;
        if (out < -0.3f * moved) continue; // on its way back
        if ((f.fist[side].spent || f.time - f.fist[side].hit < (double)AGAIN)) continue;
        float from[3], to[3], knuckles[3];
        const float way[4] = {hand->way.x, hand->way.y, hand->way.z, hand->way.w};
        view_rotate(way, (const float[3]){0, -KNUCKLES, 0}, knuckles);
        const vec head = v.head;
        const float before[3] = {was.x - head.x + knuckles[0], was.y - head.y + knuckles[1], was.z - head.z + knuckles[2]},
                    now[3] = {hand->at.x - head.x + knuckles[0], hand->at.y - head.y + knuckles[1], hand->at.z - head.z + knuckles[2]};
        if (!own_hands_in_world(before, from) || !own_hands_in_world(now, to)) continue;
        for (int i = 0; i < f.people; i++) {
            const int where = meets(from, to, &f.near[i]);
            if (!where) continue;
            f.fist[side].spent = true, f.fist[side].hit = f.time, f.fist[side].far = far;
            if (is(IS_ENTITY_DEAD, f.near[i].id)) break; // since the list was made
            blow b = {.side = side, .head = where == 2, .own = which == OWN_FORCE, .speed = speed, .way = {to[0] - from[0], to[1] - from[1]}};
            const float over = hypotf(b.way[0], b.way[1]);
            b.way[0] = over > 1e-4f ? b.way[0] / over : 0, b.way[1] = over > 1e-4f ? b.way[1] / over : 0;
            hit(&f.near[i], &b);
            break;
        }
    }
}

void fists_start(void) {
    if (host->title_timestamp != TITLE_TIMESTAMP) return; // the names of its functions are this version's
    const pengvin_config_api_t *c = &host->config;
    const pengvin_utf8_t which[CHOICES] = {text("Off"), text("The game's own punch"), text("Your fist does the harm")};
    f.which = c->register_choice(c->ctx, text("fists"), text("Punches"),
                                 text("On foot in first person with empty hands: close a fist and hit somebody. Either that presses the game's punch button for you, or "
                                      "your fist does the harm, more when it is faster, and they flinch, hit back or run. A fist is grip and trigger together; each alone is the game's."),
                                 which, CHOICES, GAMES_PUNCH, NULL, 0);
    f.asked = ASK_SECONDS, f.listed = PEOPLE_SECONDS;
}
