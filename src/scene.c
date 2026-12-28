// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The shapes. Hands are the glove, or HandsKit's capsule hand; everything else is boxes and tubes made here, placed by the
// numbers the reload by hand uses (reload.h). Nothing in here comes from the game.
//
// A gun is made in the frame of the hand that holds it, OpenXR's grip pose: -y is where the barrel points, -z is up, and
// the origin is the middle of the fist.

#define _GNU_SOURCE
#include "scene.h"
#include "module.h"

#include "hk_capsule.h"
#include "hk_grip.h"
#include "hk_nearfield.h"

#include <math.h>
#include <string.h>

#define GLIDE_NS 240000000  // ammunition takes this long from the hand into the gun
#define FALLS_NS 700000000  // a magazine that fell out is drawn no longer than this,
#define TO_THE_FLOOR 1.6f   // nor below the floor, this far under the eyes
#define THROWN 3.0f         // metres a second: no hand gives it more
#define SNAP_NS 60000000     // the slide runs forward in this time,
#define SNAP_SEEN_NS 160000000 // and is seen there until then
#define GLOVE_REACH 0.3f    // metres from the fist's middle: no part of a hand is farther
#define RELAXED 0.25f       // how far an empty hand is closed around its controller

typedef struct { float r, g, b; } paint; // linear
static const paint STEEL = {0.20f, 0.22f, 0.26f}, DARK = {0.045f, 0.05f, 0.06f}, BRASS = {0.80f, 0.45f, 0.10f},
                   RED = {0.60f, 0.05f, 0.03f}, CLOTH = {0.13f, 0.12f, 0.07f}, LIT = {0.03f, 0.75f, 0.60f},
                   COPPER = {0.62f, 0.20f, 0.07f}, SHADED = {0.34f, 0.12f, 0.035f}, HOT = {0.90f, 0.90f, 0.90f}, GO = {0.05f, 0.85f, 0.08f}; // the hand is there; and far enough

static scene *to;            // being built
static float place[16];      // where shapes go now

// ---- Shapes

static void part(float alpha, float glow, float gain) {
    if (to->count > 0 && to->parts[to->count - 1].first_index == to->index_count) to->count--; // the last one stayed empty
    if (to->count == SCENE_PARTS) {
        to->full = true;
        return;
    }
    to->parts[to->count++] = (scene_part){.first_vertex = to->vertex_count, .first_index = to->index_count, .alpha = alpha, .glow = glow, .gain = gain};
}

static bool room_for(uint32_t vertices, uint32_t indices) {
    const bool fits = to->count && to->vertex_count + vertices <= SCENE_VERTICES && to->index_count + indices <= SCENE_INDICES;
    if (!fits) to->full = true;
    return fits;
}

static uint32_t vertex(vec at, vec normal, paint c) {
    hk_vertex *v = &to->vertices[to->vertex_count];
    float w;
    hk_nf_mat_apply(place, (float[]){at.x, at.y, at.z}, v->p, &w);
    for (int i = 0; i < 3; i++) v->n[i] = place[i] * normal.x + place[4 + i] * normal.y + place[8 + i] * normal.z;
    v->c[0] = c.r, v->c[1] = c.g, v->c[2] = c.b;
    return to->vertex_count++;
}

static void triangle(uint32_t a, uint32_t b, uint32_t c) {
    const scene_part *p = &to->parts[to->count - 1];
    const uint32_t three[] = {a - p->first_vertex, b - p->first_vertex, c - p->first_vertex};
    memcpy(&to->indices[to->index_count], three, sizeof three);
    to->index_count += 3;
    to->parts[to->count - 1].indices += 3;
}

// Counter-clockwise seen from outside.
static void box(vec low, vec high, paint c) {
    if (!room_for(24, 36)) return;
    for (int face = 0; face < 6; face++) {
        const int axis = face / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
        const bool far = face & 1;
        float n[3] = {0}, p[3];
        n[axis] = far ? 1 : -1;
        const uint32_t first = to->vertex_count;
        for (int k = 0; k < 4; k++) {
            const float *l = &low.x, *h = &high.x;
            p[axis] = far ? h[axis] : l[axis];
            p[u] = (k == 1 || k == 2) ? h[u] : l[u];
            p[v] = k >= 2 ? h[v] : l[v];
            vertex((vec){p[0], p[1], p[2]}, (vec){n[0], n[1], n[2]}, c);
        }
        if (far) triangle(first, first + 1, first + 2), triangle(first, first + 2, first + 3);
        else triangle(first, first + 2, first + 1), triangle(first, first + 3, first + 2);
    }
}

// A bar along z with rounded edges, as wide as 2 * x and from y0 to y1; at its lower z it is `narrow` of that. Closed at both ends.
static void block(float x, float y0, float y1, float edge, float z0, float z1, float narrow, paint c) {
    enum { CORNER = 4, AROUND = 4 * CORNER };
    if (!room_for(4 * AROUND + 2, 12 * AROUND)) return;
    const uint32_t first = to->vertex_count;
    const float middle = (y0 + y1) / 2, y = (y1 - y0) / 2, lean = (1 - narrow) * x / (z1 - z0);
    for (int end = 0; end < 2; end++)
        for (int cap = 0; cap < 2; cap++)
            for (int i = 0; i < AROUND; i++) {
                const int corner = i / CORNER;
                const float a = (float)M_PI_2 * ((float)corner + (float)(i % CORNER) / (CORNER - 1)), size = end ? 1 : narrow;
                const vec side = {cosf(a), sinf(a), -lean};
                const float right = corner == 0 || corner == 3 ? 1 : -1, up = corner < 2 ? 1 : -1;
                vertex((vec){size * (right * (x - edge) + edge * side.x), middle + size * (up * (y - edge) + edge * side.y), end ? z1 : z0},
                       cap ? (vec){0, 0, end ? 1 : -1} : side, c);
            }
    const uint32_t low = vertex((vec){0, middle, z0}, (vec){0, 0, -1}, c), high = vertex((vec){0, middle, z1}, (vec){0, 0, 1}, c);
    for (uint32_t i = 0; i < AROUND; i++) {
        const uint32_t j = (i + 1) % AROUND, a = first + i, b = first + j, up = 2 * AROUND;
        triangle(a, b, b + up), triangle(a, b + up, a + up);
        triangle(low, b + AROUND, a + AROUND), triangle(high, a + up + AROUND, b + up + AROUND);
    }
}

// A round bar along y or z, closed at both ends.
#define SIDES 16
static void bar(char along, vec from, float length, float radius, float end_radius, paint c) {
    if (!room_for(4 * SIDES + 2, 12 * SIDES)) return;
    const uint32_t first = to->vertex_count;
    for (int end = 0; end < 2; end++) {
        const float r = end ? end_radius : radius, at = end ? length : 0, out = end ? 1 : -1;
        for (int cap = 0; cap < 2; cap++)
            for (int i = 0; i < SIDES; i++) {
                const float a = 2 * (float)M_PI * (float)i / SIDES, x = cosf(a), y = sinf(a);
                // u, v and the bar's way are right-handed: x, y, z or z, x, y.
                const vec p = along == 'z' ? (vec){from.x + r * x, from.y + r * y, from.z + at} : (vec){from.x + r * y, from.y + at, from.z + r * x};
                const vec side = along == 'z' ? (vec){x, y, 0} : (vec){y, 0, x}, lid = along == 'z' ? (vec){0, 0, out} : (vec){0, out, 0};
                vertex(p, cap ? lid : side, c);
            }
    }
    const vec way = along == 'z' ? (vec){0, 0, 1} : (vec){0, 1, 0};
    const uint32_t low = vertex(from, (vec){-way.x, -way.y, -way.z}, c);
    const uint32_t high = vertex((vec){from.x + length * way.x, from.y + length * way.y, from.z + length * way.z}, way, c);
    for (uint32_t i = 0; i < SIDES; i++) {
        const uint32_t j = (i + 1) % SIDES, a = first + i, b = first + j, up = 2 * SIDES;
        triangle(a, b, b + up), triangle(a, b + up, a + up);
        triangle(low, b + SIDES, a + SIDES), triangle(high, a + up + SIDES, b + up + SIDES);
    }
}

