// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The arm test: does the game let a mod move the character's own hands? Ctrl+F6 steps through
// it: right hand, left hand, both, both on a slow circle, off. Every step first watches the hands for a second without
// asking, then asks, and measures by itself where they go. The log has the answer; nobody has to judge by eye.
//
// What the game's function for this takes is not known yet (arms.h). Until it is, the hotkey only says so.
//
// Everything here runs on the game's script thread, hotkey included. Until the hotkey is pressed the game is asked nothing.

#include "arms.h"

#include "head.h"
#include "module.h"

#include <math.h>
#include <stdio.h>

#define TITLE_TIMESTAMP 1794606036u // 1.0.2.1

// The calls and their shapes.
#define PLAYER_PED_ID 0x6471F11FF69D8A77u              // () person
#define IS_FULL_FIRST_PERSON 0x6BA55EF6A2A154F5u       // () yes or no
#define IS_CUTSCENE_PLAYING 0x5729033625EDA6F2u        // () yes or no
#define IS_PLAYER_AIMING 0xB41E31626C906982u           // (player) yes or no; as head.c asks it
#define IS_PED_ON_FOOT 0x4C80A64DFE011982u             // (person) yes or no
#define IS_PED_DEAD_OR_DYING 0x7736AFC7CCE82124u       // (person, yes) yes or no
#define GET_CURRENT_PED_WEAPON 0x465FE2ABC5781BB4u     // (person, where to write the weapon's name, 0, no)
#define GET_PED_BONE_INDEX 0x41A551CEC0BD72F7u         // (person, the bone's name) index
#define BONE_PLACE 0xCB97E35A7D305AF1u                 // GET_WORLD_POSITION_OF_ENTITY_BONE (person, index) place
#define UNARMED 0x5595784Fu
static const uint32_t PAUSED[] = {0x0ABBE2E0, 0x0ABBE2E1, 0x07446278}; // bytes in the game's image, not 0 in a menu

enum { OFF, RIGHT_HAND, LEFT_HAND, BOTH_HANDS, CIRCLE, LET_GO, STEPS };
static const char *const NAMES[STEPS] = {"off", "right hand to a spot", "left hand to a spot", "both hands to a spot",
                                         "both hands on a circle", "letting go"};
static const char *const ARM_NAME[ARMS] = {"left hand", "right hand"};

// Seconds.
#define REST 1.0   // watched before anything is asked; the second half counts: the last step's hand may still be going back
#define HOLD 3.0   // asked for a spot; the last second counts as where the hand ended
#define TAIL 1.0
#define ROUND 4.0  // once round the circle; the first round is for getting there, the second counts
#define LONGEST 60.0
#define BLIND 0.5  // without a camera
#define STOOD 1.0  // between two ticks: the game was paused
#define LOOK_AGAIN 1.0 // after the test was stopped: whether the game keeps a hand; tried for
#define LOOK_FOR 60.0

// Metres, in the camera's own right, forward and up; the left hand's are mirrored.
static const float SPOTS[2][3] = {{0.12f, 0.45f, -0.14f}, {0.22f, 0.42f, 0.08f}}; // the one further from the hand is taken
static const float CENTRE[3] = {0.17f, 0.45f, -0.03f};
#define RADIUS 0.08f
#define TURN 6.283185307179586
#define THERE 0.05f // the wrist is measured; the game may put the palm at the spot, up to
#define NEARBY 0.12f // this far off
#define FAR_OFF 3.0f // no hand is further from the camera

typedef enum { UNKNOWN, NOT_ASKED, UNMEASURED, STILL, ELSEWHERE, PART, NEAR_IT, REACHED } verdict;
static const char *const WORDS[] = {"nothing known", "was not asked", "could not be measured", "did not move",
                                    "moved, but not there", "came part of the way", "came near", "went there"};

enum { BONES = 3 }; // hand, forearm, upper arm
static const char *const BONE_NAMES[ARMS][BONES] = {{"skel_l_hand", "skel_l_forearm", "skel_l_upperarm"},
                                                    {"skel_r_hand", "skel_r_forearm", "skel_r_upperarm"}};

