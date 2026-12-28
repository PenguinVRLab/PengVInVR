// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#include "limb.h"
#include "module.h"

#include <math.h>
#include <string.h>

#define STRETCH 0.985f // of the arm's length: a straight arm has no elbow to turn
#define SHARE 0.5f     // of the wrist's twist that the forearm takes, or the skin at the wrist is wrung

static float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross(const float a[3], const float b[3], float out[3]) {
    const float c[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    memcpy(out, c, sizeof c);
}
static void sum(const float a[3], const float b[3], float times, float out[3]) { for (int i = 0; i < 3; i++) out[i] = a[i] + times * b[i]; }
static bool unit(float v[3]) {
    const float one = sqrtf(dot(v, v));
    if (!(one > 1e-6f) || !isfinite(one)) return false;
    for (int i = 0; i < 3; i++) v[i] /= one;
    return true;
}

// ---- Turns

static bool whole(float q[4]) {
    const float one = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(one > 1e-6f) || !isfinite(one)) return false;
    for (int i = 0; i < 4; i++) q[i] /= one;
    return true;
}
void turn_times(const float a[4], const float b[4], float out[4]) {
    const float q[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] + a[1] * b[3] + a[2] * b[0] - a[0] * b[2],
                        a[3] * b[2] + a[2] * b[3] + a[0] * b[1] - a[1] * b[0], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    memcpy(out, q, sizeof q);
}
void turn_back(const float a[4], float out[4]) { out[0] = -a[0], out[1] = -a[1], out[2] = -a[2], out[3] = a[3]; }
void turn_vector(const float q[4], const float v[3], float out[3]) {
    float t[3], u[3];
    cross(q, v, t);
    for (int i = 0; i < 3; i++) t[i] *= 2;
    cross(q, t, u);
    for (int i = 0; i < 3; i++) out[i] = v[i] + q[3] * t[i] + u[i];
}
void turn_between(const float a[4], const float b[4], float t, float out[4]) {
    float same = 0;
    for (int i = 0; i < 4; i++) same += a[i] * b[i];
    float q[4];
    for (int i = 0; i < 4; i++) q[i] = a[i] * (1 - t) + b[i] * (same < 0 ? -t : t);
    if (whole(q)) memcpy(out, q, sizeof q);
    else memcpy(out, b, sizeof q);
}
void turn_of_axes(const float x[3], const float y[3], const float z[3], float out[4]) {
    const float m[3][3] = {{x[0], y[0], z[0]}, {x[1], y[1], z[1]}, {x[2], y[2], z[2]}}; // rows
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0) {
        const float s = sqrtf(trace + 1) * 2;
        out[3] = s / 4, out[0] = (m[2][1] - m[1][2]) / s, out[1] = (m[0][2] - m[2][0]) / s, out[2] = (m[1][0] - m[0][1]) / s;
    } else {
        const int i = m[0][0] > m[1][1] ? (m[0][0] > m[2][2] ? 0 : 2) : m[1][1] > m[2][2] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = sqrtf(fmaxf(1 + m[i][i] - m[j][j] - m[k][k], 1e-12f)) * 2;
        out[i] = s / 4, out[3] = (m[k][j] - m[j][k]) / s, out[j] = (m[j][i] + m[i][j]) / s, out[k] = (m[k][i] + m[i][k]) / s;
    }
    whole(out);
}
bool turn_of_two(const float first[3], const float second[3], float out[4]) {
    float x[3], y[3], z[3];
    memcpy(x, first, sizeof x);
    if (!unit(x)) return false;
    sum(second, x, -dot(second, x), y);
    if (!unit(y)) return false;
    cross(x, y, z);
    turn_of_axes(x, y, z, out);
    return true;
}
static void around(const float axis[3], float angle, float out[4]) {
    const float s = sinf(angle / 2);
    for (int i = 0; i < 3; i++) out[i] = axis[i] * s;
    out[3] = cosf(angle / 2);
}
// The shortest turn from one direction to another, both of length one.
static void onto(const float a[3], const float b[3], float out[4]) {
    cross(a, b, out);
    out[3] = 1 + dot(a, b);
    if (whole(out)) return;
    const float other[3] = {fabsf(a[0]) < 0.7f, fabsf(a[0]) >= 0.7f, 0}; // straight back: around anything at a right angle
    cross(a, other, out);
    out[3] = 0;
    whole(out);
}

// ---- The arm

