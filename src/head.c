// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Head look and the field of view lever: when they apply, how they come
// and go, the head's pose on its way to the game's camera threads, and what those write down for the screen on its way back.
//
// Both are off at first. Off, nothing here changes a camera or a screen.

#define _GNU_SOURCE
#include "aim.h"
#include "head.h"
#include "module.h"
#include "view.h"

#include <camkit/ck_math.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// Both are for the one build of the game camera.c checks for.
#define PAUSED 0x7446278u      // a byte: 0 in play, 1 the pause menu or the phone, 2 between them or loading
#define PICTURE_SIZE 0xA9438CCu // two 32-bit numbers

#define PLAYER_PED_ID 0x6471F11FF69D8A77u
// What the game is asked at every tick. Each answers yes or no.
enum { FIRST_PERSON, GAMEPLAY_CAMERA, AIMING, CUTSCENE, LOADING, FADED, SWITCHING, PHONE, GATES, AIM_CAMERA = GATES, EYE_AIM_CAMERA, TARGETING, PED_AIMING, FOCUSING, ASKED };
enum { NOBODY, PLAYER, PED };
static const struct {
    uint64_t function;
    const char *name;
    int about;
} ASK[ASKED] = {
    [FIRST_PERSON] = {0x6BA55EF6A2A154F5u, "first person", NOBODY},
    [GAMEPLAY_CAMERA] = {0xB7CB1BED799F158Eu, "gameplay camera", NOBODY},
    [AIMING] = {0xB41E31626C906982u, "aiming", PLAYER},
    [CUTSCENE] = {0x5729033625EDA6F2u, "cutscene", NOBODY},
    [LOADING] = {0x6F9A64F38E2B40A7u, "loading", NOBODY},
    [FADED] = {0x20D007B80AB8D37Fu, "faded out", NOBODY},
    [SWITCHING] = {0xAD6886E212DF34E0u, "switching", NOBODY},
    [PHONE] = {0x7030AF245D52AA90u, "phone", PED},
    // Only for the log, until a run in the game has shown which of these tell aiming, and locking on to somebody.
    [AIM_CAMERA] = {0x46F61F889670BA90u, "aim camera", NOBODY},
    [EYE_AIM_CAMERA] = {0xB4913DED09CECB3Au, "first person aim camera", NOBODY},
    [TARGETING] = {0xF06CA07CB9FA3991u, "targeting", PLAYER},
    [PED_AIMING] = {0x4A3021953243129Du, "ped aiming", PED},
    [FOCUSING] = {0xF8F71B7DE5AE4019u, "focusing", PLAYER},
};

#define UNKNOWN -1000 // frames
#define POSE_NS (500000000) // an older pose is not the head's any more; a hitch is shorter
#define SILENCE_NS 250000000  // the game's ticks or its camera have stopped for this long: a menu
#define LEAN 0.3f             // metres
#define WIDEST_TAN 1.7320508f // of half of 120 degrees, from top to bottom
#define WIDEST_SCREEN 4.0f    // the same of 152 degrees, across
#define LEAST_ACROSS 0.36397f // the same of 40: a small screen far away is not a telescope

enum { GAME, SCREEN, DEGREES, LEVERS };
// CUT: the game has changed to a view that is not the player's at once, and the head lets go of it at once.
enum { LOOK = 1, STICK = 2, LEANS = 4, LEVER = 8, OPEN = 16, AIMS = 32, CUT = 64, AROUND = 128 };
#define WIDEST_OWN 1.4281480f // the tangent of half of 110 degrees, as far as the lever goes by number
#define ZOOMED 0.6f           // of the game's own view: a narrower one is a scope's, and is for a screen
#define ZOOMED_BLIND 0.2679492f // the same when the game's own is not known: half of 30 degrees

typedef struct {
    int64_t at;
    float turn[4], offset[3]; // against the anchor; offset: metres to the right, forward and up
    head_anchor anchor;
    head_place head;
    uint32_t placed; // offset is known
} pose;

// One frame of the game: where its picture belongs in the room.
typedef struct {
    unsigned number, placing;
    head_place eye;    // seen from here, straight ahead
    float grown, lens; // how far the screen is from its own width to the drawn one; the tangent of half the angle drawn
    uint32_t placed;   // 0: the screen is where it is without head look
    uint32_t around;   // the picture belongs all around the viewer
    float drawn;       // the tangent of half the angle drawn, without the screen's easing
    float mark[2];     // where the crosshair belongs in its picture (aim.h)
    uint32_t marked;
    uint32_t hands;    // which hands of the character are the player's in it, and where those were
    float hand[2][HAND_NUMBERS];
} record;

// What one thread writes for another that never waits: a reader tries a few times and then keeps what it had.
#define WORDS 40
typedef struct {
    atomic_uint version; // odd while it is being written
    _Atomic uint32_t words[WORDS];
} board;
_Static_assert(sizeof(pose) <= WORDS * 4 && sizeof(record) <= WORDS * 4, "a board is too small");

#define RING 64 // frames of the game; a picture is some ten old at most