enum { NOW, AS_DRAWN, SOURCES }; // where the skeleton is, and where it was last drawn
typedef struct {
    float t, dt;
    float hand[SOURCES][ARMS][3]; // in the camera's axes
    bool seen[SOURCES][ARMS];
} sample;

static struct {
    int step;
    double t, dt, shown, blind; // since the step began, this tick, since the last line, without a camera
    double held;                // since the hotkey
    bool judged;
    float axes[3][3];
    double at[3];
    person who;
    int32_t bone[ARMS][BONES];
    int allowed; // arm IK: 1 yes, -1 the call failed, 0 not asked for
    uint32_t weapon;
    bool weapon_known, weapon_changed;

    float home[ARMS][3], spot[ARMS][3]; // before the first ask, and asked for
    float reach[ARMS], away[ARMS]; // the arm's length, and from its shoulder to the spot; 0 is unknown
    unsigned asked[ARMS];
    bool refused, went[ARMS]; // the call failed; the hand was at its spot when let go
    bool had[ARMS];           // asked for since the test began: where last, in the world and in the camera's axes
    float last_world[ARMS][3], last_local[ARMS][3];
    double again, waited;     // until the look after a stop, 0: none; and how long it has not been possible
    const char *unseen[SOURCES][ARMS]; // why a place could not be read
    float raw[SOURCES][ARMS][3];
    bool changed[SOURCES][ARMS];
    float before_axes[3][3], moved, turned;
    double before_at[3];

    size_t count;
    sample samples[4096];
    verdict results[2][STEPS][ARMS]; // with empty hands, with a weapon
} a;

static bool ask(uint64_t hash, const uint64_t *args, size_t count, uint64_t results[4]) {
    uint64_t none[4];
    memset(results ? results : none, 0, sizeof none);
    return host->natives.invoke(hash, args, count, results ? results : none, 4);
}

// 1 yes, 0 no, -1 no answer.
static int yes(uint64_t hash, const uint64_t *args, size_t count) {
    uint64_t r[4];
    return ask(hash, args, count, r) ? (r[0] & 0xFF) != 0 : -1;
}

static float length(const float from[3], const float to[3]) {
    return hypotf(hypotf(from[0] - to[0], from[1] - to[1]), from[2] - to[2]);
}

// The game's hash of a name.
static uint32_t name_hash(const char *name) {
    uint32_t h = 0;
    for (; *name; name++) h += (uint8_t)*name, h += h << 10, h ^= h >> 6;
    h += h << 3, h ^= h >> 11;
    return h + (h << 15);
}

static void to_world(const float local[3], float world[3]) {
    for (int i = 0; i < 3; i++)
        world[i] = (float)(a.at[i] + (local[0]) * a.axes[0][i] + local[1] * a.axes[1][i] +
                           local[2] * a.axes[2][i]);
}

static void to_camera(const float world[3], float local[3]) {
    for (int k = 0; k < 3; k++) {
        double sum = 0;
        for (int i = 0; i < 3; i++) sum += (world[i] - a.at[i]) * a.axes[k][i];
        local[k] = (float)sum;
    }
}

static bool asks(int arm) {
    return a.step == BOTH_HANDS || a.step == CIRCLE || a.step == (arm == RIGHT_ARM ? RIGHT_HAND : LEFT_HAND);
}

static double lasts(void) { return a.step == LET_GO ? REST : REST + (a.step == CIRCLE ? 2 * ROUND : HOLD); }

// Where the hand is wanted, in the camera's axes.
static void wanted(int arm, double t, float local[3]) {
    memcpy(local, a.spot[arm], 3 * sizeof *local);
    if (a.step != CIRCLE) return;
    const double angle = TURN * (t - REST) / ROUND;
    local[0] += RADIUS * (float)cos(angle);
    local[2] += RADIUS * (float)sin(angle);
}