// A ring around the z axis.
#define ROUND 8
static void ring(vec middle, float radius, float thick, paint c) {
    enum { ALONG = 28 };
    if (!room_for(ALONG * ROUND, 6 * ALONG * ROUND)) return;
    const uint32_t first = to->vertex_count;
    for (int i = 0; i < ALONG; i++)
        for (int k = 0; k < ROUND; k++) {
            const float a = 2 * (float)M_PI * (float)i / ALONG, b = 2 * (float)M_PI * (float)k / ROUND, r = radius + thick * cosf(b);
            vertex((vec){middle.x + r * cosf(a), middle.y + r * sinf(a), middle.z + thick * sinf(b)},
                   (vec){cosf(b) * cosf(a), cosf(b) * sinf(a), sinf(b)}, c);
        }
    for (uint32_t i = 0; i < ALONG; i++)
        for (uint32_t k = 0; k < ROUND; k++) {
            const uint32_t a = first + i * ROUND + k, b = first + (i + 1) % ALONG * ROUND + k;
            const uint32_t a2 = first + i * ROUND + (k + 1) % ROUND, b2 = first + (i + 1) % ALONG * ROUND + (k + 1) % ROUND;
            triangle(a, b, b2), triangle(a, b2, a2);
        }
}

// ---- Places

static void matrix(const hk_pose *p, float m[16]) {
    for (int i = 0; i < 3; i++) {
        hk_nf_quat_rotate(p->q, (float[]){i == 0, i == 1, i == 2}, &m[4 * i]);
        m[4 * i + 3] = 0;
        m[12 + i] = p->p[i];
    }
    m[15] = 1;
}

static void put(const hk_pose *p) { matrix(p, place); }

hk_pose scene_place(scene_spot spot, const hk_pose *hand) {
    hk_pose at = *hand;
    float down[3];
    hk_nf_quat_rotate(hand->q, (float[]){0, 0, 1}, down);
    const float far = spot == AT_THE_OPENING ? WELL : spot == ON_THE_SLIDE ? -SLIDE : 0;
    for (int i = 0; i < 3; i++) at.p[i] += far * down[i];
    return at;
}
static void put_at(scene_spot spot, const hk_pose *hand) {
    const hk_pose at = scene_place(spot, hand);
    put(&at);
}

// Between two poses; they are a hand's breadth apart, so the turn needs no more than this.
static hk_pose between(const hk_pose *a, const hk_pose *b, float t) {
    hk_pose p;
    float same = 0, one = 0;
    for (int i = 0; i < 4; i++) same += a->q[i] * b->q[i];
    for (int i = 0; i < 4; i++) p.q[i] = a->q[i] + (copysignf(1, same) * b->q[i] - a->q[i]) * t, one += p.q[i] * p.q[i];
    for (int i = 0; i < 4; i++) p.q[i] = one > 0 ? p.q[i] / sqrtf(one) : i == 3;
    for (int i = 0; i < 3; i++) p.p[i] = a->p[i] + (b->p[i] - a->p[i]) * t;
    return p;
}

// ---- Hands

// glove-v1.1's own joints at rest, the left hand's; the right hand has x the other way. For a glove that cannot be loaded.
static const float REST[HK_JOINTS][4] = { // the last: how thick the finger is there
    {0.0022f, 0.0005f, -0.0605f, 0.016f}, {0, 0, 0, 0.022f},
    {0.0180f, -0.0100f, -0.0200f, 0.015f}, {0.0422f, -0.0144f, -0.0565f, 0.013f}, {0.0533f, -0.0144f, -0.0865f, 0.011f}, {0.0598f, -0.0136f, -0.1116f, 0.009f},
    {0.0150f, 0, -0.0330f, 0.014f}, {0.0265f, -0.0010f, -0.0830f, 0.012f}, {0.0269f, -0.0010f, -0.1250f, 0.010f}, {0.0272f, -0.0010f, -0.1500f, 0.009f}, {0.0274f, -0.0010f, -0.1710f, 0.008f},
    {0, 0, -0.0340f, 0.014f}, {0.0045f, 0.0010f, -0.0870f, 0.012f}, {0.0045f, 0.0010f, -0.1330f, 0.010f}, {0.0045f, 0.0010f, -0.1620f, 0.009f}, {0.0045f, 0.0010f, -0.1850f, 0.008f},
    {-0.0070f, 0, -0.0320f, 0.014f}, {-0.0165f, -0.0010f, -0.0820f, 0.012f}, {-0.0171f, -0.0010f, -0.1250f, 0.010f}, {-0.0175f, -0.0010f, -0.1520f, 0.009f}, {-0.0179f, -0.0010f, -0.1740f, 0.008f},
    {-0.0140f, -0.0020f, -0.0290f, 0.013f}, {-0.0355f, -0.0050f, -0.0720f, 0.011f}, {-0.0368f, -0.0050f, -0.1050f, 0.009f}, {-0.0376f, -0.0050f, -0.1250f, 0.008f}, {-0.0384f, -0.0050f, -0.1439f, 0.007f},
};

static const hk_hand_asset *bones(int side) {
    static hk_hand_asset hand[2]; // joints only: no skin
    hk_hand_asset *a = &hand[side];
    a->side = side ? HK_RIGHT : HK_LEFT;
    for (int j = 0; j < HK_JOINTS; j++) {
        for (int i = 0; i < 16; i++) a->rest[j][i] = i % 5 == 0;
        for (int i = 0; i < 3; i++) a->rest[j][12 + i] = REST[j][i] * (side && i == 0 ? -1 : 1);
    }
    return a;
}

static void capsules(const hk_hand_joints *h) {
    static hk_mesh_vertex v[6000];
    static uint32_t index[20000];
    hk_mesh mesh = {.v = v, .i = index, .vcap = sizeof v / sizeof *v, .icap = sizeof index / sizeof *index};
    hk_mesh_hand(&mesh, h);
    if (mesh.overflow || !room_for(mesh.nv, mesh.ni)) {
        to->full = true;
        return;
    }
    const uint32_t first = to->vertex_count;
    for (uint32_t i = 0; i < mesh.nv; i++) {
        hk_vertex *o = &to->vertices[to->vertex_count++];
        memcpy(o->p, v[i].p, sizeof o->p);
        memcpy(o->n, v[i].n, sizeof o->n);
        memcpy(o->c, &DARK, sizeof o->c);
    }
    for (uint32_t i = 0; i + 2 < mesh.ni; i += 3) triangle(first + index[i], first + index[i + 1], first + index[i + 2]);
}

