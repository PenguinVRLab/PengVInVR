// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The character's own arms, put where the controllers are, in first person.
//
// The game poses every skeleton in one function. After it has posed the player's, the turns of upper arm, forearm and hand are
// written anew, and those of the fingers of a hand that holds no gun; and the game's own update of the skeleton is run once more,
// so that everything that hangs on the hand, the gun too, goes with it. The places and the skeleton's layout,
// for the game's version 1.0.2.1:
//
//   POSE(skeleton)                      poses it; may run on several threads, a skeleton on one at a time
//   UPDATE(skeleton)                    works out the bones' places from their turns
//   WORLD_PLACE(skeleton, out, bone)    where a bone is in the world
//   BONE_INDEX(skeleton, name, out)     by the hash of the bone's name
//
//   skeleton + 0x00  its buffer: per slot 12 floats against the bone it hangs on (turn, place, scale), n of them; one more;
//                    n in the character's own space; then a slot for each bone, 16 bits, below 0 for none
//   skeleton + 0x18, + 0x198  what each bone hangs on, the first n0 bones and the others
//   skeleton + 0x1D0, + 0x1D4, + 0x1D8  n0, how many bones, n
//
// The script thread works out where the hands are to be in the character's own space, once per frame, and asks the game what it
// may ask only there. The posing thread only does the sums of limb.c.
#define _GNU_SOURCE
#include "own_hands.h"

#include "aim.h"
#include "code_is.h"
#include "controllers.h"
#include "limb.h"
#include "module.h"
#include "view.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TITLE_TIMESTAMP 1794606036u // 1.0.2.1
#define POSE 0x04DA5740u
#define UPDATE 0x04DA4DB0u
#define WORLD_PLACE 0x04FB4F10u
#define BONE_INDEX 0x000746E0u
#define PLAYER 0x0AB56E38u    // the address of the player's body
#define SKELETON_OF 0xA8u     // in the body's table of functions: gives its skeleton
#define IMAGE_SIZE 184995840u // the game's

#define ASK_NS 100000000    // between questions about the player
#define BIND_NS 500000000   // and about the skeleton
#define FRESH_NS 250000000  // an order, a camera and a controller are nothing after this
#define COME 0.2f           // seconds from the game's pose to the controllers, and back
#define TOLD_EVERY 5.0      // seconds

#define LONGEST 1.3f       // the arm grows so much at most, where the player's hand is further than the character's reaches
#define CLOSES 0.12f       // seconds from the fingers of the game's pose to the player's
#define KNUCKLE_FROM 0.055f // metres from the wrist: what is nearer is a bone within the palm
#define RELAXED 0.12f      // how far an open hand is closed

enum { GAMES_OWN, FREE_HAND, BOTH_HANDS, CHOICES };
enum { LEFT, RIGHT };

typedef struct {
    float r[3][3], at[3]; // right, forward, up in the world; the place within a sector or not, see nearby()
    float look[3][3];     // the game's own camera, which its gun points along
    float picture[4];     // in the room
    int64_t when;
} drawn;

typedef struct {
    int64_t when;
    uintptr_t skeleton;
    int32_t n, count;
    int16_t slot[2][LIMB_BONES], hangs[2][LIMB_BONES], knuckle[2][2]; // knuckles: of the index and the little finger; -1: not known
    float weight[2];
    float fist[2][3], barrel[2][3], thumb[2][3], elbow[2][3]; // in the character's own space
    float look[4]; // the turn of the gun's frame while it is known to point along the game's look
    uint32_t gun_hand, points;
    uint32_t holds[2]; // a gun is in it: its fingers are the game's
    int16_t joint[2][FINGERS][FINGER_JOINTS], under[2][FINGERS][FINGER_JOINTS]; // slots, and those of what each joint hangs on; -1: none
    float fingers[2], closed[2][3], around[2]; // how much the fingers are the player's; thumb, index, the others: 0 open, 1 closed
    float seen[2][HAND_NUMBERS];               // the controllers these were, from the head in the room: the place, and the turn
} order;

typedef struct {
    int64_t when;
    float wrist[2][3], reach[2];
    float games[2][3]; // where the game itself had the wrist
    uint32_t asked[2], turned[2]; // turned: the hand's own way, not only its place
    float seen[2][HAND_NUMBERS];
    hand_shape shape[2];
} report;

// One thread writes, another reads and never waits.
#define WORDS 256
typedef struct {
    atomic_uint version; // odd while it is being written
    _Atomic uint32_t words[WORDS];
} board;
_Static_assert(sizeof(order) <= WORDS * 4 && sizeof(drawn) <= WORDS * 4 && sizeof(report) <= WORDS * 4, "a board is too small");

static struct {
    pengvin_config_id_t which;
    bool tried, holds; // the game's function is held
    atomic_bool open;  // the posing threads are to look
    _Atomic uintptr_t skeleton;
    board camera, order, report;
    atomic_uint poses, faults;

    // The script thread's.
    order is;
    uintptr_t body;
    float weight[2];
    int64_t asked, bound, idle_since;
    bool may, told_bones, told_refused, told_far;
    uint16_t bones[2][LIMB_BONES], root[3]; // root: both shoulders and the hips
    struct { uintptr_t skeleton, buffer; int32_t count; int tries; } fingers_of; // where they were looked for
    float fingers[2]; // as in the order
    double since_told;
    struct { double off, wanted; unsigned times, astray, blind; } sums;

    // The posing thread's.
    struct { int16_t slot; bool moved; float ours[7], games[7]; } items[2][LIMB_BONES + FINGERS * FINGER_JOINTS]; // turn and place, written last, and what the game had there
    int written[2];
    uintptr_t wrote; // the skeleton they are in; 0: none
    float grip[4];   // the hand's turn within the gun's frame
    float steady[4];
    int steadies;
    bool gripped;
} o;

__attribute__((visibility("hidden"))) uintptr_t pvvr_pose;
void pvvr_on_pose(void);
__attribute__((ms_abi, used, visibility("hidden"))) void pvvr_posed(uintptr_t skeleton);