// A bone's place in the camera's axes, or why there is none.
static const char *bone_place(int source, int32_t bone, float raw[3], float local[3]) {
    if (bone < 0) return "the bone was not found";
    uint64_t cells[16] = {a.who.cell[0], a.who.cell[1], (uint32_t)bone}, r[4];
    const size_t count = source == AS_DRAWN ? drawn_cells(cells, a.who, (uint32_t)bone) : 3;
    if (!ask(source == AS_DRAWN ? LAST_DRAWN_PLACE : BONE_PLACE, cells, count, r)) return "the call failed";
    memcpy(raw, r, 3 * sizeof *raw);
    if (!isfinite(raw[0]) || !isfinite(raw[1]) || !isfinite(raw[2])) return "the place was not a number";
    to_camera(raw, local);
    return length(local, (const float[3]){0, 0, 0}) > FAR_OFF ? "the place was nowhere near the player" : NULL;
}

static void begin(int step) {
    a.step = step;
    a.t = a.shown = a.blind = 0;
    a.judged = a.refused = a.weapon_changed = false;
    a.count = 0;
    a.moved = a.turned = 0;
    memset(a.asked, 0, sizeof a.asked);
    if (step != LET_GO) memset(a.went, 0, sizeof a.went);
    memset(a.unseen, 0, sizeof a.unseen);
    memset(a.changed, 0, sizeof a.changed);
}

static void cut_short(void) {
    if (a.step != OFF && a.step != LET_GO && !a.judged)
        say(PENGVIN_LOG_WARN, "arms: verdict: %s: cut short after %.1f s, nothing known", NAMES[a.step], a.t);
}

static void stop(const char *why) {
    cut_short();
    say(PENGVIN_LOG_INFO, "arms: stopped, the hands are not asked for any more: %s", why);
    char line[128];
    snprintf(line, sizeof line, "Arm test stopped: %s", why);
    toast(line, 3000);
    a.step = OFF;
    a.again = (a.had[0] || a.had[1]) ? LOOK_AGAIN : 0;
    a.held = a.waited = 0;
    a.count = 0; // whoever the player is then
}

static void on_hotkey(uintptr_t user, pengvin_action_id_t id) {
    (void)user, (void)id;
    if (!(ARM_SHAPES & TARGET_READ)) {
        say(PENGVIN_LOG_WARN, "arms: refused: what SET_IK_TARGET takes is not known yet: the arm test is not ready "
                              "in this version. Nothing was asked");
        toast("Arm test: not ready in this version.", 4000);
        return;
    }
    cut_short();
    const int next = a.step % (STEPS - 1) + 1; // letting go is followed by the first step again
    if (a.step == OFF) a.allowed = 0, a.again = 0, memset(a.had, 0, sizeof a.had);
    begin(next);
    a.held = 0;
    char line[96];
    snprintf(line, sizeof line, "Arm test: %s. Stand still.", NAMES[next]);
    toast(line, 3000);
    say(PENGVIN_LOG_INFO, "arms: %s%s", NAMES[next], next == LET_GO ? "" : ": watching for a second first");
}

// Why the hands must be let go now, or NULL.
static const char *refusal(bool player_ready) {
    if (a.held > LONGEST) return "a minute has passed";
    if (a.dt > STOOD) return "the game stood still";
    if (!player_ready) return "the player is not ready";
    for (size_t i = 0; i < sizeof PAUSED / sizeof *PAUSED; i++) {
        uint8_t set;
        if (!host->memory.read(host->title_base + PAUSED[i], &set, 1)) return "could not tell whether a menu is open";
        if (set) return "a menu is open";
    }
    uint64_t r[4];
    if (!ask(PLAYER_PED_ID, NULL, 0, r)) return "could not ask who the player is";
    if (!(r[0] | r[1])) return "there is no player";
    if (a.t > 0 && memcmp(&a.who, r, sizeof a.who) != 0 && a.count) return "the player is someone else now";
    memcpy(&a.who, r, sizeof a.who);
    const uint64_t who[3] = {r[0], r[1], 1};
    const int cutscene = yes(IS_CUTSCENE_PLAYING, NULL, 0), dead = yes(IS_PED_DEAD_OR_DYING, who, 3);
    const int on_foot = yes(IS_PED_ON_FOOT, who, 2), first = yes(IS_FULL_FIRST_PERSON, NULL, 0);
    if (cutscene) return cutscene < 0 ? "could not tell whether a cutscene plays" : "a cutscene plays";
    if (dead) return dead < 0 ? "could not tell whether the player lives" : "the player is dead or dying";
    if (on_foot < 1) return on_foot < 0 ? "could not tell whether the player is on foot" : "the player is not on foot";
    if (first < 1) return first < 0 ? "could not tell the view" : "not in first person";
    if (a.step == OFF) return NULL; // only looked at
    const uint64_t player = 0;
    const int aims = yes(IS_PLAYER_AIMING, &player, 1); // both hands go up by themselves
    if (aims) return aims < 0 ? "could not tell whether the player aims" : "the player aims";
    if (head_wanted()) return "head look is on, and moves what the hands are measured by";
    return NULL;
}