// The character's hand is in the game's picture already. Its fingers are put before what it holds, as nothing but a hole.
static void behind(const scene_moment *m, int side) {
    const hand_shape *s = m->behind[side];
    if (!s) return;
    float in_room[16];
    matrix(&m->hand[side], in_room);
    hk_hand_joints h = {.active = 1};
    // From the wrist: toward the knuckles, across, out of the palm; in the grip pose that is -y, -z and x on the left, and +z and -x on the right.
    const float over = side ? -1 : 1;
#define PUT(joint, x, y, z) do {                                                                                                     \
        const float d_ = (x) - TO_FIST, p_[3] = {over * ((z) - OUT_OF_PALM), -d_, -over * (y)};                                      \
        float w_;                                                                                                                    \
        hk_nf_mat_apply(in_room, p_, h.j[joint].pose.p, &w_);                                                                        \
        h.j[joint].pose.q[3] = 1, h.j[joint].radius = REST[joint][3], h.j[joint].valid = h.j[joint].tracked = 1;                     \
    } while (0)
    PUT(HK_WRIST, 0, 0, 0);
    PUT(HK_PALM, 0.055f, 0, 0);
    for (int f = 0; f < FINGERS; f++) {
        if (!(s->fingers >> f & 1)) continue;
        const float (*p)[3] = s->finger[f];
        const int first = f == THUMB ? HK_THUMB_METACARPAL : HK_INDEX_METACARPAL + 5 * (f - INDEX);
        if (f != THUMB) PUT(first, 0.35f * p[0][0], 0.35f * p[0][1], 0.35f * p[0][2]);
        for (int j = 0; j <= FINGER_JOINTS; j++) PUT(first + (f != THUMB) + j, p[j][0], p[j][1], p[j][2]);
    }
#undef PUT
    part(1, 0, 1);
    to->parts[to->count - 1].hides = true;
    capsules(&h);
}

static void capsule_hand(const hk_hand_asset *a, const float T[HK_JOINTS][16], const float world[16]) {
    hk_hand_joints h = {.active = 1};
    for (int j = 0; j < HK_JOINTS; j++) {
        float at[3], w;
        hk_fk_joint(a, T, j, at);
        hk_nf_mat_apply(world, at, h.j[j].pose.p, &w);
        h.j[j].pose.q[3] = 1;
        h.j[j].radius = REST[j][3];
        h.j[j].valid = h.j[j].tracked = 1;
    }
    capsules(&h);
}

static void hand(const scene_moment *m, int side, float closed, float index_closed) {
    const int file = side;
    const hk_hand_asset *glove = m->glove[file], *a = glove ? glove : bones(file);
    static const hk_angles open; // all zero
    const hk_angles *fist = &hk_glove_v1_1_fist[file];
    hk_angles whole, one;
    hk_angles_lerp(&open, fist, closed, &whole);
    hk_angles_lerp(&open, fist, index_closed, &one);
    memcpy(whole.deg[HK_INDEX_METACARPAL], one.deg[HK_INDEX_METACARPAL], sizeof *whole.deg * (HK_INDEX_TIP - HK_INDEX_METACARPAL + 1));
    float T[HK_JOINTS][16], grip[16], world[16], in_room[16];
    hk_fk(a, &whole, T);
    hk_grip_in_asset(a, fist, grip);
    const hk_pose fist_at = scene_place(IN_THE_FIST, &m->hand[side]);
    matrix(&fist_at, in_room);
    hk_grip_place(in_room, grip, world);
    part(1, 0, 2.6f); // the glove is nearly black, and so is a dark room
    if (!glove) {
        capsule_hand(a, (const float(*)[16])T, world);
        return;
    }
    if (!room_for(a->nv, a->ni)) return;
    const uint32_t first = to->vertex_count;
    hk_grip_skin(a, (const float(*)[16])T, world, &to->vertices[first]);
    to->vertex_count += a->nv;
    for (uint32_t i = 0; i + 2 < a->ni; i += 3) triangle(first + a->idx[i], first + a->idx[i + 1], first + a->idx[i + 2]);
}

// ---- Ammunition, in a hand's frame: the fist holds its lower end

static int rounds(const hands_reload_state *r) { // what a gun that opens takes at once
    const int room = r->capacity - r->clip, most = room < r->spare ? room : r->spare;
    return most < 1 ? 1 : most > 6 ? 6 : most;
}

#define MAGAZINE_TOP 0.095f // above the middle of the fist that holds it
#define HIGHER 0.022f       // the same for loose rounds: how far they are lifted out of it

// The magazine alone, all of one colour and a little larger: where one goes in, and what of it is behind the fingers that hold it.
static void ghost(paint c, bool behind_fingers) {
    block(0.0125f, -0.0195f, 0.0190f, 0.0050f, behind_fingers ? -0.034f : -MAGAZINE_TOP - 0.004f, 0.0285f, 1, c);
    block(0.0140f, -0.0230f, 0.0205f, 0.0045f, 0.0287f, 0.0385f, 1, c);
}

// A cartridge that points ahead, which is -y: the case with its rim, and the nose.
static void cartridge(float x, float z, paint nose) {
    bar('y', (vec){x, -0.0140f, z}, 0.0245f, 0.0053f, 0.0053f, BRASS);
    bar('y', (vec){x, 0.0110f, z}, 0.0015f, 0.0055f, 0.0055f, BRASS);
    bar('y', (vec){x, -0.0230f, z}, 0.0090f, 0.0015f, 0.0050f, nose);
}

// A pistol's: a steel body, narrower at its lips, two of its rounds between them, a foot, and holes at its sides through which the others show.
static void one_magazine(void) {
    block(0.0105f, -0.0170f, 0.0170f, 0.0045f, -MAGAZINE_TOP + 0.014f, 0.0285f, 1, STEEL);
    block(0.0105f, -0.0150f, 0.0170f, 0.0045f, -MAGAZINE_TOP + 0.003f, -MAGAZINE_TOP + 0.014f, 0.80f, STEEL);
    block(0.0125f, -0.0215f, 0.0190f, 0.0040f, 0.0285f, 0.0340f, 1, DARK);
    block(0.0112f, -0.0195f, 0.0175f, 0.0040f, 0.0340f, 0.0375f, 1, DARK);
    cartridge(0, -MAGAZINE_TOP - 0.003f, RED);
    cartridge(-0.0022f, -MAGAZINE_TOP + 0.0060f, COPPER);
    for (int i = 0; i < 5; i++) { // looked at from either side
        const float z = -MAGAZINE_TOP + 0.027f + 0.0165f * (float)i, y = 0.0060f;
        box((vec){-0.0108f, y - 0.0028f, z - 0.0028f}, (vec){0.0108f, y + 0.0028f, z + 0.0028f}, DARK);
        box((vec){-0.0111f, y - 0.0018f, z - 0.0018f}, (vec){0.0111f, y + 0.0018f, z + 0.0018f}, SHADED);
    }
    box((vec){-0.0045f, -0.0176f, -MAGAZINE_TOP + 0.020f}, (vec){0.0045f, -0.0168f, 0.024f}, DARK); // the groove along its front
}