// Everything that eases: the camera's turn and the screen's, and the numbers.
enum { CAMERA, ROOM, TURNS };
enum { LEANING = 0, AT = 3, PART = 6, GROWN, LENS, NUMBERS }; // LENS: its logarithm, so that no sum of it is below nothing
typedef struct {
    float turn[TURNS][4], number[NUMBERS];
} stand;
enum { HOME, WITH_HEAD, STANDS }; // the screen: as without head look, before the eyes, or where the player last looked

// The pictures while the camera probe is at work.
#define SEEN 64
#define ACROSS 16
#define DOWN 9
#define SOONEST 1 // a picture asked for so many frames before the step, or
#define LATEST 10 // after it, may be the first that shows it
#define STRONG 4  // of 255, on average
#define AGREE 3   // steps

static struct {
    pengvin_config_id_t look, stick, lean, lever, degrees, age, around;
    pengvin_config_id_t fitting; // read by the headset's thread too, and only once `fit_there` says so
    atomic_bool fit_there;

    // From the script thread to the others.
    atomic_uint state;
    _Atomic int64_t ticked_at;
    _Atomic float ratio, resting; // the lever's, and the tangent of half the game's resting field of view, 0 unknown
    _Atomic float tan_drawn;      // of half the angle drawn last
    atomic_int set_age, measured_age; // of a picture, in frames of the game; measured: UNKNOWN until the probe has told
    atomic_bool probing;

    // From the headset's thread.
    _Atomic float headset; // half its width, as a tangent; 0 unknown
    _Atomic float fit;     // glasses: of half the angle the picture is shown at, top to bottom; 0 for a headset
    board pose;
    _Atomic uint64_t picture; // width << 32 | height
    _Atomic int64_t pictured_at;

    // From the camera threads.
    board ring[RING];
    // Frames: the last one written down, the last one before the camera stood still, the first with the probe's last step.
    atomic_uint newest, stood, step;
    _Atomic int64_t drawn_at, stepped_at, period; // period: between two frames, over the last few

    struct { // the camera threads' own, one at a time
        pose newest, before;
        glide level, ratio;
        int64_t at;
        unsigned number, placing;
        int mode;
        bool leans, placed, away; // away: the screen is not where it is without head look
        bool around;
        head_place still;
        stand now, rest; // rest: what was left of the way when it began
        float done, left, drawn; // drawn: LENS of the last frame
        unsigned hands;          // as in the record
        float hand[2][HAND_NUMBERS];
    } camera;
    record shown; // the headset's thread's own
    struct { // the script thread's own
        unsigned yes, known, said_yes, said_known;
        int paused, said_paused; // -1: cannot be read
        bool ready, said_ready, warned;
        float steady, rest; // degrees
        double held, since_word, since_all;
        double aim_left; // seconds that the last yes to aiming still holds
        unsigned step; // the probe's last one that was looked at
        int age, agreed;
    } script;

    pthread_mutex_t lock; // between PengVIn's grab threads and the script thread
    struct {
        unsigned asked;
        float apart; // from the picture before, of 255
        int64_t at;
    } seen[SEEN];
    unsigned seen_count;
    uint8_t last[DOWN][ACROSS][3];
} g = {.ratio = 1, .camera.ratio = {1, 1, 1, 1}, .camera.level = {1, 1, 1, 1}, .lock = PTHREAD_MUTEX_INITIALIZER,
       .camera.newest = {.turn = {0, 0, 0, 1}, .anchor.place.turn = {0, 0, 0, 1}, .head.turn = {0, 0, 0, 1}},
       .camera.now.turn = {{0, 0, 0, 1}, {0, 0, 0, 1}}, .camera.rest.turn = {{0, 0, 0, 1}, {0, 0, 0, 1}},
       .measured_age = UNKNOWN};