static void read_weapon(void) {
    _Alignas(16) uint64_t out[4] = {0};
    const uint64_t args[5] = {a.who.cell[0], a.who.cell[1], (uint64_t)(uintptr_t)out};
    ask(GET_CURRENT_PED_WEAPON, args, 5, NULL);
    const uint32_t weapon = (uint32_t)out[0];
    if (a.count && (weapon != a.weapon)) a.weapon_changed = true;
    a.weapon = weapon;
    a.weapon_known = weapon != 0;
}

static void measure(void) {
    if (a.count == sizeof a.samples / sizeof *a.samples) return;
    sample *s = &a.samples[a.count];
    *s = (sample){.t = (float)a.t, .dt = (float)a.dt};
    for (int source = 0; source < (ARM_SHAPES & DRAWN_READ ? SOURCES : 1); source++)
        for (int arm = 0; arm < ARMS; arm++) {
            float raw[3];
            const char *why = bone_place(source, a.bone[arm][0], raw, s->hand[source][arm]);
            s->seen[source][arm] = !why;
            if (why) {
                a.unseen[source][arm] = why;
                continue;
            }
            // A hand that lives never stays the same to the last bit.
            if (memcmp(raw, a.raw[source][arm], sizeof raw) != 0 && a.count) a.changed[source][arm] = true;
            memcpy(a.raw[source][arm], raw, sizeof raw);
        }
    a.count++;
}

// The mean place between two moments; how many of the samples had one, 0 to 1; how far any was from the mean.
static float mean(int source, int arm, double from, double to, float place[3], float *wander) {
    unsigned all = 0, seen = 0;
    double sum[3] = {0};
    for (size_t i = 0; i < a.count; i++) {
        const sample *s = &a.samples[i];
        if (s->t < from || s->t >= to) continue;
        all++;
        if (!s->seen[source][arm]) continue;
        seen++;
        for (int k = 0; k < 3; k++) sum[k] += s->hand[source][arm][k];
    }
    for (int k = 0; k < 3; k++) place[k] = seen ? (float)(sum[k] / seen) : 0;
    *wander = 0;
    for (size_t i = 0; i < a.count; i++) {
        const sample *s = &a.samples[i];
        if (s->t >= from && s->t < to && s->seen[source][arm]) *wander = fmaxf(*wander, length(s->hand[source][arm], place));
    }
    return all ? (float)seen / (float)all : 0;
}

// When the hand was as near its spot as it ended, for good.
static double settled(int source, int arm, float end) {
    double at = REST;
    for (size_t i = 0; i < a.count; i++) {
        const sample *s = &a.samples[i];
        if (s->t >= REST && s->seen[source][arm] && length(s->hand[source][arm], a.spot[arm]) > end + 0.02f) at = s->t + s->dt;
    }
    return at - REST;
}