// Made once, and put where one is wanted.
static void magazine(void) {
    static hk_vertex v[1200];
    static uint32_t index[3200], nv, ni;
    if (!ni) {
        static scene alone;
        scene *const was = to;
        float there[16];
        memcpy(there, place, sizeof there);
        alone = (scene){.vertices = v, .indices = index};
        to = &alone;
        put(&(hk_pose){{0, 0, 0, 1}, {0}});
        part(1, 0, 1);
        one_magazine();
        to = was, nv = alone.vertex_count, ni = alone.index_count;
        memcpy(place, there, sizeof there);
    }
    if (!room_for(nv, ni)) return;
    const uint32_t first = to->vertex_count;
    for (uint32_t i = 0; i < nv; i++) vertex((vec){v[i].p[0], v[i].p[1], v[i].p[2]}, (vec){v[i].n[0], v[i].n[1], v[i].n[2]}, (paint){v[i].c[0], v[i].c[1], v[i].c[2]});
    for (uint32_t i = 0; i + 2 < ni; i += 3) triangle(first + index[i], first + index[i + 1], first + index[i + 2]);
}

static void ammunition(const hands_reload_state *r) {
    if (r->kind == WEAPON_MAGAZINE) {
        magazine();
        return;
    }
    for (int i = 0; i < 3; i++) place[12 + i] -= HIGHER * place[8 + i];
    const bool shells = r->kind == WEAPON_SHELLS || r->capacity <= 2;
    const int n = r->kind == WEAPON_SHELLS ? 1 : rounds(r);
    const float thick = shells ? 0.0095f : 0.0048f, apart = n == 1 ? 0 : n == 2 ? thick * 1.05f : 0.0125f;
    if (!shells) bar('z', (vec){0, 0, -0.030f}, 0.010f, 0.018f, 0.018f, DARK); // what holds a revolver's rounds together
    for (int i = 0; i < n; i++) {
        const float a = 2 * (float)M_PI * (float)i / (float)n;
        const vec at = {apart * cosf(a), apart * sinf(a), 0};
        bar('z', (vec){at.x, at.y, -0.042f}, 0.014f, thick, thick * 1.08f, BRASS);
        bar('z', (vec){at.x, at.y, shells ? -0.090f : -0.066f}, shells ? 0.048f : 0.024f, shells ? thick : thick * 0.35f, thick, shells ? RED : STEEL);
    }
}

// ---- The gun, and what goes where

// The slide, `pulled` that far back.
static paint slide_paint(const hands_reload_state *r) { return r->back ? GO : r->on_slide || r->pulling ? HOT : LIT; }
static paint dim(paint c) { return (paint){0.28f * c.r, 0.28f * c.g, 0.28f * c.b}; } // the slide, so that the fingers' places on it are seen

static void slide(const hk_pose *hand, float pulled, paint c) {
    put_at(ON_THE_SLIDE, hand);
    box((vec){-0.0145f, -0.160f + pulled, -0.022f}, (vec){0.0145f, 0.045f + pulled, 0.024f}, c);
    box((vec){-0.0015f, -0.155f + pulled, -0.028f}, (vec){0.0015f, -0.146f + pulled, -0.022f}, c);
    box((vec){-0.0080f, 0.030f + pulled, -0.028f}, (vec){-0.0030f, 0.038f + pulled, -0.022f}, c);
    box((vec){0.0030f, 0.030f + pulled, -0.028f}, (vec){0.0080f, 0.038f + pulled, -0.022f}, c);
}

// The drum of a gun that is open, hanging at the opening.
static void open_drum(const hands_reload_state *r, const hk_pose *hand, bool loaded, paint c) {
    put_at(AT_THE_OPENING, hand);
    bar('z', (vec){0, 0, -0.015f}, 0.030f, 0.027f, 0.027f, c);
    const int n = r->capacity <= 2 ? r->capacity : 6;
    for (int i = 0; i < n; i++) {
        const float a = 2 * (float)M_PI * (float)i / (float)n, far = n == 1 ? 0 : n == 2 ? 0.0125f : 0.0165f;
        bar('z', (vec){far * cosf(a), far * sinf(a), 0.015f}, 0.001f, n <= 2 ? 0.0105f : 0.0062f, n <= 2 ? 0.0105f : 0.0062f,
            loaded ? BRASS : (paint){0, 0, 0});
    }
}

// Without the plain gun: what is to be pulled or closed now, alone.
static void mark(const hands_reload_state *r, const hk_pose *hand, float pulled, bool snaps) {
    if (r->mode != RELOAD_FULL || (r->step != RELOAD_SEATED && !snaps)) return;
    part(1, r->kind == WEAPON_MAGAZINE ? 0.8f : 0.6f, 1);
    if (r->kind == WEAPON_MAGAZINE) slide(hand, pulled, snaps ? GO : dim(slide_paint(r)));
    else if (r->kind == WEAPON_BREAK) open_drum(r, hand, true, LIT);
}

// Where the slide is taken, over the top: four fingers across it, and the room around them in which a hand is felt.
static void takes_hold(const scene_moment *m, const hk_pose *hand, float pulled) {
    const hands_reload_state *r = &m->reload;
    const bool there = r->on_slide || r->pulling;
    const float beat = there ? 1 : 0.5f + 0.5f * sinf(2 * (float)M_PI * (float)(m->now % 900000000) / 900000000.0f);
    const paint c = slide_paint(r);
    put_at(ON_THE_SLIDE, hand);
    part(1, 1, 0.55f + 0.45f * beat);
    for (int i = 0; i < 4; i++) {
        const float from = -0.074f + 0.028f * (float)i + pulled, to_y = from + 0.016f;
        box((vec){-0.0215f, from, -0.024f}, (vec){0.0215f, to_y, -0.022f}, c);
        box((vec){-0.0215f, from, -0.022f}, (vec){-0.0165f, to_y, 0.014f}, c);
        box((vec){0.0165f, from, -0.022f}, (vec){0.0215f, to_y, 0.014f}, c);
    }
    part(there ? 0.24f : 0.10f + 0.12f * beat, 1, 1);
    box((vec){-0.045f, -0.085f + pulled, -0.062f}, (vec){0.045f, 0.072f + pulled, 0.028f}, c);
}