bool limb_solve(const limb_wish *w, float turns[LIMB_BONES][4], float shift[LIMB_BONES][3], float *reach) {
    const limb_bone *u = &w->bone[UPPER], *f = &w->bone[FORE], *h = &w->bone[HAND];
    float upper[3], fore[3], to[3], hand[4];
    for (int i = 0; i < 3; i++) upper[i] = f->at[i] - u->at[i], fore[i] = h->at[i] - f->at[i], to[i] = h->at[i] + (w->to[i] - h->at[i]) * w->weight - u->at[i];
    const float short_a = sqrtf(dot(upper, upper)), short_b = sqrtf(dot(fore, fore)), wanted = sqrtf(dot(to, to));
    if (!(short_a > 0.02f && short_b > 0.02f && short_a < 2 && short_b < 2) || !(wanted < 100)) return false;
    // A player's arm may be longer than the character's, and their shoulder elsewhere.
    const float longer = fmaxf(1, fminf(fmaxf(w->longest, 1), wanted / ((short_a + short_b) * STRETCH))), a = short_a * longer, b = short_b * longer;
    turn_between(h->turn, w->turn, w->weight, hand);
    float from_shoulder[3];
    sum(w->to, u->at, -1, from_shoulder);
    *reach = sqrtf(dot(from_shoulder, from_shoulder)) / (short_a + short_b);
    const float d = fmaxf(fminf(wanted, (a + b) * STRETCH), fabsf(a - b) + 0.03f);

    // The elbow: where the game has it, and where it is to point.
    float way[3], points[3], old[3], wrist[3];
    memcpy(way, to, sizeof way);
    if (!unit(way)) return false;
    sum(h->at, u->at, -1, wrist);
    float straight[3];
    memcpy(straight, wrist, sizeof straight);
    if (!unit(straight)) return false;
    sum(upper, straight, -dot(upper, straight), old);
    const float bent = sqrtf(dot(old, old)) / short_a; // the sine of the angle at the shoulder
    float hint[3];
    memcpy(hint, w->elbow, sizeof hint);
    if (!unit(hint)) return false;
    if (unit(old)) for (int i = 0; i < 3; i++) hint[i] = old[i] + (hint[i] - old[i]) * w->weight;
    sum(hint, way, -dot(hint, way), points);
    if (!unit(points)) {
        sum(old, way, -dot(old, way), points);
        if (!unit(points)) return false;
    }
    const float cosine = fmaxf(-1, fminf(1, (a * a + d * d - b * b) / (2 * a * d))), sine = sqrtf(1 - cosine * cosine);
    float new_upper[3], new_fore[3], was[3], is[3];
    for (int i = 0; i < 3; i++) new_upper[i] = a * (way[i] * cosine + points[i] * sine), new_fore[i] = d * way[i] - new_upper[i];

    // The upper arm goes there with the elbow's hinge; an arm the game holds straight has none to go by.
    float turn_u[4], turn_f[4], shortest[4], hinged[4], before[4], after[4], back[4];
    memcpy(was, upper, sizeof was), memcpy(is, new_upper, sizeof is);
    if (!unit(was) || !unit(is)) return false;
    onto(was, is, shortest);
    memcpy(turn_u, shortest, sizeof turn_u);
    if (bent > 0.05f && turn_of_two(upper, fore, before) && turn_of_two(new_upper, new_fore, after)) {
        turn_back(before, back);
        turn_times(after, back, hinged);
        turn_between(shortest, hinged, fminf((bent - 0.05f) / 0.1f, 1), turn_u);
        // Between the two the upper arm would miss the elbow by a little.
        float lands[3], rest[4];
        turn_vector(turn_u, was, lands);
        onto(lands, is, rest);
        turn_times(rest, turn_u, turn_u);
    }
    float carried[3], one[4];
    turn_vector(turn_u, fore, carried);
    memcpy(is, new_fore, sizeof is);
    if (!unit(carried) || !unit(is)) return false;
    onto(carried, is, one);
    turn_times(one, turn_u, turn_f);

    // How far the hand is wrung against the forearm: some of that is the forearm's.
    float along[4], off[4];
    turn_times(turn_f, h->turn, along);
    turn_back(along, back);
    turn_times(hand, back, off);
    float twist = 2 * atan2f(dot(off, is), off[3]);
    twist = remainderf(twist, 6.28318531f);
    around(is, twist * SHARE, one);
    turn_times(one, turn_f, turn_f);

    // Against what they hang on, which has gone with the bone before it.
    float on[4], turned[4];
    turn_times(turn_u, u->turn, turned);
    turn_back(u->hangs, back);
    turn_times(back, turned, turns[UPPER]);
    turn_times(turn_u, f->hangs, on);
    turn_back(on, back);
    turn_times(turn_f, f->turn, turned);
    turn_times(back, turned, turns[FORE]);
    turn_times(turn_f, h->hangs, on);
    turn_back(on, back);
    turn_times(back, hand, turns[HAND]);
    // Longer along itself. What each hangs on goes with the bone before it, so in its own terms that is where it always was.
    memset(shift, 0, LIMB_BONES * sizeof *shift);
    const float *const part[LIMB_BONES] = {NULL, upper, fore}, *const on_what[LIMB_BONES] = {NULL, f->hangs, h->hangs};
    for (int i = FORE; i <= HAND; i++) {
        turn_back(on_what[i], back);
        turn_vector(back, part[i], shift[i]);
        for (int k = 0; k < 3; k++) shift[i][k] *= longer - 1;
    }
    bool good = true;
    for (int i = 0; i < LIMB_BONES; i++) good &= whole(turns[i]);
    return good;
}