// The part of the hand's movement that goes round with the circle: its size against the circle's, and how late it is.
static void around(int source, int arm, float *size, double *late, float *off, double *frame) {
    double re = 0, im = 0, sum = 0, mid[3] = {0};
    unsigned n = 0;
    for (size_t i = 0; i < a.count; i++) {
        const sample *s = &a.samples[i];
        if (s->t < REST + ROUND || !s->seen[source][arm]) continue;
        const float *h = s->hand[source][arm];
        const double angle = TURN * (s->t - REST) / ROUND, x = h[0] - a.spot[arm][0], z = h[2] - a.spot[arm][2];
        re += s->dt * (x * cos(angle) + z * sin(angle));
        im += s->dt * (z * cos(angle) - x * sin(angle));
        for (int k = 0; k < 3; k++) mid[k] += s->dt * (h[k] - a.spot[arm][k]);
        sum += s->dt;
        n++;
    }
    if (sum <= 0) sum = 1;
    *size = (float)(hypot(re, im) / sum) / RADIUS;
    *off = (float)(hypot(hypot(mid[0], mid[1]), mid[2]) / sum);
    *late = (-1) * atan2(im, re) / TURN * ROUND;
    if (*late < -ROUND / 4) *late += ROUND;
    *frame = n ? sum / n : 1;
}

static verdict judge(int source, int arm, char *line, size_t room) {
    if (a.refused || !a.asked[arm]) {
        snprintf(line, room, "%s %s (%u asks before): %s", ARM_NAME[arm], WORDS[NOT_ASKED], a.asked[arm],
                 !a.refused ? "the camera could not be read" :
                 host->natives.exists && !host->natives.exists(SET_IK_TARGET) ? "PengVIn does not find SET_IK_TARGET in this game" :
                                                     "the game's code failed on SET_IK_TARGET, or it was called wrongly");
        return NOT_ASKED;
    }
    const double end = lasts();
    float rest[3], last[3], wander, shake;
    const float seen_first = mean(source, arm, REST / 2, REST, rest, &wander);
    const float seen_last = mean(source, arm, a.step == CIRCLE ? REST + ROUND : end - TAIL, end + 1, last, &shake);
    if (seen_first < 0.9f || seen_last < 0.9f || !a.changed[source][arm]) {
        const char *why = a.unseen[source][arm] ? a.unseen[source][arm] :
                          !a.changed[source][arm] ? "the place read never changed, not even by a hair" : "too few readings";
        const verdict v = UNMEASURED;
        snprintf(line, room, "%s %s: %s", ARM_NAME[arm], WORDS[v], why);
        return v;
    }
    float other = 0; // what the hand that is not asked for does in the same time: the game's own animation
    if (!asks(!arm)) {
        float others_rest[3], others_last[3], unused;
        if (mean(source, !arm, REST / 2, REST, others_rest, &unused) >= 0.9f && mean(source, !arm, end - TAIL, end + 1, others_last, &unused) >= 0.9f)
            other = length(others_rest, others_last);
    }
    const float before = length(rest, a.spot[arm]), after = length(last, a.spot[arm]);
    const bool arrived = before > NEARBY && after <= NEARBY; // whatever the other hand did
    const float moved = length(rest, last), least = arrived ? 0 : fmaxf(fminf(0.15f, fmaxf(0.02f, 1.5f * wander)), 1.5f * other);
    verdict v;
    int n;
    if (a.step == CIRCLE) {
        float size, off;
        double late, frame;
        around(source, arm, &size, &late, &off, &frame);
        v = size < 0.25f ? (moved < least ? STILL : ELSEWHERE) : size < 0.8f || size > 1.2f || off > NEARBY ? PART :
            off > THERE ? NEAR_IT : REACHED;
        n = snprintf(line, room, "%s %s: made %.0f%% of the circle, its middle %.1f cm off", ARM_NAME[arm], WORDS[v], 100 * size,
                     100 * off);
        if (size >= 0.25f && n > 0 && (size_t)n < room) // 1 is the least this can show: a place is read before the next is asked
            n += snprintf(line + n, room - (size_t)n, ", %.1f frames late (%.0f ms)", late / frame, 1000 * late);
    } else {
        v = moved < least ? STILL : after <= THERE ? REACHED : after <= NEARBY ? NEAR_IT : after < 0.8f * before ? PART : ELSEWHERE;
        n = snprintf(line, room, "%s %s: %.1f cm off at the end, %.1f cm before, moved %.1f cm, shook %.1f cm", ARM_NAME[arm], WORDS[v],
                     100 * after, 100 * before, 100 * moved, 100 * shake);
        if (!asks(!arm) && n > 0 && (size_t)n < room)
            n += snprintf(line + n, room - (size_t)n, ", the other hand moved %.1f cm", 100 * other);
        if (v > ELSEWHERE && n > 0 && (size_t)n < room)
            n += snprintf(line + n, room - (size_t)n, ", there after %.2f s", settled(source, arm, after));
    }
    if (v < REACHED && a.away[arm] > a.reach[arm] && a.reach[arm] > 0 && n > 0 && (size_t)n < room)
        snprintf(line + n, room - (size_t)n, ", out of the arm's reach (%.0f cm from the shoulder, the arm is %.0f cm)",
                 100 * a.away[arm], 100 * a.reach[arm]);
    return v;
}