static void gun(const hands_reload_state *r, const hk_pose *hand, bool loaded, float pulled, bool snaps) {
    const bool full = r->mode == RELOAD_FULL;
    const bool closing = r->step == RELOAD_SEATED;
    put_at(IN_THE_FIST, hand);
    part(1, 0, 1);
    // The grip, inside the fist, ends at the opening.
    box((vec){-0.013f, -0.021f, -SLIDE + 0.050f}, (vec){0.013f, 0.021f, WELL}, DARK);
    box((vec){-0.009f, -0.017f, WELL}, (vec){0.009f, 0.017f, WELL + 0.0005f}, (paint){0, 0, 0});
    // The frame over it, and a guard before the trigger.
    box((vec){-0.013f, -0.150f, -SLIDE + 0.025f}, (vec){0.013f, 0.045f, -SLIDE + 0.050f}, DARK);
    box((vec){-0.004f, -0.072f, -0.040f}, (vec){0.004f, -0.068f, -0.008f}, DARK);
    box((vec){-0.004f, -0.072f, -0.008f}, (vec){0.004f, -0.018f, -0.004f}, DARK);
    if (r->kind == WEAPON_MAGAZINE) {
        bar('y', (vec){0, -0.172f, -SLIDE}, 0.030f, 0.0075f, 0.0075f, DARK);
        if (loaded) box((vec){-0.0125f, -0.022f, WELL}, (vec){0.0125f, 0.022f, WELL + 0.008f}, STEEL);
        const bool pull = closing && full;
        part(1, pull || snaps ? 0.8f : 0, 1);
        slide(hand, pulled, snaps ? GO : pull ? dim(slide_paint(r)) : STEEL);
        return;
    }
    if (r->kind == WEAPON_SHELLS) {
        bar('y', (vec){0, -0.480f, -SLIDE - 0.008f}, 0.400f, 0.011f, 0.011f, STEEL);
        bar('y', (vec){0, -0.430f, -SLIDE + 0.018f}, 0.330f, 0.010f, 0.010f, DARK);
        box((vec){-0.016f, -0.120f, -SLIDE - 0.022f}, (vec){0.016f, 0.045f, -SLIDE + 0.026f}, STEEL);
        bar('y', (vec){0, -0.330f, -SLIDE + 0.018f}, 0.120f, 0.018f, 0.018f, CLOTH);
        return;
    }
    // One that opens: the drum sits before the fist, and hangs at the opening while it is open.
    const bool open = full && r->step != RELOAD_REST;
    if (r->capacity <= 2) { // two barrels, or a launcher's one
        const float apart = r->capacity == 2 ? 0.0105f : 0, thick = r->capacity == 2 ? 0.0105f : 0.017f;
        for (int i = 0; i < r->capacity; i++) bar('y', (vec){i ? apart : -apart, -0.420f, -SLIDE}, 0.320f, thick, thick, STEEL);
    } else {
        bar('y', (vec){0, -0.230f, -SLIDE}, 0.130f, 0.010f, 0.011f, STEEL);
    }
    box((vec){-0.010f, -0.110f, -SLIDE - 0.026f}, (vec){0.010f, 0.045f, -SLIDE - 0.018f}, STEEL);
    box((vec){-0.012f, -0.030f, -SLIDE - 0.018f}, (vec){0.012f, 0.045f, -SLIDE + 0.026f}, STEEL);
    if (open) box((vec){-0.004f, -0.034f, -0.045f}, (vec){0.004f, -0.027f, WELL}, STEEL);
    part(1, closing ? 0.6f : 0, 1);
    const paint c = closing ? LIT : STEEL;
    if (!open) {
        bar('y', (vec){0, -0.085f, -SLIDE + 0.002f}, 0.050f, 0.021f, 0.021f, c);
        return;
    }
    open_drum(r, hand, loaded, c);
}

// On the belt, inside the box where reload.c lets ammunition be taken: just before the free hand's hip, or at the front. The
// belt hangs from where the eyes would be were the player upright, which is the head unless the player bends over.
static void pouch_middle(const scene_moment *m, bool front, float at[3]) {
    const hands_reload_state *r = &m->reload;
    const float side = (r->left_handed ? 1 : -1) * (front ? FRONT_SIDE : POUCH_SIDE), ahead = front ? FRONT_AHEAD : POUCH_AHEAD;
    const float c = cosf(r->body), s = sinf(r->body);
    at[0] = m->head[0] + r->lean[0] + side * c - ahead * s, at[1] = m->head[1] + r->lean[1] - (front ? FRONT_BELOW : POUCH_BELOW);
    at[2] = m->head[2] + r->lean[2] - side * s - ahead * c;
}

// The pouches the player has chosen: at the hip, at the front, or both.
static bool has_pouch(const hands_reload_state *r, bool front) {
    return front ? r->pouch == POUCH_AT_FRONT || (r->pouch == POUCH_AT_BOTH) : r->pouch != POUCH_AT_FRONT;
}

// The one of them that is nearer to a hand.
static void nearer_pouch(const scene_moment *m, const float hand[3], float at[3]) {
    float best = INFINITY;
    for (int front = 0; front < 2; front++) {
        if (!has_pouch(&m->reload, front)) continue;
        float p[3];
        pouch_middle(m, front, p);
        const float far = (p[0] - hand[0]) * (p[0] - hand[0]) + (p[1] - hand[1]) * (p[1] - hand[1]) + (p[2] - hand[2]) * (p[2] - hand[2]);
        if (far < best) best = far, memcpy(at, p, sizeof p);
    }
}

// How many magazines are left at the hip; a hand that holds one took it from there.
static int magazines(const hands_reload_state *r) {
    const int each = r->kind == WEAPON_MAGAZINE && r->capacity > 0 ? r->capacity : 1;
    const int n = (r->spare + each - 1) / each - (r->step == RELOAD_CARRY || r->step == RELOAD_SEATED);
    return n < 0 ? 0 : n > 3 ? 3 : n;
}

// A place on the belt: a pouch with its share of what is left, there for as long as there is a gun to load with it. The one at
// the hip lies along the leg, the one at the front along the belt.
static void pouch(const scene_moment *m, bool front, int n) {
    const hands_reload_state *r = &m->reload;
    const bool lit = r->in_pouch && (r->capacity > r->clip || (r->kind == WEAPON_MAGAZINE && r->mode == RELOAD_FULL)) && r->step != RELOAD_CARRY;
    const float turned = r->body + (front ? (float)M_PI_2 : 0);
    hk_pose at = {{0, sinf(turned / 2), 0, cosf(turned / 2)}, {0}};
    pouch_middle(m, front, at.p);
    put(&at);
    part(1, lit ? 0.55f : m->tangent > 0 ? 0.25f : 0, 1); // the game's picture may be a dark street
    const paint cloth = lit ? LIT : CLOTH;
    const float w = 0.035f, h = 0.065f, l = 0.075f, t = 0.004f; // half of its width, height and length, and the cloth
    box((vec){-w, -h, -l}, (vec){w, -h + t, l}, cloth);
    const float up = -h + t, in = w - t; // no two walls in one place
    box((vec){-w, up, -l}, (vec){-in, h, l}, cloth);
    box((vec){in, up, -l}, (vec){w, h, l}, cloth);
    box((vec){-in, up, -l}, (vec){in, h, -l + t}, cloth);
    box((vec){-in, up, l - t}, (vec){in, h, l}, cloth);
    for (int i = 0; i < n; i++) { // it looks out of it, upright
        const float along = 0.045f * (float)(i - 1), q = (float)M_SQRT1_2;
        const hk_pose stands = {{q, 0, 0, q}, {0, 0.015f, along}}; // -z of its own frame points up
        float local[16];
        matrix(&at, place);
        matrix(&stands, local);
        hk_nf_mat_mul(place, local, place);
        ammunition(r);
    }
}

// The magazine that fell out of the gun: from the opening, with the speed the hand had, and over at the floor.
static void falling(const scene_moment *m, const hk_pose *gun_hand, bool armed) {
    static struct { int64_t fell, at; hk_pose from, hand; float speed[3]; } f;
    const int64_t since = m->now - m->reload.fell;
    if (m->reload.fell != f.fell) { // just now, and never one from before the hand was seen
        f.fell = m->reload.fell;
        f.from = scene_place(AT_THE_OPENING, gun_hand);
        const float passed = (float)(m->now - f.at) / 1e9f;
        float all = 0;
        for (int i = 0; i < 3; i++) f.speed[i] = passed > 0 && passed < 0.1f ? (gun_hand->p[i] - f.hand.p[i]) / passed : 0, all += f.speed[i] * f.speed[i];
        if (!(sqrtf(all) < THROWN)) memset(f.speed, 0, sizeof f.speed);
        if (!armed) f.from.q[3] = 2; // nowhere
    }
    f.hand = *gun_hand;
    f.at = m->now;
    if (!f.fell || since < 0 || since > FALLS_NS || f.from.q[3] > 1.5f) return;
    const float t = (float)since / 1e9f, half = 2.5f * t; // it tips over as it falls
    const float over[4] = {sinf(half), 0, 0, cosf(half)}, *q = f.from.q;
    hk_pose at = {{q[3] * over[0] + q[0] * over[3], q[1] * over[3] + q[2] * over[0], q[2] * over[3] - q[1] * over[0], q[3] * over[3] - q[0] * over[0]}, {0}};
    float down[3];
    hk_nf_quat_rotate(q, (float[]){0, 0, 1}, down);
    for (int i = 0; i < 3; i++) at.p[i] = f.from.p[i] + (f.speed[i] + 0.6f * down[i]) * t - (i == 1 ? 4.9f * t * t : 0);
    if (at.p[1] < m->head[1] - TO_THE_FLOOR) return;
    put(&at);
    part(1, 0, 1);
    ammunition(&m->reload);
}