// ---- Fingers

#define DEGREES 0.01745329f
void finger_ways(int finger, bool right, float closed, float around, float ways[FINGER_JOINTS][3]) {
    // How far each of the three parts is bent from the hand, in degrees: open, a fist, around a thing in the hand.
    static const float BENT[3][FINGER_JOINTS] = {{10, 24, 34}, {74, 168, 228}, {46, 112, 160}};
    static const float SPREAD[FINGERS] = {0, 0.07f, 0.01f, -0.06f, -0.15f}; // of an open hand
    static const float AT_THUMB[3][FINGER_JOINTS][3] = {
        {{0.62f, 0.68f, 0.38f}, {0.80f, 0.52f, 0.30f}, {0.90f, 0.36f, 0.24f}},
        {{0.70f, 0.42f, 0.58f}, {0.72f, -0.20f, 0.66f}, {0.42f, -0.80f, 0.42f}},
        {{0.66f, 0.50f, 0.55f}, {0.75f, 0.10f, 0.65f}, {0.70f, -0.30f, 0.60f}}};
    closed = fminf(fmaxf(closed, 0), 1), around = fminf(fmaxf(around, 0), 1);
    for (int j = 0; j < FINGER_JOINTS; j++) {
        if (finger == THUMB) {
            for (int i = 0; i < 3; i++) {
                const float is = AT_THUMB[0][j][i] + (AT_THUMB[1][j][i] - AT_THUMB[0][j][i]) * closed;
                ways[j][i] = is + (AT_THUMB[2][j][i] - is) * around;
            }
        } else {
            float bent = BENT[0][j] + (BENT[1][j] - BENT[0][j]) * closed;
            bent = (bent + (BENT[2][j] - bent) * around) * DEGREES;
            ways[j][0] = cosf(bent), ways[j][1] = SPREAD[finger] * (1 - closed) * (1 - around), ways[j][2] = sinf(bent);
        }
        if (right) ways[j][1] = -ways[j][1];
        unit(ways[j]);
    }
}

bool finger_solve(const finger_bones *f, int finger, const float ways[FINGER_JOINTS][3], float weight, float turns[FINGER_JOINTS][4], float points[FINGER_JOINTS + 1][3]) {
    if (f->count < 2 || f->count > FINGER_JOINTS) return false;
    float is[FINGER_JOINTS][3], length[FINGER_JOINTS], back[4], own[3];
    for (int j = 0; j + 1 < f->count; j++) {
        sum(f->at[j + 1], f->at[j], -1, is[j]);
        length[j] = sqrtf(dot(is[j], is[j]));
        if (!(length[j] > 0.005f && length[j] < 0.12f) || !unit(is[j])) return false;
    }
    // Nothing comes after the last one: it lies along itself as the one before it does.
    const int last = f->count - 1;
    turn_back(f->turn[last - 1], back);
    turn_vector(back, is[last - 1], own);
    turn_vector(f->turn[last], own, is[last]);
    length[last] = 0.8f * length[last - 1];

    float before[4] = {0, 0, 0, 1};
    memcpy(points[0], f->at[0], sizeof points[0]);
    for (int j = 0; j < FINGER_JOINTS; j++) memcpy(points[j + 1], points[0], sizeof points[0]);
    for (int j = 0; j < f->count; j++) {
        const float side[3] = {0, 1, 0};
        float turned[4], now[4], want[4], whole_way[4], on[4];
        // A finger's joints are hinges across the hand; the thumb goes the shortest way.
        if (finger != THUMB && turn_of_two(is[j], side, now) && turn_of_two(ways[j], side, want)) turn_back(now, back), turn_times(want, back, whole_way);
        else onto(is[j], ways[j], whole_way);
        turn_between((const float[4]){0, 0, 0, 1}, whole_way, fminf(fmaxf(weight, 0), 1), turned);
        turn_times(before, f->hangs[j], on);
        turn_back(on, back);
        turn_times(turned, f->turn[j], on);
        turn_times(back, on, turns[j]);
        if (!whole(turns[j])) return false;
        float goes[3];
        turn_vector(turned, is[j], goes);
        for (int k = j + 1; k <= FINGER_JOINTS; k++) sum(points[j], goes, length[j], points[k]);
        memcpy(before, turned, sizeof before);
    }
    return true;
}