static void put(board *b, const void *from, size_t bytes) {
    uint32_t words[WORDS] = {0};
    memcpy(words, from, bytes);
    atomic_fetch_add_explicit(&b->version, 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (size_t i = 0; i < (bytes + 3) / 4; i++) atomic_store_explicit(&b->words[i], words[i], memory_order_relaxed);
    atomic_fetch_add_explicit(&b->version, 1, memory_order_release);
}

static bool get(board *b, void *into, size_t bytes) {
    for (int attempt = 0; attempt < 8; attempt++) {
        const unsigned before = atomic_load_explicit(&b->version, memory_order_acquire);
        if (before == 0) return false;
        uint32_t words[WORDS];
        for (size_t i = 0; i < (bytes + 3) / 4; i++) words[i] = atomic_load_explicit(&b->words[i], memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if ((before % 2 || atomic_load_explicit(&b->version, memory_order_relaxed) != before)) continue;
        memcpy(into, words, bytes);
        return true;
    }
    return false;
}

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static int64_t passed(int64_t *at, int64_t now) {
    const int64_t since = *at ? now - *at : 0;
    *at = now;
    return since > 0 ? since : 0;
}

// The moment for head look, as far as the game goes. The headset's part is whether there is a pose.
static bool turning(unsigned state, int64_t now) {
    return (state & (LOOK | OPEN | AIMS)) == (LOOK | OPEN) && now - atomic_load(&g.ticked_at) < SILENCE_NS;
}

// The game's thread: 1 while the game says the character aims, 0 while it says not, below 0 while it does not say.
int head_ped_aims(void) { return !(g.script.known >> PED_AIMING & 1) ? -1 : (int)(g.script.yes >> PED_AIMING & 1); }

// ---- The headset's thread

bool head_wanted(void) { return atomic_load(&g.state) & LOOK; }
bool head_around_wanted(void) { return atomic_load(&g.state) & AROUND; }
int head_fit_wanted(void) { return !atomic_load(&g.fit_there) ? -1 : host->config.get_bool(host->config.ctx, g.fitting); }
void head_headset(float across) { atomic_store(&g.headset, across > 0 && across < 100 ? across : 0); }

void head_fit(float tangent) { atomic_store(&g.fit, tangent > 0 && tangent < 100 ? tangent : 0); }

// A menu that stops the game, or one over it, is not to be worn: the moment is asked again, not only the picture's.
float head_around(void) {
    if (atomic_load(&g.fit) > 0) return 0; // on glasses it is the fitted screen that goes with the head
    const int64_t now = now_ns();
    const bool here = (atomic_load(&g.state) & (LOOK | AROUND | OPEN | CUT)) == (LOOK | AROUND | OPEN) &&
                      now - atomic_load(&g.ticked_at) < SILENCE_NS && now - atomic_load(&g.drawn_at) < SILENCE_NS;
    return g.shown.placed && g.shown.around && here ? g.shown.drawn : 0;
}

bool head_pose(const head_anchor *anchor, const head_place *head, bool at_known) {
    const head_place *from = &anchor->place;
    pose p = {.at = now_ns(), .anchor = *anchor, .head = *head};
    ck_quat_relative(from->turn, head->turn, p.turn);
    const float length = sqrtf(p.turn[0] * p.turn[0] + p.turn[1] * p.turn[1] + p.turn[2] * p.turn[2] + p.turn[3] * p.turn[3]);
    if (!(length > 0.9f && length < 1.1f)) return false; // nor when it is not a number
    for (int i = 0; i < 4; i++) p.turn[i] /= length, p.head.turn[i] /= length;
    if (at_known) {
        const float back[4] = {-from->turn[0], -from->turn[1], -from->turn[2], from->turn[3]};
        const float room[3] = {head->at[0] - from->at[0], head->at[1] - from->at[1], head->at[2] - from->at[2]};
        float v[3];
        view_rotate(back, room, v);
        const float far = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (isfinite(far)) {
            const float held = far > LEAN ? LEAN / far : 1;
            p.placed = 1;
            p.offset[0] = v[0] * held, p.offset[1] = -v[2] * held, p.offset[2] = v[1] * held;
        }
    }
    put(&g.pose, &p, sizeof p);
    return true;
}

void head_picture(uint32_t width, uint32_t height) {
    atomic_store(&g.picture, (uint64_t)width << 32 | height);
    atomic_store(&g.pictured_at, now_ns());
}

static int picture_age(void) {
    const int measured = atomic_load(&g.measured_age);
    return measured != UNKNOWN ? measured : atomic_load(&g.set_age);
}

// The newest frame, for a picture asked for now. Where the game's camera stops, as a menu may have it, the frames that were
// under way still come, one after the other, and then the last one stays: so this goes on for as many frames as would have
// come by now, up to that one. Once the camera moves again, no picture is older than that one.
unsigned head_frame(void) {
    const unsigned newest = atomic_load(&g.newest);
    const int64_t period = atomic_load(&g.period), late = now_ns() - atomic_load(&g.drawn_at) - period / 2;
    const int age = picture_age();
    if (period > 0 && late >= period) return newest + (unsigned)(late / period < age ? (int)(late / period) : age);
    const unsigned least = atomic_load(&g.stood) + (unsigned)age;
    return (int)(least - newest) > 0 ? least : newest;
}

// Where a level screen before these eyes is seen from: turned and tilted as they are, not rolled. Near straight up or down
// the roll stays bit by bit, because there nothing tells it from a turn.
static head_place upright(const head_place *head) {
    const ck_euler e = ck_quat_to_euler_yxz(head->turn[0], head->turn[1], head->turn[2], head->turn[3]);
    const float kept = fmaxf(0, fabsf(e.pitch) / (CK_PI_F / 6) - 2), half = e.roll * (kept - 1) / 2;
    head_place p = *head;
    ck_quat_mul(head->turn, (const float[4]){0, 0, sinf(half), cosf(half)}, p.turn);
    return p;
}

// The newest frame that is not after n.
static bool find(unsigned n, record *r) {
    const unsigned newest = atomic_load(&g.newest);
    if ((int)(n - newest) > 0) n = newest;
    for (unsigned back = 0; back < RING && (int)(n - back) > 0; back++)
        if (get(&g.ring[(n - back) % RING], r, sizeof *r) && r->number == n - back) return true;
    return false;
}

float head_tan(void) {
    const float t = atomic_load(&g.tan_drawn);
    return t > 0 ? t : 0.5f;
}

float head_shape(void) {
    const uint64_t size = atomic_load(&g.picture);
    const uint32_t width = (uint32_t)(size >> 32), height = (uint32_t)size;
    return width && height ? (float)width / (float)height : 16.0f / 9;
}

bool head_mark(unsigned asked, float mark[2]) {
    record r;
    if (!find(asked - (unsigned)picture_age(), &r) || !r.marked) return false;
    mark[0] = r.mark[0], mark[1] = r.mark[1];
    return true;
}

bool head_screen(unsigned asked, const head_anchor *anchor, const head_place *head, float away, float shape, head_place *eye,
                 float *wide) {
    record r;
    // Without one, such as when pictures no longer come, it stays where it is.
    if (find(asked - (unsigned)picture_age(), &r)) g.shown = r;
    r = g.shown;
    if (!r.placed || ((int)(r.placing - anchor->began) < 0)) return false;
    // Placed anew while no frame comes, in a menu or with head look switched off there: none will say where, so it is where it was placed.
    if ((int)(r.placing - anchor->number) < 0 && now_ns() - atomic_load(&g.drawn_at) > SILENCE_NS) return false;
    *eye = (int)(r.placing - anchor->moved) < 0 ? upright(head) : r.eye;
    // One that was drawn to be all around is, when it is on the screen after all, as wide as the screen always is.
    if (!r.around) *wide += (2 * away * fminf(shape * r.lens, WIDEST_SCREEN) - *wide) * r.grown;
    return true;
}

// ---- The camera threads

static void put_place(stand *s, const head_place *p) {
    memcpy(s->turn[ROOM], p->turn, sizeof p->turn);
    memcpy(s->number + AT, p->at, sizeof p->at);
}

// What there is between here and there; and there, but for so much of that.
static void between(const stand *here, const stand *there, stand *rest) {
    for (int t = 0; t < TURNS; t++) {
        float *q = rest->turn[t];
        ck_quat_relative(there->turn[t], here->turn[t], q);
        const float length = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (int i = 0; i < 4; i++) q[i] /= length;
    }
    for (int i = 0; i < NUMBERS; i++) rest->number[i] = here->number[i] - there->number[i];
}
static void short_of(const stand *there, const stand *rest, float left, stand *here) {
    for (int t = 0; t < TURNS; t++) {
        float some[4];
        view_part(rest->turn[t], left, some);
        ck_quat_mul(there->turn[t], some, here->turn[t]);
    }
    for (int i = 0; i < NUMBERS; i++) here->number[i] = there->number[i] + rest->number[i] * left;
}

// One ease moves the camera and the screen. Whenever where they go changes, it begins anew from where they are; what is left
// of the way shrinks while the goal itself, the head, goes on moving. So nothing jumps, however often that happens.
void head_now(head_view *v) {
    __typeof__(g.camera) *c = &g.camera;
    const int64_t now = now_ns(), period = atomic_load(&g.period);
    int64_t since = passed(&c->at, now);
    const bool stopped = since > SILENCE_NS;
    // After a pause the first frame is where the last one was: nobody can tell which of the two a picture asked for in the
    // pause shows.
    if (stopped) since = 0;
    const unsigned state = atomic_load(&g.state);
    pose newest;
    if (get(&g.pose, &newest, sizeof newest) && newest.at != c->newest.at) c->before = c->newest, c->newest = newest;
    const pose *p = &c->newest;
    const bool fresh = p->at && (now - p->at < POSE_NS);
    const bool leans = state & LEANS && p->placed, cut = state & CUT;

    if ((int)(c->placing - p->anchor.began) < 0) { // another session
        put_place(&c->now, &p->anchor.place);
        c->now.number[GROWN] = 0;
        c->mode = HOME;
        c->away = false;
    } else if (stopped && c->placing != p->anchor.number) { // head_screen had it there meanwhile
        put_place(&c->now, &p->anchor.place);
        c->now.number[GROWN] = 0;
    } else if ((int)(c->placing - p->anchor.moved) < 0) {
        const head_place here = upright(&p->head);
        put_place(&c->now, &here);
    }
    const bool placed_anew = c->placing != p->anchor.number;
    const int mode = fresh && turning(state, now) ? WITH_HEAD : c->mode == HOME || !(state & LOOK) ? HOME : STANDS;
    if (mode == STANDS && c->mode == WITH_HEAD) c->still = upright(&p->head);
    else if (placed_anew) c->still = p->anchor.place;

    stand to = {.turn = {{0, 0, 0, 1}}, .number = {[LENS] = c->now.number[LENS]}};
    if (mode == WITH_HEAD) {
        memcpy(to.turn[CAMERA], p->turn, sizeof p->turn);
        if (leans) memcpy(to.number + LEANING, p->offset, sizeof p->offset);
        to.number[PART] = 1;
        to.number[GROWN] = atomic_load(&g.fit) > 0 ? 0 : 1; // glasses show no more than the screen has
        to.number[LENS] = c->drawn; // of the frame before; head_drew puts this one's in
        if (c->now.number[GROWN] <= 0) c->now.number[LENS] = c->drawn;
    }
    put_place(&to, mode == WITH_HEAD ? &p->head : mode == STANDS ? &c->still : &p->anchor.place);
    if (mode != c->mode || placed_anew || leans != c->leans || (bool)p->placed != c->placed ||
        stopped) {
        between(&c->now, &to, &c->rest);
        c->done = 0;
    }
    c->mode = mode, c->placing = p->anchor.number, c->leans = leans, c->placed = p->placed;
    if (cut && mode != WITH_HEAD) { // the camera is at once the game's; the screen goes on
        memcpy(c->rest.turn[CAMERA], to.turn[CAMERA], sizeof to.turn[CAMERA]);
        memset(c->rest.number + LEANING, 0, 3 * sizeof *c->rest.number);
        c->rest.number[PART] = 0;
    }
    c->left = 1 - view_ease(&c->done, since);
    short_of(&to, &c->rest, c->left, &c->now);
    c->away = mode != HOME || (c->away && c->done < 1);
    // All around while aiming too, when the head has no say in the camera: the picture stays where the player looked.
    c->around = (state & (LOOK | AROUND | OPEN | CUT)) == (LOOK | AROUND | OPEN) && mode != HOME && now - atomic_load(&g.ticked_at) < SILENCE_NS ;
    if (stopped) atomic_store(&g.stood, c->number);
    else if (since > 0) atomic_store(&g.period, period ? period + (since - period) / 8 : since);
    c->number++;

    view_glide(&c->level, !(state & STICK), since);
    const bool lever = state & LEVER && ((state & OPEN && now - atomic_load(&g.ticked_at) < SILENCE_NS));
    if (cut) c->ratio = (glide){1, 1, 1, 1};
    else view_glide(&c->ratio, lever ? atomic_load(&g.ratio) : 1, since);
    *v = (head_view){.part = c->now.number[PART], .level = c->level.value, .ratio = c->ratio.value};
    memcpy(v->turn, c->now.turn[CAMERA], sizeof v->turn);
    memcpy(v->lean, c->now.number + LEANING, sizeof v->lean);
}

void head_fitted(head_view *v, float fov) {
    const float fit = atomic_load(&g.fit);
    if (!(fit > 0) || !(v->part > 0)) return;
    const float further = tanf((v->ratio != 1 ? view_widen(fov, v->ratio) : fov) * CK_PI_F / 360) / fit, degree = CK_PI_F / 180;
    if (!(further > 0 && further < 100)) return;
    // Its roll is left whole. Short of straight up and of all the way round: beyond, a small move of the head would turn the view over.
    const ck_euler e = ck_quat_to_euler_yxz(v->turn[0], v->turn[1], v->turn[2], v->turn[3]);
    const float yaw = fmaxf(-175 * degree, fminf(175 * degree, e.yaw * further)) / 2;
    const float pitch = fmaxf(-80 * degree, fminf(80 * degree, e.pitch * further)) / 2;
    float both[4];
    ck_quat_mul((const float[4]){0, sinf(yaw), 0, cosf(yaw)}, (const float[4]){sinf(pitch), 0, 0, cosf(pitch)}, both);
    ck_quat_mul(both, (const float[4]){0, 0, sinf(e.roll / 2), cosf(e.roll / 2)}, v->turn);
}

void head_apply(const head_view *v, float camera[], float *fov) {
    if (v->part > 0) {
        float base[12];
        if (v->level > 0) view_level(camera, v->level * v->part);
        memcpy(base, camera, sizeof base);
        view_turn(camera, v->turn);
        for (int i = 0; i < 3; i++) camera[12 + i] += v->lean[0] * base[i] + v->lean[1] * base[4 + i] + v->lean[2] * base[8 + i];
    }
    if (v->ratio != 1) *fov = view_widen(*fov, v->ratio);
}

void head_drew(float fov, const float *mark) {
    __typeof__(g.camera) *c = &g.camera;
    c->drawn = logf(tanf(fov * CK_PI_F / 360));
    if (c->mode == WITH_HEAD) c->now.number[LENS] = c->drawn + c->rest.number[LENS] * c->left;
    const float drawn = expf(c->drawn), resting = atomic_load(&g.resting);
    const bool zoomed = drawn < (resting > 0 ? ZOOMED * resting * c->ratio.value : ZOOMED_BLIND);
    record r = {.number = c->number, .placing = c->placing, .placed = c->away,
                .around = c->around && !zoomed, .drawn = drawn,
                .grown = c->around && zoomed ? 0 : c->now.number[GROWN], .lens = expf(c->now.number[LENS])};
    if (mark) r.mark[0] = mark[0], r.mark[1] = mark[1], r.marked = 1;
    r.hands = c->hands;
    memcpy(r.hand, c->hand, sizeof r.hand);
    atomic_store(&g.tan_drawn, drawn);
    memcpy(r.eye.turn, c->now.turn[ROOM], sizeof r.eye.turn);
    memcpy(r.eye.at, c->now.number + AT, sizeof r.eye.at);
    put(&g.ring[r.number % RING], &r, sizeof r);
    atomic_store(&g.newest, r.number);
    atomic_store(&g.drawn_at, now_ns());
}

void head_hands(unsigned which, const float hands[2][HAND_NUMBERS]) {
    g.camera.hands = which;
    if (which) memcpy(g.camera.hand, hands, sizeof g.camera.hand);
}

bool head_picture_of(unsigned asked, game_picture *p) {
    record r;
    if (!find(asked - (unsigned)picture_age(), &r) || !r.placed || !r.around || !(r.drawn > 0)) return false;
    memcpy(p->eye, r.eye.at, sizeof r.eye.at), memcpy(p->eye + 3, r.eye.turn, sizeof r.eye.turn);
    memcpy(p->hand, r.hand, sizeof r.hand);
    p->tangent = r.drawn, p->which = r.hands;
    return true;
}

void head_room(float turn[4]) { memcpy(turn, g.camera.now.turn[ROOM], sizeof g.camera.now.turn[ROOM]); }

void head_stepped(void) {
    atomic_store(&g.stepped_at, now_ns());
    atomic_store(&g.step, g.camera.number);
}

// ---- How old the pictures are

void head_probe(bool on) { atomic_store(&g.probing, on); }

void head_saw(unsigned asked, const uint8_t *rgba, uint32_t width, uint32_t height) {
    if (!atomic_load(&g.probing)) return;
    int apart = 0;
    pthread_mutex_lock(&g.lock);
    for (uint32_t y = 0; y < DOWN; y++)
        for (uint32_t x = 0; x < ACROSS; x++)
            for (int k = 0; k < 3; k++) {
                const size_t row = (size_t)(2 * y + 1) * height / (2 * DOWN), column = (size_t)(2 * x + 1) * width / (2 * ACROSS);
                const uint8_t is = rgba[(row * width + column) * 4 + (size_t)k];
                apart += abs(is - g.last[y][x][k]);
                g.last[y][x][k] = is;
            }
    __typeof__(g.seen[0]) *s = &g.seen[g.seen_count++ % SEEN];
    s->asked = asked, s->apart = (float)apart / (ACROSS * DOWN * 3), s->at = now_ns();
    pthread_mutex_unlock(&g.lock);
}

// A step changes the camera at a known frame, so the picture that jumps shows that frame. It counts only when it jumped far
// more than the pictures before it and around it do, and when no frame is missing before it.
void head_measure(void) {
    const unsigned step = atomic_load(&g.step);
    const int64_t at = atomic_load(&g.stepped_at), now = now_ns();
    if (step == g.script.step || now - at < 400000000 || (int)(head_frame() - step) < LATEST) return;
    g.script.step = step;
    float jump = 0, before = 0, around = 0;
    int age = 0, ms = 0, calm = 0;
    bool whole = false;
    pthread_mutex_lock(&g.lock);
    const unsigned first = g.seen_count > SEEN ? g.seen_count - SEEN + 1 : 1; // the very first is compared with nothing
    for (unsigned i = first; i < g.seen_count; i++) {
        const int since = (int)(g.seen[i % SEEN].asked - step);
        const float apart = g.seen[i % SEEN].apart;
        if (since > LATEST) break;
        if (since < -SOONEST) {
            if (since >= -SOONEST - 10) before = fmaxf(before, apart), calm++;
        } else if (apart > jump) {
            around = fmaxf(around, jump);
            jump = apart, age = since, ms = (int)((g.seen[i % SEEN].at - at) / 1000000);
            whole = g.seen[i % SEEN].asked - g.seen[(i - 1) % SEEN].asked == 1;
        } else {
            around = fmaxf(around, apart);
        }
    }
    pthread_mutex_unlock(&g.lock);
    const bool clear = (calm >= 4 && whole && jump >= STRONG && jump >= 3 * fmaxf(before, around));
    say(PENGVIN_LOG_INFO,
        "head look: the probe's step came %d frames after it was asked for, %d ms late; the picture jumped by %.1f, before it by %.1f "
        "at most, around it by %.1f: %s", age, ms, (double)jump, (double)before, (double)around, clear ? "clear" : "not clear, not used");
    if (!clear ) return;
    g.script.agreed = age == g.script.age ? g.script.agreed + 1 : 1;
    g.script.age = age;
    if (g.script.agreed < AGREE || atomic_exchange(&g.measured_age, age) == age) return;
    say(PENGVIN_LOG_INFO, "head look: from now on a picture is taken to be %d frames old", age);
}

// ---- The script thread

static bool ask(uint64_t function, int about, const uint64_t ped[2], bool *yes) {
    const uint64_t player[2] = {0, 0}; // the first player
    uint64_t answer = 0;
    if (!host->natives.invoke(function, about == PED ? ped : player, about == NOBODY ? 0 : about == PLAYER ? 1 : 2, &answer, 1))
        return false;
    *yes = answer & 0xFF;
    return true;
}

// Fills in what the game says; false when any gate cannot be read.
static bool ask_all(bool ready) {
    g.script.yes = g.script.known = 0;
    g.script.paused = -1;
    g.script.ready = ready;
    if (!ready) return true;
    uint64_t ped[2] = {0};
    const bool have_ped = host->natives.invoke(PLAYER_PED_ID, NULL, 0, ped, 2);
    for (int i = 0; i < ASKED; i++) {
        bool yes = false;
        if ((ASK[i].about == PED && !have_ped) || !ask(ASK[i].function, ASK[i].about, ped, &yes)) continue;
        g.script.known |= 1u << i;
        g.script.yes |= (unsigned)yes << i;
    }
    uint8_t byte;
    if (host->memory.read(host->title_base + PAUSED, &byte, 1)) g.script.paused = byte;
    const unsigned gates = (1u << GATES) - 1;
    return (g.script.known & gates) == gates && g.script.paused >= 0;
}

// The game's own answer to "is the player aiming" goes back and forth while aim is held, so two more are
// taken with it, and what any of them said last holds for a moment. The view must never follow one that flickers.
#define AIM_SIGNS (1u << AIMING | 1u << AIM_CAMERA | 1u << PED_AIMING)
#define AIM_HELD (0.15) // seconds, and so much later the head comes back when the player lets go
static bool aiming_now(double dt) {
    if (g.script.yes & AIM_SIGNS) g.script.aim_left = AIM_HELD;
    else g.script.aim_left = fmax(g.script.aim_left - dt, 0);
    return g.script.yes & AIM_SIGNS || g.script.aim_left > 0;
}

static bool open_now(bool all_known) {
    const unsigned yes = g.script.yes;
    const unsigned shut = 1u << CUTSCENE | 1u << LOADING | 1u << FADED | 1u << SWITCHING | 1u << PHONE;
    // While aiming the game may draw with a camera of its own for it.
    return g.script.ready && all_known && g.script.paused == 0 && yes >> FIRST_PERSON & 1 && !(yes & shut) &&
           yes & (1u << GAMEPLAY_CAMERA | AIM_SIGNS);
}

// The game shows something else than the player's own view, and says so. No answer is not that: one may be missing for a tick.
static bool cut_now(void) {
    const unsigned yes = g.script.yes, no = g.script.known & ~yes;
    return yes & (1u << CUTSCENE | 1u << LOADING | 1u << FADED | 1u << SWITCHING) || no >> FIRST_PERSON & 1 ||
           (no >> GAMEPLAY_CAMERA & 1 && no >> AIMING & 1 && !(yes & AIM_SIGNS));
}

// The field of view the game comes back to: one that stands still while the player does not aim. A wider one is believed
// soon, a narrower only after a minute: it could be a zoom, and when that ends the lever would widen far too much.
static void learn(double dt, float fov, bool calm) {
    if (!calm || !(fov > 1 && fov < 150) || fabsf(fov - g.script.steady) > 0.01f) {
        g.script.steady = fov;
        g.script.held = 0;
        return;
    }
    g.script.held += dt;
    if (fabsf(fov - g.script.rest) <= 0.01f || g.script.held < (fov > g.script.rest ? 0.5 : 60)) return;
    g.script.rest = fov;
    atomic_store(&g.resting, tanf(fov * CK_PI_F / 360));
    say(PENGVIN_LOG_INFO, "head look: the game's resting field of view is %.2f", (double)fov);
}

// Width over height of the picture: the one in the headset, or the size the game itself draws for.
static float shape_now(bool worn) {
    const uint64_t picture = atomic_load(&g.picture);
    uint32_t size[2] = {(uint32_t)(picture >> 32), (uint32_t)picture};
    if (!worn && !host->memory.read(host->title_base + PICTURE_SIZE, (uint8_t *)size, sizeof size)) return 0;
    const float shape = size[1] ? (float)size[0] / (float)size[1] : 0;
    return !(shape >= 0.5f && shape <= 8) ? 0 : shape;
}

static float ratio_now(uint32_t lever, float shape, bool worn, bool around) {
    const float resting = atomic_load(&g.resting), headset = atomic_load(&g.headset);
    if ((lever == GAME && !(around && headset > 0)) || lever >= LEVERS || resting <= 0 || shape <= 0) return 1;
    float across; // the tangent of half the angle wanted
    if (lever == GAME) { // all around: as wide as the headset sees, within what the lever does by number
        across = fminf(fmaxf(headset, LEAST_ACROSS), WIDEST_OWN);
    } else if (lever == SCREEN) {
        if (!worn) return 1; // nobody sees that screen
        float wide, away;
        screen_size(&wide, &away);
        across = fmaxf(wide / (2 * away), LEAST_ACROSS);
    } else {
        const float degrees = (float)host->config.get_float(host->config.ctx, g.degrees);
        across = tanf((degrees >= 40 && degrees <= 110 ? degrees : 90) * CK_PI_F / 360);
    }
    // No wider than the screen can show it.
    return fminf(fminf(across, WIDEST_SCREEN) / shape, WIDEST_TAN) / resting;
}

static void tell(double dt, bool open, float shape) {
    g.script.since_word += dt;
    g.script.since_all += dt;
    const bool changed = g.script.yes != g.script.said_yes || g.script.known != g.script.said_known ||
                         g.script.paused != g.script.said_paused || g.script.ready != g.script.said_ready;
    if (g.script.since_word < 0.25 || (!changed && g.script.since_all < 5)) return;
    char line[512];
    size_t n = 0;
    for (int i = 0; i < ASKED && n < sizeof line; i++)
        n += (size_t)snprintf(line + n, sizeof line - n, ", %s %s", ASK[i].name,
                              !(g.script.known >> i & 1) ? "?" : g.script.yes >> i & 1 ? "1" : "0");
    say(PENGVIN_LOG_INFO, "head look: %s; player %d, pause byte %d%s", open ? "open" : "closed", g.script.ready, g.script.paused, line);
    g.script.said_yes = g.script.yes, g.script.said_known = g.script.known;
    g.script.said_paused = g.script.paused, g.script.said_ready = g.script.ready;
    g.script.since_word = 0;
    if (g.script.since_all < 5) return;
    g.script.since_all = 0;
    pose p = {.turn = {0, 0, 0, 1}};
    const bool posed = get(&g.pose, &p, sizeof p);
    const ck_euler e = ck_quat_to_euler_yxz(p.turn[0], p.turn[1], p.turn[2], p.turn[3]);
    const double degree = 180 / 3.14159265358979;
    say(PENGVIN_LOG_INFO,
        "head look: head %s%.1f left, %.1f up, %.1f rolled left, at %.2f right %.2f forward %.2f up, %lld ms ago; resting view %.2f, "
        "ratio %.3f, picture %.3f wide for 1 high",
        posed ? "" : "not known: ", e.yaw * degree, e.pitch * degree, e.roll * degree, (double)p.offset[0], (double)p.offset[1],
        (double)p.offset[2], posed ? (long long)((now_ns() - p.at) / 1000000) : -1, (double)g.script.rest,
        (double)atomic_load(&g.ratio), (double)shape);
}

bool head_tick(double dt, bool player_ready, float game_fov) {
    const pengvin_config_api_t *c = &host->config;
    dt = dt > 0 ? fmin(dt, 0.1) : 0; // a long pause is not a view that stood still, nor is a time that is no number
    const uint32_t lever = c->get_choice(c->ctx, g.lever);
    unsigned state = c->get_bool(c->ctx, g.look) ? LOOK : 0;
    if (lever != GAME && lever < LEVERS) state |= LEVER;
    const bool around = state & LOOK && c->get_bool(c->ctx, g.around);
    if (around) state |= AROUND | LEVER;
    const bool on = state;
    if (c->get_bool(c->ctx, g.stick)) state |= STICK;
    if (c->get_bool(c->ctx, g.lean)) state |= LEANS;
    if (!on) {
        atomic_store(&g.state, state); // the head still leaves the camera the way it came
        return false;
    }
    const bool all_known = ask_all(player_ready), open = open_now(all_known), aiming = aiming_now(dt);
    if (!all_known && !g.script.warned) {
        g.script.warned = true;
        say(PENGVIN_LOG_WARN, "head look: the game does not answer everything asked, and while it does not nothing is changed");
    }
    if (open) state |= OPEN;
    if (cut_now()) state |= CUT;
    if (aiming && !aim_hand(player_ready)) state |= AIMS; // with the gun hand aiming, the head goes on turning
    learn(dt, game_fov, open && !aiming);
    const int64_t now = now_ns();
    const bool worn = now - atomic_load(&g.pictured_at) < 1000000000;
    const float shape = shape_now(worn);
    const double age = c->get_float(c->ctx, g.age);
    const int set = age >= -SOONEST && age <= LATEST ? (int)lround(age) : 0;
    if (atomic_exchange(&g.set_age, set) != set && atomic_load(&g.measured_age) != UNKNOWN) { // the player knows better
        atomic_store(&g.measured_age, UNKNOWN);
        g.script.agreed = 0;
        say(PENGVIN_LOG_INFO, "head look: from now on a picture is taken to be %d frames old, as set, and no more as measured", set);
    }
    atomic_store(&g.ratio, ratio_now(lever, shape, worn, around));
    atomic_store(&g.ticked_at, now);
    atomic_store(&g.state, state);
    tell(dt, open, shape);
    return true;
}

// The screen's own setting, kept here for its place in the list: the list is in the order of registering, and this one
// belongs right under the world's.
static void fit_setting(void) {
    const pengvin_config_api_t *c = &host->config;
    g.fitting = c->register_bool(c->ctx, text("glasses_fit"), text("Shrink the picture to fit AR glasses"),
                                 text("So that you see all of it, with its edges. Off: the picture is larger than the glasses show, and looking around "
                                      "with Head look feels quicker. VR headsets are not affected."), true, NULL, 0);
    atomic_store(&g.fit_there, true);
}

void head_start(void) {
    const pengvin_config_api_t *c = &host->config;
    const pengvin_utf8_t levers[LEVERS] = {
        [GAME] = text("The game's own"), [SCREEN] = text("Life-size on the screen"), [DEGREES] = text("My own number")};
    g.look = c->register_bool(c->ctx, text("head_look"), text("Head look"),
                              text("Turning your head turns the view, in first person. The stick turns the body."),
                              false, NULL, 0);
    g.around = c->register_bool(c->ctx, text("world_view"), text("World projection"),
                                text("With head look on. At life size around you instead of on a screen; a screen again in third "
                                     "person, pauses, cutscenes and scopes."), false, NULL, 0);
    fit_setting();
    g.stick = c->register_bool(c->ctx, text("stick_pitch"), text("The stick tilts the view"),
                               text("With head look on, the stick still looks up and down. This tilts the horizon."), false, NULL, 0);
    g.lean = c->register_bool(c->ctx, text("head_lean"), text("Leaning moves the view"),
                              text("With head look on, up to 0.3 m."), false, NULL, 0);
    g.lever = c->register_choice(c->ctx, text("fov"), text("Field of view"),
                                 text("In first person. Life-size matches the angle the screen covers in the headset. Not tried in "
                                      "the game yet."), levers, LEVERS, GAME, NULL, 0);
    g.degrees = c->register_float(c->ctx, text("fov_degrees"), text("My own field of view"), text("In degrees, across."), 90, 40, 110,
                                  1, NULL, 0);
    g.age = c->register_float(c->ctx, text("picture_age"), text("Age of the picture"),
                              text("For head look, in frames of the game. Change it when the world swims as you turn your head. The "
                                   "camera probe measures it, and what it finds is used instead."), 0, -SOONEST, LATEST, 1, NULL, 0);
}