// ---- What comes next, for a player who has not done it often

// A to Z as strokes: how wide, and lines of points, each two hexadecimal digits: 0 to F to the right and up. All are 15 high.
static const struct { uint8_t wide; const char *lines; } LETTERS[26] = {
    {10, "005FA0 2585"}, {9, "000F5F7E8C8B795808 5887959381" "6000"}, {10, "AC8E6F4F2E1C0A051321406081A3"}, {10, "000F5F8E9CAAA593815000"},
    {8, "8F0F0080 0868"}, {8, "8F0F00 0868"}, {10, "AC8E6F4F2E1C0A051321406081A3A767"}, {10, "0F00 AFA0 08A8"},
    {0, "0F00"}, {7, "7F746140301104"}, {9, "0F00 9F05 3890"}, {8, "0F0080"},
    {12, "000F65CFC0"}, {10, "000FA0AF"}, {11, "4F7F9EACBAB5A39170402113050A1C2E4F"}, {9, "000F6F8E9C9A886707"},
    {12, "4F7F9EACBAB5A39170402113050A1C2E4F 65C0"}, {9, "000F6F8E9C9A886707 5790"}, {9, "9C8E6F3F1E0C0B1938678694938160301103"}, {10, "0FAF 5F50"},
    {10, "0F04122140608192A4AF"}, {10, "0F50AF"}, {14, "0F407CA0EF"}, {10, "0FA0 00AF"},
    {10, "0F57AF 5750"}, {9, "0F9F0090"},
};
#define ACROSS 0.80f // letters are this much narrower than high, by the table
#define STROKE 2.4f  // and their lines this thick, in fifteenths of the height
#define APART 5.6f   // from the last point of one to the first of the next
#define BLANK 7.5f

static float wide(const char *line) { // of one that is 1 high
    float all = -APART;
    for (; line && *line; line++) all += *line >= 'A' && *line <= 'Z' ? LETTERS[*line - 'A'].wide + APART : BLANK;
    return (all + STROKE) * ACROSS / 15;
}

// Four corners that face the reader.
static void flat(const float p[4][2], float z, paint c) {
    if (!room_for(4, 6)) return;
    uint32_t v[4];
    for (int i = 0; i < 4; i++) v[i] = vertex((vec){p[i][0], p[i][1], z}, (vec){0, 0, 1}, c);
    triangle(v[0], v[1], v[2]), triangle(v[0], v[2], v[3]);
}

static void stroke(float ax, float ay, float bx, float by, float thick, float z, paint c) {
    const float x = bx - ax, y = by - ay, far = hypotf(x, y), u = far > 0 ? x / far * thick / 2 : 0, v = far > 0 ? y / far * thick / 2 : thick / 2;
    const float e = 0.7f; // over its ends, so that a bend has no gap
    flat((const float[4][2]){{ax - e * u + v, ay - e * v - u}, {bx + e * u + v, by + e * v - u}, {bx + e * u - v, by + e * v + u}, {ax - e * u - v, ay - e * v + u}}, z, c);
}

static int digit(char c) { return c <= '9' ? c - '0' : c - 'A' + 10; }

static void write_line(const char *line, float high, float y, float z, paint c) { // y: its foot
    const float unit = high / 15, across = unit * ACROSS;
    float x = (-wide(line) / 2) * high + STROKE / 2 * across;
    for (; line && *line; line++) {
        if (*line < 'A' || *line > 'Z') {
            x += 1 * BLANK * across;
            continue;
        }
        const char *p = LETTERS[*line - 'A'].lines;
        const float way = across;
        for (; *p; p += *p == ' ')
            for (;; p += 2) {
                stroke(x + way * (float)digit(p[0]), y + unit * (float)digit(p[1]), x + way * (float)digit(p[2]), y + unit * (float)digit(p[3]), STROKE * unit, z, c);
                if (!p[4] || p[4] == ' ') { p += 4; break; }
            }
        x += way * (LETTERS[*line - 'A'].wide + APART);
    }
}

static void plate(float half_wide, float low, float high, float round, float z, paint c) { // a board with round corners
    enum { CORNER = 6 };
    if (!room_for(4 * CORNER + 1, 12 * CORNER)) return;
    const uint32_t middle = vertex((vec){0, (low + high) / 2, z}, (vec){0, 0, 1}, c);
    for (int i = 0; i < 4 * CORNER; i++) {
        const int corner = i / CORNER;
        const float a = (float)M_PI / 2 * ((float)corner + (float)(i % CORNER) / (CORNER - 1));
        const float x = corner == 0 || corner == 3 ? half_wide - round : round - half_wide, y = corner < 2 ? high - round : low + round;
        vertex((vec){x + round * cosf(a), y + round * sinf(a), z}, (vec){0, 0, 1}, c);
    }
    for (uint32_t i = 0; i < 4 * CORNER; i++) triangle(middle, middle + 1 + i, middle + 1 + (i + 1) % (4 * CORNER));
}

// The words stand before the eyes wherever these look, a little over the middle, upright. They wait for a head that turns away and
// then come after it: nailed to it they would shake with it.
#define WORDS_AWAY 1.0f
#define WORDS_UP 0.21f    // radians over where the eyes look
#define WORDS_WAIT 0.16f  // how far these may look elsewhere before the words come after,
#define WORDS_THERE 0.02f // and how near they have to be to rest
#define WORDS_LOST 0.8f   // farther than this they are there at once
#define WORDS_LAG 0.12f   // seconds
#define WORDS_STEEP 1.3f

static void before_the_eyes(const scene_moment *m) {
    static struct { float yaw, pitch; int64_t at; bool comes; } w;
    float ahead[3], up[3];
    hk_nf_quat_rotate(m->turn, (float[]){0, 0, -1}, ahead);
    hk_nf_quat_rotate(m->turn, (float[]){0, 1, 0}, up);
    // Straight down or up, where the top of the head points says which way the face is.
    const float *way = fabsf(ahead[1]) < 0.8f ? ahead : up, back = ahead[1] < 0.8f ? -1 : 1;
    const float yaw = (float)atan2(back * way[0], back * way[2]);
    float pitch = (float)asin(fmaxf(-1, fminf(1, ahead[1]))) + WORDS_UP;
    pitch = fmaxf(-WORDS_STEEP, fminf(WORDS_STEEP, pitch));
    const float passed = (float)(m->now - w.at) / 1e9f, turned = yaw - w.yaw;
    const float to_side = turned - 2 * (float)M_PI * roundf(turned / (2 * (float)M_PI)), to_top = pitch - w.pitch, off = hypotf(to_side * cosf(pitch), to_top);
    if (!w.at || passed < 0 || passed > 0.5f || !(off < WORDS_LOST)) {
        w.yaw = yaw, w.pitch = pitch, w.comes = false;
    } else {
        w.comes = off > WORDS_WAIT || (w.comes && off > WORDS_THERE);
        const float part = w.comes ? 1 - expf(-passed / WORDS_LAG) : 0;
        w.yaw += part * to_side, w.pitch += part * to_top;
    }
    w.at = m->now;
    const float cy = cosf(w.yaw), sy = sinf(w.yaw), cp = cosf(w.pitch), sp = sinf(w.pitch);
    float *x = place, *y = place + 4, *z = place + 8, *p = place + 12; // z faces the reader
    memset(place, 0, sizeof place);
    z[0] = sy * cp, z[1] = -sp, z[2] = cy * cp;
    x[0] = cy, x[2] = -sy;
    y[0] = sy * sp, y[1] = cp, y[2] = cy * sp;
    for (int i = 0; i < 3; i++) p[i] = m->head[i] - WORDS_AWAY * z[i];
    place[15] = 1;
}