static void conclude(void) {
    a.judged = true;
    char weapon[48];
    if (a.weapon_changed) snprintf(weapon, sizeof weapon, "the weapon changed in this step");
    else if (!a.weapon_known) snprintf(weapon, sizeof weapon, "weapon not known");
    else if (a.weapon == UNARMED) snprintf(weapon, sizeof weapon, "empty hands");
    else snprintf(weapon, sizeof weapon, "weapon %08X in hand", a.weapon);
    const char *allowed = a.allowed > 0 ? "arm IK allowed first" :
                          a.allowed < 0 ? "allowing arm IK failed" : "arm IK not allowed first (SET_PED_CAN_ARM_IK is not known)";
    char still[64] = "";
    if (a.moved > 0.1f || a.turned > 0.17f)
        snprintf(still, sizeof still, "; THE PLAYER MOVED (%.2f m, %.0f degrees)", a.moved, a.turned * 57.3f);

    verdict best[ARMS] = {UNKNOWN, UNKNOWN};
    const int sources = ARM_SHAPES & DRAWN_READ ? SOURCES : 1;
    for (int source = 0; source < sources; source++) {
        char told[ARMS][320] = {"", ""};
        for (int arm = 0; arm < ARMS; arm++)
            if (asks(arm)) best[arm] = judge(source, arm, told[arm], sizeof told[arm]); // what was drawn counts, if known
        say(PENGVIN_LOG_INFO, "arms: verdict: %s%s: %s%s%s; %s; %s%s", NAMES[a.step], source ? ", as last drawn" : "",
            told[RIGHT_ARM], told[RIGHT_ARM][0] && told[LEFT_ARM][0] ? "; " : "", told[LEFT_ARM], weapon, allowed, still);
    }
    for (int arm = 0; arm < ARMS; arm++) {
        a.went[arm] = best[arm] >= NEAR_IT;
        if (best[arm] == STILL && sources == 1)
            say(PENGVIN_LOG_INFO, "arms: the %s was asked for %u times. If it did move in the picture, the place read is the one before "
                                  "the game's arm IK: the last drawn place is needed", ARM_NAME[arm], a.asked[arm]);
        if (best[arm] == UNKNOWN || a.weapon_changed || !a.weapon_known) continue;
        const int armed = a.weapon != UNARMED;
        a.results[armed][a.step][arm] = best[arm];
        const verdict bare = a.results[0][a.step][arm], with = a.results[1][a.step][arm];
        if (bare != UNKNOWN && with != UNKNOWN)
            say(PENGVIN_LOG_INFO, "arms: compared: %s: the %s %s with empty hands and %s with a weapon%s", NAMES[a.step], ARM_NAME[arm],
                WORDS[bare], WORDS[with],
                bare >= NEAR_IT && with > UNMEASURED && with < NEAR_IT ? ": the weapon's own animation wins" : "");
    }
    char line[160];
    snprintf(line, sizeof line, "%s%s%s%s%s. Press for the next step.", best[RIGHT_ARM] ? "Right hand " : "",
             best[RIGHT_ARM] ? WORDS[best[RIGHT_ARM]] : "", best[RIGHT_ARM] && best[LEFT_ARM] ? ", " : "",
             best[LEFT_ARM] ? "left hand " : "", best[LEFT_ARM] ? WORDS[best[LEFT_ARM]] : "");
    toast(line, 5000);
}