__asm__(".text\n"
        ".hidden pvvr_on_pose\n.globl pvvr_on_pose\n.type pvvr_on_pose, @function\n"
        "pvvr_on_pose:\n"
        "    push %rbx\n"
        "    mov %rcx, %rbx\n"
        "    sub $0x30, %rsp\n"
        "    call *pvvr_pose(%rip)\n"
        "    mov %rax, 0x20(%rsp)\n"
        "    movsd %xmm0, 0x28(%rsp)\n"
        "    mov %rbx, %rcx\n"
        "    call pvvr_posed\n"
        "    mov 0x20(%rsp), %rax\n"
        "    movsd 0x28(%rsp), %xmm0\n"
        "    add $0x30, %rsp\n"
        "    pop %rbx\n"
        "    ret\n");

static int64_t now_ns(void) {
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static void put(board *b, const void *from, size_t bytes) {
    uint32_t words[WORDS] = {0};
    memcpy(words, from, bytes);
    atomic_fetch_add_explicit(&b->version, 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (size_t i = 0; i < (bytes + 3) / 4; i++) atomic_store_explicit(&b->words[i], words[i], memory_order_relaxed);
    atomic_fetch_add_explicit(&b->version, 1, memory_order_release);
}
static bool get(board *b, void *into, size_t bytes) {
    for (int attempt = 0; attempt < 16; attempt++) {
        const unsigned before = atomic_load_explicit(&b->version, memory_order_acquire);
        if (before == 0) return false;
        uint32_t words[WORDS];
        for (size_t i = 0; i < (bytes + 3) / 4; i++) words[i] = atomic_load_explicit(&b->words[i], memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (before % 2 || atomic_load_explicit(&b->version, memory_order_relaxed) != before) continue;
        memcpy(into, words, bytes);
        return true;
    }
    return false;
}

static float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void minus(const float a[3], const float b[3], float out[3]) { for (int i = 0; i < 3; i++) out[i] = a[i] - b[i]; }
static void cross(const float a[3], const float b[3], float out[3]) {
    const float c[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    memcpy(out, c, sizeof c);
}
static float unit(float v[3]) {
    const float one = sqrtf(dot(v, v));
    for (int i = 0; i < 3; i++) v[i] = one > 1e-6f ? v[i] / one : 0;
    return one;
}

// ---- The posing thread

static uintptr_t slot_at(uintptr_t buffer, int slot) { return buffer + (uintptr_t)slot * 48; }
static void read_own(uintptr_t buffer, int n, int slot, float turn[4], float at[3]) { // in the character's own space
    const uintptr_t from = slot_at(buffer, n + 1 + slot);
    if (turn) memcpy(turn, (const void *)from, 16);
    if (at) memcpy(at, (const void *)(from + 16), 12);
}
typedef __attribute__((ms_abi)) void (*update_fn)(uintptr_t skeleton);
static void update(uintptr_t skeleton) {
    ((update_fn)(host->title_base + UPDATE))(skeleton);
}

// The way from the wrist to the knuckles, and from the little finger to the index. False: not known.
static bool palm_of(const order *w, uintptr_t buffer, int side, const float wrist[3], float along[3], float across[3]) {
    const int16_t *k = w->knuckle[side];
    if (k[0] < 0 || k[1] < 0) return false;
    float index[3], little[3], middle[3];
    read_own(buffer, w->n, k[0], NULL, index), read_own(buffer, w->n, k[1], NULL, little);
    for (int i = 0; i < 3; i++) middle[i] = (index[i] + little[i]) / 2 - wrist[i], across[i] = index[i] - little[i];
    memcpy(along, middle, sizeof middle);
    const float length = unit(along), width = unit(across);
    return length > 0.03f && length < 0.2f && width > 0.02f && width < 0.15f && fabsf(dot(along, across)) < 0.7f;
}

// A bone's turn and place against the one it hangs on are written, and what the game had there is kept.
static void write_bone(int side, uintptr_t buffer, int slot, const float turn[4], const float shift[3]) {
    __typeof__(o.items[0][0]) *it = &o.items[side][o.written[side]++];
    void *local = (void *)slot_at(buffer, slot);
    memcpy(it->games, local, sizeof it->games);
    memcpy(it->ours, it->games, sizeof it->ours);
    memcpy(it->ours, turn, 16);
    it->slot = (int16_t)slot, it->moved = false;
    for (int i = 0; shift && i < 3; i++) it->ours[4 + i] += shift[i], it->moved |= shift[i] != 0;
    memcpy(local, it->ours, it->moved ? sizeof it->ours : 16);
}

// The fingers as the player's are. hand: as the game has it; the fingers go with it wherever it is put.
static void pose_fingers(const order *w, uintptr_t buffer, int side, const limb_bone *hand, const float along[3], const float palm[3], report *r) {
    float own[4], back[4];
    if (!turn_of_two(along, (const float[3]){palm[1] * along[2] - palm[2] * along[1], palm[2] * along[0] - palm[0] * along[2], palm[0] * along[1] - palm[1] * along[0]}, own)) return;
    turn_back(own, back);
    for (int f = 0; f < FINGERS; f++) {
        finger_bones is = {0};
        for (int j = 0; j < FINGER_JOINTS && w->joint[side][f][j] >= 0; j++, is.count++) {
            float at[3], turn[4], hangs[4];
            read_own(buffer, w->n, w->joint[side][f][j], turn, at), read_own(buffer, w->n, w->under[side][f][j], hangs, NULL);
            minus(at, hand->at, at);
            turn_vector(back, at, is.at[j]), turn_times(back, turn, is.turn[j]), turn_times(back, hangs, is.hangs[j]);
        }
        float ways[FINGER_JOINTS][3], turns[FINGER_JOINTS][4];
        finger_ways(f, side == RIGHT, w->closed[side][f < MIDDLE ? f : 2], w->around[side], ways);
        const float weight = w->weight[side] * w->fingers[side];
        if (!finger_solve(&is, f, ways, weight, turns, r->shape[side].finger[f])) continue;
        r->shape[side].fingers |= 1u << f;
        for (int j = 0; j < is.count && weight > 0; j++) write_bone(side, buffer, w->joint[side][f][j], turns[j], NULL);
    }
}

// The gun's frame: x where it points, y up.
static void grip_of(const order *w, const float hand[4]) {
    float back[4], is[4];
    turn_back(w->look, back);
    turn_times(back, hand, is);
    float same = 0;
    for (int i = 0; i < 4; i++) same += is[i] * o.steady[i];
    o.steadies = fabsf(same) > 0.99985f ? o.steadies + 1 : 0; // two degrees
    if (!o.steadies) memcpy(o.steady, is, sizeof is);
    if (o.steadies < 12) return;
    if (!o.gripped) say(PENGVIN_LOG_INFO, "own hands: how the gun lies in the hand is known now");
    memcpy(o.grip, is, sizeof is), o.gripped = true;
    o.steadies = 0;
}

static void pose(const order *w) {
    const uintptr_t skeleton = w->skeleton;
    uintptr_t buffer;
    int32_t n, count;
    memcpy(&buffer, (const void *)skeleton, 8), memcpy(&count, (const void *)(skeleton + 0x1D4), 4), memcpy(&n, (const void *)(skeleton + 0x1D8), 4);
    if (n != w->n || count != w->count || buffer < 0x10000) return; // it is made anew: the script thread will see
    atomic_fetch_add_explicit(&o.poses, 1, memory_order_relaxed);
    // A pose the game did not write anew has ours in it still. Its own goes back first. It may write a turn anew and leave the place.
    bool again = false;
    for (int side = 0; side < 2 && o.wrote == skeleton; side++)
        for (int i = 0; i < o.written[side]; i++) {
            float *local = (float *)slot_at(buffer, o.items[side][i].slot);
            if (memcmp(local, o.items[side][i].ours, 16) == 0) memcpy(local, o.items[side][i].games, 16), again = true;
            if (o.items[side][i].moved && memcmp(local + 4, o.items[side][i].ours + 4, 12) == 0) memcpy(local + 4, o.items[side][i].games + 4, 12), again = true;
        }
    if (again) update(skeleton);
    static report r; // the posing threads take turns at one skeleton
    memset(&r, 0, sizeof r);
    r.when = now_ns();
    bool wrote = false;
    for (int side = 0; side < 2; side++) {
        o.written[side] = 0;
        limb_wish wish = {.weight = w->weight[side], .longest = LONGEST};
        for (int i = 0; i < LIMB_BONES; i++) {
            read_own(buffer, n, w->slot[side][i], wish.bone[i].turn, wish.bone[i].at);
            if (w->hangs[side][i] >= 0) read_own(buffer, n, w->hangs[side][i], wish.bone[i].hangs, NULL);
            else memcpy(wish.bone[i].hangs, (const float[4]){0, 0, 0, 1}, 16);
        }
        const limb_bone *hand = &wish.bone[HAND];
        memcpy(r.games[side], hand->at, sizeof r.games[side]);
        const bool holds = w->holds[side];
        if (side == (int)w->gun_hand && w->points && holds) grip_of(w, hand->turn);
        if (!(w->weight[side] > 0)) continue;
        memcpy(wish.elbow, w->elbow[side], sizeof wish.elbow);
        // How the hand is turned: as it lies on the gun, where that is known; else by its knuckles.
        float along[3], across[3], palm[3] = {0}, from[4], to[4], by[4], back[4];
        const bool known = palm_of(w, buffer, side, hand->at, along, across);
        r.turned[side] = 1;
        if (side == (int)w->gun_hand && holds && o.gripped && turn_of_two(w->barrel[side], w->thumb[side], to)) {
            turn_times(to, o.grip, wish.turn);
        } else if (known && turn_of_two(along, across, from) && turn_of_two(w->barrel[side], w->thumb[side], to)) {
            turn_back(from, back);
            turn_times(to, back, by);
            turn_times(by, hand->turn, wish.turn);
        } else {
            memcpy(wish.turn, hand->turn, sizeof wish.turn);
            r.turned[side] = 0;
        }
        if (known) cross(side == RIGHT ? across : along, side == RIGHT ? along : across, palm), unit(palm);
        if (known) pose_fingers(w, buffer, side, hand, along, palm, &r);
        // The fist's middle goes to the controller, so the wrist goes behind it.
        turn_back(hand->turn, back);
        turn_times(wish.turn, back, by);
        if (!known) minus(hand->at, wish.bone[FORE].at, along), unit(along);
        turn_vector(by, along, along), turn_vector(by, palm, palm);
        for (int i = 0; i < 3; i++) wish.to[i] = w->fist[side][i] - TO_FIST * along[i] - 1 * OUT_OF_PALM * palm[i];
        wrote |= o.written[side] > 0;
        float turns[LIMB_BONES][4], shift[LIMB_BONES][3];
        if (!limb_solve(&wish, turns, shift, &r.reach[side])) continue;
        for (int i = 0; i < LIMB_BONES; i++) write_bone(side, buffer, w->slot[side][i], turns[i], shift[i]);
        r.asked[side] = w->weight[side] >= 1;
        memcpy(r.wrist[side], wish.to, sizeof wish.to);
        wrote = true;
    }
    memcpy(r.seen, w->seen, sizeof r.seen);
    o.wrote = wrote ? skeleton : 0;
    if (wrote) update(skeleton);
    put(&o.report, &r, sizeof r);
}

static void guarded(uintptr_t w) { pose((const order *)w); }

__attribute__((ms_abi)) void pvvr_posed(uintptr_t skeleton) {
    if (!atomic_load_explicit(&o.open, memory_order_acquire) || (skeleton != atomic_load_explicit(&o.skeleton, memory_order_relaxed))) return;
    order w;
    if (!get(&o.order, &w, sizeof w) || now_ns() - w.when > FRESH_NS) return;
    if (w.skeleton != skeleton) return;
    uint32_t signal = 0;
    uintptr_t where = 0;
    if (host->memory_ext.run_guarded(host->memory_ext.ctx, guarded, (uintptr_t)&w, &signal, &where)) return;
    atomic_store(&o.open, false);
    atomic_fetch_add(&o.faults, 1);
    say(PENGVIN_LOG_ERROR, "own hands: a fault (%u, at %llx); the hands stay the game's from here on", signal, (unsigned long long)where);
}

// ---- The camera threads

void own_hands_camera(const float written[], const float look[], const float picture[4]) {
    if (!atomic_load_explicit(&o.open, memory_order_relaxed)) return;
    drawn d = {.when = now_ns()};
    for (int a = 0; a < 3; a++) memcpy(d.r[a], written + 4 * a, 12), memcpy(d.look[a], look + 4 * a, 12);
    memcpy(d.at, written + 12, 12);
    memcpy(d.picture, picture, 16);
    put(&o.camera, &d, sizeof d);
}

unsigned own_hands_shown(float seen[2][HAND_NUMBERS]) {
    report r;
    if (!atomic_load_explicit(&o.open, memory_order_relaxed) || !get(&o.report, &r, sizeof r) || now_ns() - r.when > FRESH_NS) return 0;
    memcpy(seen, r.seen, sizeof r.seen);
    return r.asked[LEFT] | r.asked[RIGHT] << 1;
}

// ---- Any thread

bool own_hands_shape(int side, hand_shape *shape) {
    report r;
    if (!get(&o.report, &r, sizeof r) || now_ns() - r.when > FRESH_NS || !r.asked[side] || !r.shape[side].fingers) return false;
    *shape = r.shape[side];
    return true;
}

// ---- The script thread

static bool safe(uintptr_t at, void *into, size_t bytes) { return at >= 0x10000 && host->memory.read(at, into, bytes); }
static uintptr_t pointer(uintptr_t at) {
    uintptr_t v = 0;
    return safe(at, &v, sizeof v) && v >= 0x10000 ? v : 0;
}
static bool in_image(uintptr_t at) { return at >= host->title_base && at < host->title_base + IMAGE_SIZE; }

static uint32_t name_of(const char *s) { // as the game hashes names
    uint32_t h = 0;
    for (; *s; s++) h += (uint8_t)*s, h += h << 10, h ^= h >> 6;
    h += h << 3, h ^= h >> 11, h += h << 15;
    return h;
}

static int bone_named(uintptr_t skeleton, const char *name, int count) {
    int32_t index = -1;
    uint64_t found = 0;
    uint32_t signal = 0;
    const uint64_t args[] = {skeleton, name_of(name), (uintptr_t)&index};
    if (!host->memory.call_win64(host->title_base + BONE_INDEX, args, 3, &found, &signal) || !(found & 0xFF)) return -1;
    return index >= 0 && index < count ? index : -1;
}

// Where a bone is in the world. The game may count from a sector of 32 metres, or not.
static bool world_place(uintptr_t skeleton, int bone, float at[3]) {
    _Alignas(16) float place[4] = {NAN, NAN, NAN, NAN};
    uint64_t rax = 0;
    uint32_t signal = 0;
    const uint64_t args[] = {skeleton, (uintptr_t)place, (uint64_t)bone};
    if (!host->memory.call_win64(host->title_base + WORLD_PLACE, args, 3, &rax, &signal)) return false;
    memcpy(at, place, 12);
    return isfinite(at[0] + at[1] + at[2]);
}
// From one place to another, whichever sectors they are counted from; they are no 16 metres apart. Two bones may be in two sectors.
static void nearby(const float from[3], const float to[3], float out[3]) {
    minus(to, from, out);
    for (int i = 0; i < 2; i++) out[i] -= 32 * roundf(out[i] / 32); // not remainderf: see reload.c
}

static struct { uintptr_t at, buffer; int32_t n, count; uint32_t n0; } body; // the skeleton as last read

static int slot_of(int bone) {
    int16_t slot = -1;
    if (bone < 0 || bone >= body.count || !safe(slot_at(body.buffer, 2 * body.n + 1) + (uintptr_t)bone * 2, &slot, 2)) return -1;
    return slot >= 0 && slot < body.n ? slot : -1;
}
static int hangs_on(int bone) {
    int16_t on = -1;
    const bool first = (uint32_t)bone < body.n0;
    const uintptr_t table = first ? pointer(pointer(body.at + 0x18) + 0x40) : pointer(body.at + 0x198);
    if (!table || !safe(table + (uintptr_t)(first ? bone : bone - (int)body.n0) * 2, &on, 2)) return -1;
    return on >= 0 && on < body.count ? on : -1;
}
static bool own_place(int bone, float at[3]) {
    const int slot = slot_of(bone);
    return slot >= 0 && safe(slot_at(body.buffer, body.n + 1 + slot) + 16, at, 12) && isfinite(at[0] + at[1] + at[2]);
}

static bool open_skeleton(uintptr_t skeleton) {
    uint8_t head[0x1E0];
    if (!safe(skeleton, head, sizeof head)) return false;
    uint32_t parts;
    memcpy(&body.buffer, head, 8), memcpy(&parts, head + 0x14, 4);
    memcpy(&body.n0, head + 0x1D0, 4), memcpy(&body.count, head + 0x1D4, 4), memcpy(&body.n, head + 0x1D8, 4);
    body.at = skeleton;
    uint64_t last;
    return (body.buffer >= 0x10000 && body.buffer % 16 == 0 && parts >= 1 && parts <= 48 && body.n >= 1 && body.n <= 2048 && body.count >= 1 &&
            body.count <= 4096 && body.n0 <= (uint32_t)body.count && safe(slot_at(body.buffer, 2 * body.n + 1) + (uintptr_t)body.count * 2 - 8, &last, 8));
}

// The knuckles of index and little finger, and the joints of all of them. By name: finger 0 is the thumb. The first bone of a finger may
// be the one within the palm, so its joints are counted from the first that is a palm away. Where the names are none, the knuckles are
// found by where they are, and the fingers stay the game's.
static bool hangs_below(int bone, int over) { // over is what it hangs on, or what that hangs on, and so on
    for (int up = 0; up < 4 && bone >= 0; up++) if ((bone = hangs_on(bone)) == over) return true;
    return false;
}
static bool find_knuckles(int side, int hand, int found[2]) {
    float wrist[3], away[FINGERS] = {0};
    order *w = &o.is;
    memset(w->joint[side], -1, sizeof w->joint[side]), memset(w->under[side], -1, sizeof w->under[side]);
    found[0] = found[1] = -1;
    if (!own_place(hand, wrist)) return false;
    int joints = 0;
    for (int f = 0; f < FINGERS; f++) {
        int bone[4], count = 0;
        float far[4];
        for (int j = 0; j < 4; j++) {
            char name[48];
            float at[3];
            snprintf(name, sizeof name, "skel_%c_finger%d%d", side == LEFT ? 'l' : 'r', f, j);
            bone[count] = bone_named(body.at, name, body.count);
            if (bone[count] < 0 || !own_place(bone[count], at)) break;
            minus(at, wrist, at);
            far[count++] = sqrtf(dot(at, at));
        }
        int first = 0;
        while (f != THUMB && first < count && far[first] < KNUCKLE_FROM) first++;
        if (first == count) continue;
        away[f] = far[first];
        if (f == INDEX) found[0] = bone[first];
        if (f == LITTLE) found[1] = bone[first];
        for (int j = 0; j < FINGER_JOINTS && first + j < count; j++) {
            const int is = bone[first + j], on = hangs_on(is);
            if (on < 0 || slot_of(on) < 0 || !hangs_below(is, j ? bone[first + j - 1] : hand)) break;
            w->joint[side][f][j] = (int16_t)slot_of(is), w->under[side][f][j] = (int16_t)slot_of(on);
            joints++;
        }
    }
    float place[2][3], apart[3];
    if (found[0] >= 0 && found[1] >= 0 && own_place(found[0], place[0]) && own_place(found[1], place[1])) {
        minus(place[0], place[1], apart);
        const float wide = sqrtf(dot(apart, apart));
        say(PENGVIN_LOG_INFO, "own hands: the %s hand's knuckles are %.1f %.1f %.1f %.1f cm from the wrist, %.1f cm from the first to the last; %d finger joints",
            side == LEFT ? "left" : "right", 100 * (double)away[1], 100 * (double)away[2], 100 * (double)away[3], 100 * (double)away[4], 100 * (double)wide, joints);
        if (wide > 0.02f && wide < 0.15f && away[INDEX] < 0.2f && away[LITTLE] < 0.2f) return true;
    }
    memset(w->joint[side], -1, sizeof w->joint[side]);
    // What hangs on the hand: the two furthest from each other of those a palm away. The thumb is nearer, on the index's side.
    int many = 0, thumb = -1;
    struct { int bone; float at[3]; } far[16];
    float thumb_at[3], nearest = 0;
    for (int bone = 0; bone < body.count && many < 16; bone++) {
        float at[3], off[3];
        if (hangs_on(bone) != hand || !own_place(bone, at)) continue;
        minus(at, wrist, off);
        const float away = sqrtf(dot(off, off));
        if (away > 0.065f && away < 0.13f) far[many].bone = bone, memcpy(far[many++].at, at, sizeof at);
        else if (away > 0.015f && away > nearest && away <= 0.065f) nearest = away, thumb = bone, memcpy(thumb_at, at, sizeof at);
    }
    float widest = 0.04f, between[3];
    found[0] = found[1] = -1;
    for (int a = 0; a < many && thumb >= 0; a++)
        for (int b = 0; b < many; b++) {
            float to_a[3], to_b[3];
            minus(far[a].at, far[b].at, between), minus(far[a].at, thumb_at, to_a), minus(far[b].at, thumb_at, to_b);
            const float wide = sqrtf(dot(between, between));
            if (wide > widest && wide < 0.12f && dot(to_a, to_a) < dot(to_b, to_b)) widest = wide, found[0] = far[a].bone, found[1] = far[b].bone;
        }
    if (found[0] < 0) { // for whoever reads the log: what there is
        char line[200] = "";
        for (int bone = 0, told = 0; bone < body.count && told < 14; bone++) {
            float at[3];
            if (hangs_on(bone) != hand || !own_place(bone, at)) continue;
            minus(at, wrist, at);
            const size_t end = strlen(line);
            snprintf(line + end, sizeof line - end, " %d at %.1f", bone, 100 * (double)sqrtf(dot(at, at))), told++;
        }
        say(PENGVIN_LOG_WARN, "own hands: no knuckles on bone %d; on it are, in cm:%s", hand, line);
    }
    return found[0] >= 0;
}

// Everything about the skeleton that stays as it is. False: the player has none that is understood.
static bool bind(uintptr_t player) {
    const uintptr_t getter = pointer(pointer(player) + SKELETON_OF);
    uint64_t skeleton = 0;
    uint32_t signal = 0;
    const uint64_t args[] = {player};
    const char *why = NULL;
    if (!in_image(pointer(player)) || !in_image(getter) || !host->memory.call_win64(getter, args, 1, &skeleton, &signal)) why = "the player's body has none";
    else if (!open_skeleton(skeleton)) why = "it is not as it was described";
    order *w = &o.is;
    static const char *const ARM[] = {"upperarm", "forearm", "hand"};
    static bool knuckles[2];
    for (int side = 0; side < 2 && !why; side++)
        for (int i = 0; i < LIMB_BONES && !why; i++) {
            char name[32];
            snprintf(name, sizeof name, "skel_%c_%s", side == LEFT ? 'l' : 'r', ARM[i]);
            const int bone = bone_named(skeleton, name, body.count), on = bone < 0 ? -1 : hangs_on(bone);
            o.bones[side][i] = (uint16_t)bone;
            w->slot[side][i] = (int16_t)slot_of(bone), w->hangs[side][i] = (int16_t)(on < 0 ? -1 : slot_of(on));
            if (w->slot[side][i] < 0 || (on >= 0 && w->hangs[side][i] < 0)) why = "it has no such arms";
        }
    if (!why) {
        const int hips = bone_named(skeleton, "skel_pelvis", body.count);
        if (hips < 0) why = "it has no hips";
        o.root[0] = o.bones[LEFT][UPPER], o.root[1] = o.bones[RIGHT][UPPER], o.root[2] = (uint16_t)hips;
        // Where they are does not change, so they are looked for once in a skeleton; or some more times, when it is not all there yet.
        __typeof__(o.fingers_of) *last = &o.fingers_of;
        const bool same = last->skeleton == skeleton && last->buffer == body.buffer && last->count == body.count;
        if (!same) *last = (__typeof__(o.fingers_of)){skeleton, body.buffer, body.count, 0};
        for (int side = 0; side < 2 && (!same || (last->tries < 4 && !(knuckles[LEFT] && knuckles[RIGHT]))); side++) {
            int found[2];
            last->tries += side;
            knuckles[side] = find_knuckles(side, o.bones[side][HAND], found);
            for (int k = 0; k < 2; k++) w->knuckle[side][k] = (int16_t)(knuckles[side] ? slot_of(found[k]) : -1);
        }
    }
    if (why) {
        if (!o.told_refused) say(PENGVIN_LOG_WARN, "own hands: the character's skeleton is not used: %s", why);
        o.told_refused = true;
        return false;
    }
    if (!o.told_bones || skeleton != w->skeleton)
        say(PENGVIN_LOG_INFO, "own hands: a skeleton of %d bones; the arms are %d %d %d and %d %d %d; knuckles %s", body.count, o.bones[LEFT][UPPER], o.bones[LEFT][FORE],
            o.bones[LEFT][HAND], o.bones[RIGHT][UPPER], o.bones[RIGHT][FORE], o.bones[RIGHT][HAND], knuckles[LEFT] && knuckles[RIGHT] ? "found" : "not found, so the hands turn less");
    o.told_bones = true, o.told_refused = false;
    w->skeleton = skeleton, w->n = body.n, w->count = body.count;
    atomic_store_explicit(&o.skeleton, skeleton, memory_order_relaxed);
    return true;
}

// How the character stands in the world: own space to world, by three of its bones in both and a hand to check it.
static bool standing(float turn[4], float own_from[3], float world_from[3]) {
    float own[4][3], world[4][3], a[3], b[3], in_own[4], in_world[4], back[4];
    const int bone[4] = {o.root[0], o.root[1], o.root[2], o.bones[RIGHT][HAND]};
    for (int i = 0; i < 4; i++) if (!own_place(bone[i], own[i]) || !world_place(body.at, bone[i], world[i])) return false;
    minus(own[1], own[0], a), minus(own[2], own[0], b);
    if (!turn_of_two(a, b, in_own)) return false;
    nearby(world[0], world[1], a), nearby(world[0], world[2], b);
    if (!turn_of_two(a, b, in_world)) return false;
    turn_back(in_own, back);
    turn_times(in_world, back, turn);
    minus(own[3], own[0], a), nearby(world[0], world[3], b);
    turn_vector(turn, a, a);
    minus(a, b, a);
    memcpy(own_from, own[0], 12), memcpy(world_from, world[0], 12);
    return dot(a, a) < 0.05f * 0.05f;
}

// A direction in the room, or a place in it from the head, as this frame's camera has it in the world.
static void room_to_world(const drawn *d, const float from_picture[4], const float room[3], float world[3]) {
    float p[3];
    view_rotate(from_picture, room, p);
    for (int k = 0; k < 3; k++) world[k] = d->r[0][k] * p[0] + d->r[2][k] * p[1] - d->r[1][k] * p[2];
}

bool own_hands_in_world(const float from_head[3], float world[3]) {
    drawn d;
    float from_picture[4];
    if (!atomic_load_explicit(&o.open, memory_order_relaxed) || !get(&o.camera, &d, sizeof d) || now_ns() - d.when > FRESH_NS) return false;
    turn_back(d.picture, from_picture);
    room_to_world(&d, from_picture, from_head, world);
    for (int k = 0; k < 3; k++) world[k] += d.at[k];
    return isfinite(world[0] + world[1] + world[2]);
}

static void to_own(const float back[4], const float world[3], float out[3]) { turn_vector(back, world, out); }

// Where the hands are to be. False: this frame nobody can say.
static bool place_hands(order *w, const reload_view *v) {
    drawn d;
    if (!get(&o.camera, &d, sizeof d) || now_ns() - d.when > FRESH_NS) return false;
    float stands[4], back[4], own_from[3], world_from[3], away[3], eye[3];
    if (!standing(stands, own_from, world_from)) return false;
    turn_back(stands, back);
    nearby(world_from, d.at, away);
    const float far = sqrtf(dot(away, away));
    if (!(far < 2)) { // the camera is not this character's
        if (!o.told_far) say(PENGVIN_LOG_WARN, "own hands: the camera is %.1f m from the character's shoulder: the hands stay the game's", (double)far);
        o.told_far = true;
        return false;
    }
    o.told_far = false;
    to_own(back, away, eye);
    for (int i = 0; i < 3; i++) eye[i] += own_from[i];

    float shoulders[3], up[3], ahead[3], from_picture[4];
    float left[3], right[3];
    if (!own_place(o.root[0], left) || !own_place(o.root[1], right)) return false;
    minus(right, left, shoulders), unit(shoulders);
    to_own(back, (const float[3]){0, 0, 1}, up);
    cross(up, shoulders, ahead), unit(ahead);
    turn_back(d.picture, from_picture);
    for (int side = 0; side < 2; side++) {
        const reload_hand *hand = &v->hand[side];
        const float way[4] = {hand->way.x, hand->way.y, hand->way.z, hand->way.w};
        float in_room[3][3] = {{hand->at.x - v->head.x, hand->at.y - v->head.y, hand->at.z - v->head.z}}, out[3][3];
        view_rotate(way, (const float[3]){0, -1, 0}, in_room[1]); // the barrel, as aim.c has it
        view_rotate(way, (const float[3]){0, 0, -1}, in_room[2]); // out of the fist at the thumb
        for (int i = 0; i < 3; i++) { // room, picture, world, character
            float world[3];
            room_to_world(&d, from_picture, in_room[i], world);
            to_own(back, world, out[i]);
        }
        if (hand->held) memcpy(w->seen[side], in_room[0], 12), memcpy(w->seen[side] + 3, way, 16);
        const float outward = side == LEFT ? -0.45f : 0.45f;
        for (int i = 0; i < 3; i++) {
            w->fist[side][i] = eye[i] + out[0][i];
            w->barrel[side][i] = out[1][i], w->thumb[side][i] = out[2][i];
            w->elbow[side][i] = outward * shoulders[i] - 0.8f * up[i] - 0.3f * ahead[i];
        }
        if (!isfinite(dot(w->fist[side], w->fist[side]))) return false;
    }
    for (int side = 0; side < 2; side++) {
        const reload_hand *hand = &v->hand[side];
        const float grip = fminf(fmaxf(hand->squeeze, 0), 1), pull = fminf(fmaxf(hand->trigger, 0), 1), rest = RELAXED + (1 - RELAXED) * grip;
        w->holds[side] = weapon_in_hand(side);
        w->closed[side][THUMB] = w->closed[side][2] = rest;
        w->closed[side][INDEX] = RELAXED + (1 - RELAXED) * pull; // its own finger: a fist is grip and trigger
        w->around[side] = weapon_carries(side);
    }
    float points[3], over[3];
    to_own(back, d.look[1], points), to_own(back, d.look[2], over);
    w->gun_hand = weapon_left_handed() ? LEFT : RIGHT;
    w->points = aim_there() && w->holds[w->gun_hand] && turn_of_two(points, over, w->look);
    return true;
}

// For the log: what goes with the game's own wrist and not with the arm that is moved, as a watch would that hangs on something else.
// It is a bone that is near where the game has the wrist, wherever that goes, and does not hang below the arm.
#define BEHIND_EVERY 0.25 // seconds
#define BEHIND_NEAR 0.10f // metres
#define BEHIND_SEEN 8     // times in a row
#define MOST_BONES 4096
static void left_behind(double dt) {
    static struct { double wait; bool told[2]; int looks[2]; float least[2][3], most[2][3]; uint8_t seen[2][MOST_BONES]; uintptr_t skeleton; } b;
    static float own[2048][12];
    static int16_t slots[MOST_BONES];
    if ((b.wait += dt) < BEHIND_EVERY || (b.told[LEFT] && b.told[RIGHT])) return;
    b.wait = 0;
    report r;
    if (!get(&o.report, &r, sizeof r) || now_ns() - r.when >= FRESH_NS) return;
    if (b.skeleton != body.at) memset(&b, 0, sizeof b), b.skeleton = body.at;
    bool have = false;
    for (int side = 0; side < 2; side++) {
        float off[3];
        if (b.told[side] || !r.asked[side]) continue;
        minus(r.games[side], r.wrist[side], off);
        if (dot(off, off) < 0.15f * 0.15f) continue; // too near to tell the two apart
        if (!have && (body.n > 2048 || body.count > MOST_BONES || !safe(slot_at(body.buffer, body.n + 1), own, (size_t)body.n * 48) ||
                      !safe(slot_at(body.buffer, 2 * body.n + 1), slots, (size_t)body.count * 2))) return;
        have = true;
        float moved = 0;
        for (int i = 0; i < 3; i++) {
            const float is = r.games[side][i];
            b.least[side][i] = b.looks[side] ? fminf(b.least[side][i], is) : is, b.most[side][i] = b.looks[side] ? fmaxf(b.most[side][i], is) : is;
            moved = fmaxf(moved, b.most[side][i] - b.least[side][i]);
        }
        b.looks[side]++;
        char line[200] = "";
        for (int bone = 0; bone < body.count; bone++) {
            const int slot = slots[bone];
            bool near = slot >= 0 && slot < body.n;
            if (near) minus(&own[slot][4], r.games[side], off), near = dot(off, off) < BEHIND_NEAR * BEHIND_NEAR;
            b.seen[side][bone] = near ? (uint8_t)(b.seen[side][bone] < 200 ? b.seen[side][bone] + 1 : 200) : 0;
            const size_t end = strlen(line);
            if (b.seen[side][bone] >= BEHIND_SEEN && !hangs_below(bone, o.bones[side][UPPER]) && end < sizeof line - 40)
                snprintf(line + end, sizeof line - end, " %d on %d at %.0f cm;", bone, hangs_on(bone), 100 * (double)sqrtf(dot(off, off)));
        }
        const bool sure = moved >= 0.10f && b.looks[side] >= BEHIND_SEEN;
        if (!(sure && *line) && b.looks[side] < 240) continue;
        b.told[side] = true;
        say(PENGVIN_LOG_INFO, "own hands: left behind at the game's own %s wrist:%s", side == LEFT ? "left" : "right", sure && *line ? line : " no bone");
    }
}

// Whether the hands came where they were put, for the log: the game may move them again after it has posed them.
static void measure(double dt) {
    report r;
    if (get(&o.report, &r, sizeof r) && now_ns() - r.when < FRESH_NS)
        for (int side = 0; side < 2; side++) {
            float is[3], off[3];
            if (!r.asked[side] || !own_place(o.bones[side][HAND], is)) continue;
            minus(is, r.wrist[side], off);
            const double away = sqrt((double)dot(off, off)), wanted = fmaxf(r.reach[side], 0);
            o.sums.off += away, o.sums.wanted += wanted, o.sums.times++;
            if (away > 0.05 && wanted < 0.97 * LONGEST) o.sums.astray++;
            if (!r.turned[side]) o.sums.blind++;
        }
    left_behind(dt);
    if ((o.since_told += dt) < TOLD_EVERY) return;
    o.since_told = 0;
    const unsigned poses = atomic_exchange(&o.poses, 0);
    if (!o.sums.times) {
        if (!poses) say(PENGVIN_LOG_WARN, "own hands: the game has not posed the character's skeleton in the last %.0f s", TOLD_EVERY);
        return;
    }
    say(PENGVIN_LOG_INFO, "own hands: %.1f cm from the controllers on average, %.0f of 100 times moved away again by the game, reaching for %.2f of the arm; posed %u times; the way the gun lies in the hand is %s%s",
        100 * o.sums.off / o.sums.times, 100.0 * o.sums.astray / o.sums.times, o.sums.wanted / o.sums.times, poses, o.gripped ? "known" : "not known yet",
        o.sums.blind ? "; the hands are not turned" : "");
    memset(&o.sums, 0, sizeof o.sums);
}

static bool hold_pose(void) {
    static const struct { uint32_t at; uint64_t sum; } PLACES[] = { // of the first 12 bytes of each
        {POSE, 0x045AA609D2BDB0DEu}, {UPDATE, 0x45FC472F7487B774u}, {WORLD_PLACE, 0xA28A82D30DE0AD1Fu}, {BONE_INDEX, 0x045AA609D2BDB0DEu}};
    if (host->title_timestamp != TITLE_TIMESTAMP || host->size < offsetof(pengvin_host_api_t, detours) + sizeof host->detours || !host->detours.install ||
        !host->memory_ext.run_guarded || !host->memory.call_win64) {
        say(PENGVIN_LOG_WARN, "own hands: not with this version of the game or of PengVIn");
        return false;
    }
    for (size_t i = 0; i < sizeof PLACES / sizeof *PLACES; i++) {
        if (code_is(PLACES[i].at, 12, PLACES[i].sum, NULL)) continue;
        say(PENGVIN_LOG_WARN, "own hands: the game's code at %x is not as expected, or another mod has it: the hands stay the game's", PLACES[i].at);
        return false;
    }
    const pengvin_detour_desc_t d = {.size = sizeof d, .target = host->title_base + POSE, .detour = (uintptr_t)pvvr_on_pose, .out_original = &pvvr_pose};
    uint64_t handle = 0;
    const uint32_t said = host->detours.install(host->detours.ctx, &d, &handle);
    if (said != PENGVIN_HOOK_OK) say(PENGVIN_LOG_WARN, "own hands: the game's function cannot be held (%u): the hands stay the game's", said);
    else say(PENGVIN_LOG_INFO, "own hands: ready");
    return said == PENGVIN_HOOK_OK;
}

void own_hands_tick(double dt, bool player_ready) {
    const uint32_t which = o.which ? host->config.get_choice(host->config.ctx, o.which) : GAMES_OWN;
    const bool on = which > GAMES_OWN && which < CHOICES && !atomic_load(&o.faults);
    controllers_own(on);
    const int64_t now = now_ns();
    const float passed = dt > 0 && dt < 0.1 ? (float)dt : 0.1f;
    reload_view v = {0};
    if (on) controllers_see(&v);
    const bool held = v.head_known && (v.hand[LEFT].held || v.hand[RIGHT].held); // without them the game is asked nothing, nor held
    if (held && !o.tried) o.tried = true, o.holds = hold_pose();
    if (!o.holds) return;
    if (!player_ready || !held) o.may = false;
    else if (now - o.asked >= ASK_NS) {
        o.may = game_in_first_person() && game_on_foot() && !game_has_player();
        o.asked = now;
    }
    const int gun = weapon_left_handed() ? LEFT : RIGHT;
    bool wanted = false;
    for (int side = 0; side < 2; side++) {
        const reload_hand *hand = &v.hand[side];
        const bool follows = on && o.may && (which == BOTH_HANDS || side != gun) && v.head_known && hand->held && sound(hand->at, hand->way);
        o.weight[side] = follows ? fminf(o.weight[side] + passed / COME, 1) : fmaxf(o.weight[side] - passed / COME, 0);
        wanted |= follows;
    }
    if (o.weight[LEFT] > 0 || o.weight[RIGHT] > 0) o.idle_since = 0;
    else if (!o.idle_since) o.idle_since = now;
    if (!wanted && o.idle_since && now - o.idle_since > 500000000) { // the game's pose has had time to come back
        atomic_store(&o.open, false);
        return;
    }
    atomic_store(&o.open, !atomic_load(&o.faults));
    // Who is played, and whether the skeleton is still the same one.
    const uintptr_t player = pointer(host->title_base + PLAYER);
    uintptr_t buffer = 0;
    const bool same = player && player == o.body && body.at && safe(body.at, &buffer, 8) && buffer == body.buffer;
    if (!same || now - o.bound >= BIND_NS) {
        o.bound = now, o.body = 0;
        if (!player || !bind(player)) {
            o.weight[LEFT] = o.weight[RIGHT] = 0;
            atomic_store_explicit(&o.skeleton, 0, memory_order_relaxed);
            return;
        }
        o.body = player;
    }
    measure(dt > 0 ? dt : 0);
    order *w = &o.is;
    for (int side = 0; side < 2; side++) if (!v.hand[side].held) v.hand[side].at = (vec){0}; // its last order stays
    const order before = *w;
    if (!place_hands(w, &v)) {
        *w = before;
        w->points = 0;
        if (now - w->when > FRESH_NS) o.weight[LEFT] = o.weight[RIGHT] = 0;
        return; // the last order holds for as long as it is fresh
    }
    for (int side = 0; side < 2; side++) {
        const reload_hand *hand = &v.hand[side];
        if (!hand->held || !sound(hand->at, hand->way)) { // on its way back to the game's pose, from where it was
            memcpy(w->fist[side], before.fist[side], sizeof w->fist[side]);
            memcpy(w->barrel[side], before.barrel[side], sizeof w->barrel[side]);
            memcpy(w->thumb[side], before.thumb[side], sizeof w->thumb[side]);
        }
        w->weight[side] = o.weight[side] * o.weight[side] * (3 - 2 * o.weight[side]);
        o.fingers[side] = fminf(fmaxf(o.fingers[side] + (w->holds[side] ? -passed : passed) / CLOSES, 0), 1);
        w->fingers[side] = o.fingers[side];
    }
    w->when = now;
    put(&o.order, w, sizeof *w);
}

void own_hands_start(void) {
    const pengvin_config_api_t *c = &host->config;
    const pengvin_utf8_t which[CHOICES] = {text("As the game has them"), text("The free hand follows yours"), text("Both follow yours")};
    o.which = c->register_choice(c->ctx, text("own_hands"), text("Your character's hands"),
                                 text("With VR controllers in first person: the character's own hands and arms go where yours are, and the gun with them."), which, CHOICES,
                                 BOTH_HANDS, NULL, 0);
}