static void two_lines(const scene_moment *m, const char *what, const char *how) {
    before_the_eyes(m);
    static const float WHAT = 0.040f, HOW = 0.033f, EDGE = 0.026f, BETWEEN = 0.022f; // metres at WORDS_AWAY: over two degrees
    const float half = fmaxf(wide(what) * WHAT, wide(how) * HOW) / 2 + EDGE, all = 2 * EDGE + WHAT + BETWEEN + HOW;
    part(0.96f, 1, 1);
    to->parts[to->count - 1].front = true; // a hand, or the pouch below, would hide what it is about
    plate(half, -all / 2, all / 2, 0.020f, -0.004f, (paint){0.004f, 0.005f, 0.008f});
    part(1, 1, 1);
    to->parts[to->count - 1].front = true;
    write_line(what, WHAT, all / 2 - EDGE - WHAT, 0, (paint){1, 1, 1});
    write_line(how, HOW, -all / 2 + EDGE, 0, (paint){1, 0.72f, 0.10f});
}

#define MISSED_NS 3000000000
static void sign(const scene_moment *m) {
    const hands_reload_state *r = &m->reload;
    const bool left = r->left_handed, magazine = r->kind == WEAPON_MAGAZINE;
    const char *what = NULL, *how = NULL;
    if (r->step == RELOAD_OPEN) {
        what = r->missed && m->now - r->missed < MISSED_NS ? "NOT THERE" : magazine ? "GRAB A MAGAZINE" : "GRAB ROUNDS";
        how = r->pouch == POUCH_AT_FRONT ? "SQUEEZE AT YOUR BELT" : r->pouch == POUCH_AT_BOTH ? "SQUEEZE AT HIP OR BELT" : left ? "SQUEEZE AT RIGHT HIP" : "SQUEEZE AT LEFT HIP";
    } else if (r->step == RELOAD_REST && r->full && m->now - r->full < MISSED_NS && m->now >= r->full) {
        // The hand closed at the pouch of a gun that needs nothing: one who meant to pick something up is told where to reach.
        what = "THE GUN IS FULL", how = "REACH IN FRONT TO PICK UP";
    } else if (r->step == RELOAD_CARRY) {
        const hk_pose *gun_hand = &m->hand[left ? 0 : 1];
        what = "LOAD THE GUN";
        how = m->seen[left ? 0 : 1] && !scene_in_view(m, scene_place(AT_THE_OPENING, gun_hand).p) ? "LOOK AT YOUR GUN" : magazine ? "PUSH IT UP INTO THE GRIP" : "BRING IT TO THE RING";
    } else if (r->step == RELOAD_SEATED && !magazine) {
        what = "CLOSE THE GUN", how = left ? "PRESS X" : "PRESS A";
    } else if (r->step == RELOAD_SEATED) {
        const bool short_of = r->slipped && m->now - r->slipped < MISSED_NS;
        what = r->back ? "LET GO" : r->pulling ? "PULL IT BACK" : short_of ? "NOT FAR ENOUGH" : r->on_slide ? "GRAB THE SLIDE" : "PULL THE SLIDE BACK";
        how = r->back ? "IT SNAPS FORWARD" : r->pulling ? "UNTIL IT CLICKS" : short_of ? "GRAB IT AND PULL AGAIN" : r->on_slide ? "SQUEEZE THE GRIP" : left ? "RIGHT HAND OVER THE TOP" : "LEFT HAND OVER THE TOP";
    }
    if (!what) return;
    two_lines(m, what, how);
}

// Dots on their way from the free hand to where it is to go.
static void trail(const scene_moment *m, const float from[3], const float at[3]) {
    enum { DOTS = 7 };
    float way[3], far = 0;
    for (int i = 0; i < 3; i++) way[i] = at[i] - from[i], far += way[i] * way[i];
    far = sqrtf(far);
    if (!(far > 0.12f)) return;
    memset(place, 0, sizeof place);
    place[0] = place[5] = place[10] = place[15] = 1;
    part(1, 1, 1);
    const float moved = (float)(m->now % 900000000) / 900000000.0f;
    for (int i = 0; i < DOTS; i++) {
        const float t = ((float)i + moved) / DOTS;
        if (t * far < 0.05f) continue; // inside the hand
        const vec p = {from[0] + t * way[0], from[1] + t * way[1], from[2] + t * way[2]};
        const float s = 0.0035f + 0.0025f * t;
        box((vec){p.x - s, p.y - s, p.z - s}, (vec){p.x + s, p.y + s, p.z + s}, LIT);
    }
}

static bool guided(const hands_reload_state *r) { return r->guided && r->mode == RELOAD_FULL; }

static void guide(const scene_moment *m, const hk_pose *held, const hk_pose *gun_hand) {
    const hands_reload_state *r = &m->reload;
    if (!guided(r)) return;
    float at[3];
    if (r->step == RELOAD_OPEN && !r->in_pouch) nearer_pouch(m, held->p, at), trail(m, held->p, at);
    else if (r->step == RELOAD_CARRY) trail(m, held->p, scene_place(AT_THE_OPENING, gun_hand).p);
    else if (r->step == RELOAD_SEATED && r->kind == WEAPON_MAGAZINE && !r->pulling && !r->on_slide) trail(m, held->p, scene_place(ON_THE_SLIDE, gun_hand).p);
}

bool scene_in_view(const scene_moment *m, const float p[3]) {
    if (!(m->tangent > 0)) return true;
    const float from[3] = {p[0] - m->head[0], p[1] - m->head[1], p[2] - m->head[2]};
    float at[3];
    hk_nf_quat_rotate((const float[4]){-m->turn[0], -m->turn[1], -m->turn[2], m->turn[3]}, from, at);
    return at[2] < 0 && fabsf(at[1]) < -at[2] * m->tangent && fabsf(at[0]) < -at[2] * m->tangent * m->shape;
}

// A magazine that anybody can see through, on its way up into the gun, over and over.
#define SHOWS_THE_WAY 0.13f // metres
static void shows_where(const scene_moment *m, const hk_pose *gun_hand) {
    const float t = (float)(m->now % 1200000000) / 1200000000.0f, up = fminf(t / 0.7f, 1);
    hk_pose in = scene_place(AT_THE_OPENING, gun_hand);
    float down[3];
    hk_nf_quat_rotate(in.q, (float[]){0, 0, 1}, down);
    for (int i = 0; i < 3; i++) in.p[i] += (SHOWS_THE_WAY * (1 - up) - 0.029f) * down[i];
    put(&in);
    part(0.55f, 1, 1);
    ghost(LIT, false);
}