// A second after the last ask: does the game take its hands back?
static void let_go(void) {
    for (int arm = 0; arm < ARMS; arm++) {
        float place[3], wander;
        if (!a.went[arm]) continue;
        if (mean(NOW, arm, 0.7 * REST, 2 * REST, place, &wander) < 0.9f)
            say(PENGVIN_LOG_INFO, "arms: verdict: letting go: %s could not be measured", ARM_NAME[arm]);
        else
            say(PENGVIN_LOG_INFO, "arms: verdict: letting go: %s %s, %.0f cm from the spot", ARM_NAME[arm],
                length(place, a.spot[arm]) > length(place, a.home[arm]) ? "is the game's again" : "STAYS: the game keeps the last place asked for",
                100 * length(place, a.spot[arm]));
    }
    say(PENGVIN_LOG_INFO, "arms: off");
    a.step = OFF;
}

// The test was stopped, by a menu or by whatever ended it: once the player is back, does the game still hold a hand?
static void look_again(double dt, bool player_ready) {
    a.dt = dt;
    if (refusal(player_ready) || !camera_drawn(a.axes, a.at)) {
        if ((a.waited += dt) < LOOK_FOR) return;
        say(PENGVIN_LOG_WARN, "arms: verdict: afterwards: could not look whether the game keeps a hand");
        a.again = 0;
        return;
    }
    if ((a.again -= dt) > 0) return;
    a.again = 0;
    bool stays = false;
    for (int arm = 0; arm < ARMS; arm++) {
        float raw[3], local[3];
        if (!a.had[arm]) continue;
        const char *why = bone_place(NOW, a.bone[arm][0], raw, local);
        const float off = why ? 0 : fminf(length(raw, a.last_world[arm]), length(local, a.last_local[arm]));
        say(PENGVIN_LOG_INFO, "arms: verdict: afterwards: %s %s%s, %.0f cm from the last spot", ARM_NAME[arm],
            why ? "could not be measured: " : off < NEARBY ? "STAYS: the game keeps the last place asked for" : "is the game's again", why ? why : "", 100 * off);
        stays = stays || (!why && off < NEARBY);
    }
    if (stays) toast("Arm test: the game keeps a hand where it was asked for. Load a save to get it back.", 8000);
}

// Before the first ask of a step: which spot, whether the arm is long enough, and arm IK allowed.
static void prepare(void) {
    memcpy(a.before_axes, a.axes, sizeof a.axes);
    memcpy(a.before_at, a.at, sizeof a.at);
    for (int arm = 0; arm < ARMS; arm++) {
        const float side = arm == RIGHT_ARM ? 1 : -1;
        float rest[3], wander, spots[2][3], joint[BONES][3], raw[3];
        mean(NOW, arm, REST / 2, REST, rest, &wander);
        memcpy(a.home[arm], rest, sizeof rest);
        for (int k = 0; k < 2; k++) {
            memcpy(spots[k], SPOTS[k], sizeof spots[k]);
            spots[k][0] *= side;
        }
        memcpy(a.spot[arm], spots[length(rest, spots[1]) > length(rest, spots[0])], sizeof a.spot[arm]);
        if (a.step == CIRCLE) {
            memcpy(a.spot[arm], CENTRE, sizeof CENTRE);
            a.spot[arm][0] *= side;
        }
        a.reach[arm] = a.away[arm] = 0;
        bool all = asks(arm);
        for (int k = 0; k < BONES && all; k++) all = !bone_place(NOW, a.bone[arm][k], raw, joint[k]);
        if (!all) continue;
        a.reach[arm] = length(joint[0], joint[1]) + length(joint[1], joint[2]);
        a.away[arm] = length(joint[2], a.spot[arm]);
    }
    if ((ARM_SHAPES & ALLOW_READ) && !a.allowed) {
        uint64_t cells[16];
        a.allowed = ask(SET_PED_CAN_ARM_IK, cells, allow_cells(cells, a.who), NULL) ? 1 : -1;
    }
}