static void things(const scene_moment *m, scene *out) {
#ifdef TEST_BAR // 20 cm across, for the tests
    put(&(hk_pose){{0, 0, 0, 1}, {0, 1.4f, -0.5f}});
    part(1, 1, 1);
    box((vec){-0.1f, -0.005f, -0.005f}, (vec){0.1f, 0.005f, 0.005f}, LIT);
    return;
#endif
    const hands_reload_state *r = &m->reload;
    const int gun_side = r->left_handed ? 0 : 1, free_side = !gun_side;
    const bool fresh = r->when && m->now - r->when < STALE_NS;
    const bool armed = fresh && r->armed && m->seen[gun_side], served = fresh && r->serves;
    const int64_t since = m->now - r->went_in;
    const bool glides = armed && r->went_in && since >= 0 && since < GLIDE_NS && m->seen[free_side];
    const bool carried = served && m->seen[free_side] && (r->step == RELOAD_CARRY );
    const hk_pose *held = &m->hand[free_side], *gun_hand = &m->hand[gun_side];

    // The hand that carries closes around what it holds, squeezed or not.
    for (int i = 0; i < 2; i++) {
        if (!m->seen[i] || m->show != SHOW_ALL) continue;
        const float squeeze = fminf(fmaxf(m->squeeze[i], 0), 1), trigger = fminf(fmaxf(m->trigger[i], 0), 1);
        const bool holds = armed && i == gun_side, takes = carried && i == free_side;
        hand(m, i, holds ? 1 : takes ? 0.9f : RELAXED + (1 - RELAXED) * squeeze,
             holds ? 0.7f + 0.3f * trigger : takes ? 0.9f : RELAXED + (1 - RELAXED) * trigger);
    }
    if ((out->carries = carried)) memcpy(out->carried_at, held->p, sizeof out->carried_at);
    if (carried) {
        behind(m, free_side); // first, so that the depth of the fingers is there
        put_at(IN_THE_FIST, held);
        part(1, m->tangent > 0 ? 0.35f : 0, 1); // the game's picture may be a dark street, and the magazine is to be found in it
        ammunition(r);
        if (m->behind[free_side] && r->kind == WEAPON_MAGAZINE) { // a closed fist hides all but its ends
            part(0.40f, 1, 1);
            to->parts[to->count - 1].front = true;
            ghost(LIT, true);
        }
    }
    falling(m, gun_hand, armed && m->reload.kind == WEAPON_MAGAZINE);
    if (!armed) return;

    const bool loaded = !(r->step == RELOAD_OPEN || r->step == RELOAD_CARRY || glides);
    float pulled = 0;
    const int64_t ran = m->now - r->slid;
    const bool snaps = r->slid && ran >= 0 && ran < SNAP_SEEN_NS && r->step == RELOAD_REST && r->kind == WEAPON_MAGAZINE;
    if (snaps) {
        pulled = PULL * fmaxf(0, 1 - (float)ran / SNAP_NS); // let go: it runs forward by itself
    } else if (r->pulling && m->seen[free_side]) { // along the barrel, as reload.c measures it
        float back[3];
        hk_nf_quat_rotate(gun_hand->q, (float[]){0, 1, 0}, back);
        for (int i = 0; i < 3; i++) pulled += (held->p[i] - gun_hand->p[i]) * back[i];
        pulled = fminf(fmaxf(pulled - r->pulled_from, 0), PULL);
    }
    if (m->show == SHOW_ALL) gun(r, gun_hand, loaded, pulled, snaps);
    else if (!glides) mark(r, gun_hand, pulled, snaps);

    if (glides) {
        hk_pose in_gun = scene_place(AT_THE_OPENING, gun_hand);
        float down[3];
        hk_nf_quat_rotate(in_gun.q, (float[]){0, 0, 1}, down);
        for (int i = 0; i < 3; i++) in_gun.p[i] += (r->kind == WEAPON_MAGAZINE ? -0.029f : HIGHER + 0.030f) * down[i];
        const hk_pose from = scene_place(IN_THE_FIST, held), now = between(&from, &in_gun, (float)since / GLIDE_NS);
        put(&now);
        part(1, 0, 1);
        ammunition(r);
    }
    const bool bare = m->show != SHOW_ALL; // no gun: something else says where the ammunition goes until it is there
    if (carried && bare && r->kind == WEAPON_MAGAZINE && r->mode == RELOAD_FULL) {
        shows_where(m, gun_hand);
    } else if (carried || (bare && glides)) {
        put_at(AT_THE_OPENING, gun_hand);
        part(1, 0.85f, 1);
        ring((vec){0, 0, 0.012f}, 0.045f, 0.0040f, LIT);
    }
    if (r->step == RELOAD_SEATED && r->kind == WEAPON_MAGAZINE && !(bare && glides)) { // pull it back to here
        put_at(ON_THE_SLIDE, gun_hand);
        part(0.35f, 1, 1);
        box((vec){-0.0150f, 0.046f, -0.022f}, (vec){0.0150f, 0.046f + PULL, 0.024f}, slide_paint(r));
        takes_hold(m, gun_hand, pulled);
    }
    if (served && m->seen[free_side] && r->spare > 0) {
        // With two pouches the one at the hip has the larger half.
        const int n = magazines(r), two = has_pouch(r, false) && has_pouch(r, true), at_front = two ? n / 2 : n;
        if (has_pouch(r, false)) pouch(m, false, two ? n - at_front : n);
        if (has_pouch(r, true)) pouch(m, true, at_front);
    }
    if (served && m->seen[free_side]) guide(m, held, gun_hand);
}

void scene_build(const scene_moment *m, scene *out) {
    to = out;
    to->vertex_count = to->index_count = 0;
    to->count = 0;
    to->full = false;
    to->carries = false;
    if (m->show != SHOW_WORDS) things(m, out);
#ifndef TEST_BAR
    if (m->click.wheel || m->click.dpad) { // instead of the reload's words
        if (m->click.wheel) two_lines(m, "POINT WITH THE STICK", "PRESS A TO TAKE THE WEAPON");
        else two_lines(m, "LEFT STICK IS THE DPAD", "CLICK RIGHT STICK TO WALK");
        return;
    }
    const hands_reload_state *r = &m->reload; // the words need no hand
    // The words of the full reload; and at rest, in either way of reloading, where to reach to pick something up.
    if (r->when && m->now - r->when < STALE_NS && r->armed && r->serves && (guided(r) || (r->guided && r->step == RELOAD_REST))) sign(m);
#endif
}

// Skins it as it is drawn: a damaged file can still be one that can be read.
bool scene_glove_fits(const hk_hand_asset *glove, int side, scene *room) {
    if (glove->nv >= 6000 || glove->ni >= 35000) return false;
    for (int closed = 0; closed < 2; closed++) {
        scene_moment m = {.show = SHOW_ALL, .glove = {glove, glove}};
        m.seen[side] = true;
        m.hand[side].q[3] = 1;
        m.squeeze[side] = m.trigger[side] = (float)closed;
        scene_build(&m, room);
        for (uint32_t i = 0; i < room->vertex_count; i++)
            for (int k = 0; k < 3; k++)
                if (!(fabsf(room->vertices[i].p[k]) < GLOVE_REACH)) return false;
    }
    return true;
}