static void ask_for_hands(void) {
    for (int arm = 0; arm < ARMS && !a.refused; arm++) {
        if (!asks(arm)) continue;
        float local[3], world[3];
        wanted(arm, a.t, local);
        to_world(local, world);
        uint64_t cells[16];
        const size_t count = target_cells(cells, a.who, arm, world);
        // Not tried again in this step: after three faults PengVIn refuses the function for good.
        if (ask(SET_IK_TARGET, cells, count, NULL)) a.asked[arm]++;
        else a.refused = true;
        a.had[arm] = true;
        memcpy(a.last_world[arm], world, sizeof world);
        memcpy(a.last_local[arm], local, sizeof local);
    }
}

static void show(void) {
    a.shown = 0;
    char told[ARMS][48];
    const sample *s = &a.samples[a.count - 1];
    for (int arm = 0; arm < ARMS; arm++) {
        float local[3];
        wanted(arm, s->t, local);
        if (!s->seen[NOW][arm]) snprintf(told[arm], sizeof told[arm], "%s not seen", ARM_NAME[arm]);
        else snprintf(told[arm], sizeof told[arm], "%s %.1f cm off", ARM_NAME[arm], 100 * length(s->hand[NOW][arm], local));
    }
    say(PENGVIN_LOG_INFO, "arms: %.2f s: %s, %s", s->t - REST, told[RIGHT_ARM], told[LEFT_ARM]);
}

void arms_tick(double dt, bool player_ready) {
    if (a.step == OFF && a.again > 0) {
        look_again(dt, player_ready);
        return;
    }
    if (a.step == OFF) return;
    a.dt = dt;
    a.held += dt;
    const char *why = refusal(player_ready);
    if (why) {
        if (a.step != OFF) stop(why);
        return;
    }
    if (a.step == OFF) return;
    if (!camera_drawn(a.axes, a.at)) { // busy for a moment, or not there
        a.blind += dt;
        a.t += dt;
        if (a.blind > BLIND) stop("the camera could not be read");
        return;
    }
    a.blind = 0;
    if (!a.count)
        for (int arm = 0; arm < ARMS; arm++)
            for (int k = 0; k < BONES; k++) {
                const uint64_t args[3] = {a.who.cell[0], a.who.cell[1], name_hash(BONE_NAMES[arm][k])};
                uint64_t r[4];
                a.bone[arm][k] = ask(GET_PED_BONE_INDEX, args, 3, r) ? (int32_t)(uint32_t)r[0] : -1;
            }
    if (!a.judged) {
        read_weapon();
        measure();
    }
    const bool rested = a.t >= REST;
    if (a.step == LET_GO) {
        if (rested) let_go();
        a.t += dt;
        return;
    }
    if (rested && !(a.asked[LEFT_ARM] | a.asked[RIGHT_ARM]) && !a.refused) prepare();
    if (rested && !a.judged) {
        double moved = 0, ahead = 0;
        for (int i = 0; i < 3; i++) moved += pow(a.at[i] - a.before_at[i], 2), ahead += a.axes[1][i] * a.before_axes[1][i];
        a.moved = fmaxf(a.moved, (float)sqrt(moved));
        a.turned = fmaxf(a.turned, (float)acos(fmax(-1, fmin(1, ahead))));
        a.shown += dt;
        if (a.shown >= 0.25) show();
        if (a.t >= lasts() || a.refused) conclude();
    }
    // The hand stays where it is until the next step, so that one can look.
    if (rested && !a.refused) ask_for_hands();
    a.t += dt;
}

// Without the test the module still works, so nothing here fails the start.
void arms_start(void) {
    if (host->title_timestamp != TITLE_TIMESTAMP) return; // the camera probe says so
    if (!add_hotkey("arm_test", "Arm test", "Asks the game to move the character's hands, and measures whether they go.",
                    PENGVIN_VK_F6, on_hotkey))
        say(PENGVIN_LOG_WARN, "arms: the hotkey was refused: no arm test");
}
