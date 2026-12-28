// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// In first person both eyes get one picture, the game's, and what belongs to the hands in it can only be right in it: drawn for that
// picture's moment, from its place, and shown for exactly as long as it is. So it is painted into it, the way the crosshair is,
// before the headset gets it. A layer of its own would go another way to the eyes than the picture does, and need not
// stay in step with it.
//
// The same light, see-through order and depth as shaders/hands.frag and draw.c have, with four samples a pixel.
#define _GNU_SOURCE
#include "paint.h"
#include "controllers.h"
#include "module.h"

#include "hk_nearfield.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NEAR 0.03f  // metres
#define BAND 32     // rows at a time: so much is kept of what is under way
#define SAMPLES 4
#define FRONT 1000.0f // nearer than all that is not in front
#define WIDEST 8192u

static const float ACROSS[SAMPLES] = {0.375f, 0.875f, 0.125f, 0.625f}, DOWN[SAMPLES] = {0.125f, 0.375f, 0.625f, 0.875f};

typedef float v4 __attribute__((vector_size(16)));
typedef int i4 __attribute__((vector_size(16)));
typedef struct { float x, y, near; v4 light; } corner; // of the picture, in pixels; near: 1 over the distance; light: times near
typedef struct { corner c[3]; int part; float top, bottom; } face;

static struct {
    face *faces;
    int count, room;
    v4 *near, *light; // of the band's pixels: one for the four samples; one for each of them, multiplied by its alpha
    uint8_t *touched; // the pixels that hold anything
    uint32_t wide;
    bool tables;
    float linear[256];
    uint8_t coded[65536];
} p;

static bool ready(uint32_t width) {
    if (!p.faces) p.room = SCENE_INDICES / 3 * 2, p.faces = aligned_alloc(16, (size_t)p.room * sizeof *p.faces);
    if (p.wide < width) {
        const size_t pixels = (size_t)width * BAND;
        free(p.near), free(p.light), free(p.touched);
        p.near = aligned_alloc(16, pixels * sizeof *p.near);
        p.light = aligned_alloc(16, pixels * SAMPLES * sizeof *p.light);
        p.touched = malloc(pixels);
        p.wide = p.near && p.light && p.touched ? width : 0;
    }
    if (!p.tables) {
        for (int i = 0; i < 256; i++) {
            const float c = (float)i / 255;
            p.linear[i] = c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
        }
        for (int i = 0; i < 65536; i++) {
            const float l = (float)i / 65535;
            p.coded[i] = (uint8_t)lroundf(255 * (l <= 0.0031308f ? 12.92f * l : 1.055f * powf(l, 1 / 2.4f) - 0.055f));
        }
        p.tables = true;
    }
    return p.faces && p.wide >= width;
}

// ---- From the room to the picture

typedef struct { float at[3]; v4 light; } point; // at: from the eye, x right, y up, z back

// shaders/hands.frag, but once for a corner: between those the light hardly bends.
static v4 shade(const hk_vertex *v, const float eye[3], const scene_part *part) {
    float to_eye[3], n[3], far = 0, long2 = 0, facing = 0;
    for (int i = 0; i < 3; i++) to_eye[i] = eye[i] - v->p[i], far += to_eye[i] * to_eye[i], long2 += v->n[i] * v->n[i];
    far = sqrtf(far), long2 = sqrtf(long2);
    for (int i = 0; i < 3; i++) n[i] = v->n[i] / (long2 > 0 ? long2 : 1), facing += n[i] * to_eye[i] / (far > 0 ? far : 1);
    const float side = facing < 0 ? -1 : 1, above = side * (n[0] * 0.30f + n[1] * 0.87f + n[2] * 0.39f);
    facing *= side;
    const float light = 0.22f + 0.50f * fmaxf(above, 0) + 0.38f * facing, dull = 1 - part->glow, thin = 1 - facing, edge = 0.30f * thin * thin * thin;
    static const float PALE[3] = {0.55f, 0.75f, 1.0f};
    v4 out = {0, 0, 0, part->alpha};
    for (int i = 0; i < 3; i++) out[i] = fminf(fmaxf(v->c[i] * part->gain * (light * dull + part->glow) + dull * edge * PALE[i], 0), 1) * part->alpha;
    return out;
}

static point halfway(const point *a, const point *b) { // where the edge goes through the near plane
    const float t = (-NEAR - a->at[2]) / (b->at[2] - a->at[2]);
    point c = {.light = a->light + t * (b->light - a->light)};
    for (int i = 0; i < 3; i++) c.at[i] = a->at[i] + t * (b->at[i] - a->at[i]);
    return c;
}

static void add_face(const point *a, const point *b, const point *c, int part, bool flat, float by, float width, float height) {
    if (p.count == p.room) return;
    face *f = &p.faces[p.count];
    const point *const three[3] = {a, b, c};
    f->part = part, f->top = INFINITY, f->bottom = -INFINITY;
    float left = INFINITY, right = -INFINITY;
    for (int i = 0; i < 3; i++) {
        corner *to = &f->c[i];
        to->near = 1 / -three[i]->at[2];
        to->x = width / 2 + three[i]->at[0] * to->near * by, to->y = height / 2 - three[i]->at[1] * to->near * by;
        to->light = three[i]->light * to->near;
        if (!isfinite(to->x + to->y)) return;
        f->top = fminf(f->top, to->y), f->bottom = fmaxf(f->bottom, to->y), left = fminf(left, to->x), right = fmaxf(right, to->x);
    }
    if (!(f->bottom > 0 && f->top < height && right > 0 && left < width)) return;
    const corner *q = f->c; // all but the words are closed bodies: the far side of one is behind its near side
    if (flat || (q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[2].x - q[0].x) * (q[1].y - q[0].y) < 0) p.count++;
}

static void project(const scene *s, const hk_pose *eye, float tangent, float width, float height) {
    const float back[4] = {-eye->q[0], -eye->q[1], -eye->q[2], eye->q[3]}, by = height / 2 / tangent;
    p.count = 0;
    for (int n = 0; n < s->count; n++) {
        const scene_part *part = &s->parts[n];
        for (uint32_t i = 0; i + 2 < part->indices; i += 3) {
            point in[3], out[4];
            int kept = 0;
            for (int k = 0; k < 3; k++) {
                const hk_vertex *v = &s->vertices[part->first_vertex + s->indices[part->first_index + i + (uint32_t)k]];
                const float from[3] = {v->p[0] - eye->p[0], v->p[1] - eye->p[1], v->p[2] - eye->p[2]};
                hk_nf_quat_rotate(back, from, in[k].at);
                in[k].light = part->hides ? (v4){0} : shade(v, eye->p, part);
            }
            for (int k = 0; k < 3; k++) {
                const point *a = &in[k], *b = &in[(k + 1) % 3];
                const bool seen = a->at[2] < -NEAR;
                if (seen) out[kept++] = *a;
                if (seen != (b->at[2] < -NEAR)) out[kept++] = seen ? halfway(a, b) : halfway(b, a); // one edge, one place, whoever asks
            }
            for (int k = 2; k < kept; k++) add_face(&out[0], &out[k - 1], &out[k], n, part->front, by, width, height);
        }
    }
}

// ---- One face

// Where a line across the picture enters and leaves. Two faces that share an edge get the same number for it.
static bool across(const face *f, float y, float *from, float *to) {
    *from = INFINITY, *to = -INFINITY;
    for (int i = 0; i < 3; i++) {
        const corner *a = &f->c[i], *b = &f->c[(i + 1) % 3];
        if (a->y > b->y || (a->y == b->y && a->x > b->x)) { const corner *t = a; a = b, b = t; }
        if (!(y >= a->y && y < b->y)) continue;
        const float x = a->x + (y - a->y) / (b->y - a->y) * (b->x - a->x);
        if (x < *from) *from = x;
        if (x > *to) *to = x;
    }
    return *from < *to;
}

static int within(float v, uint32_t most) { return v > 0 ? v < (float)most ? (int)v : (int)most : 0; }

static void fill(const face *f, const scene_part *part, bool depth_only, int first, int last, uint32_t width) {
    const corner *a = &f->c[0], *b = &f->c[1], *c = &f->c[2];
    const float bx = b->x - a->x, by = b->y - a->y, cx = c->x - a->x, cy = c->y - a->y, area = bx * cy - cx * by;
    if (!(fabsf(area) > 1e-9f)) return;
    // What is even over the picture: a value at `a`, and how much more it is a pixel further to the right and further down.
    const float n_x = ((b->near - a->near) * cy - (c->near - a->near) * by) / area, n_y = ((c->near - a->near) * bx - (b->near - a->near) * cx) / area;
    const v4 l_x = ((b->light - a->light) * cy - (c->light - a->light) * by) / area, l_y = ((c->light - a->light) * bx - (b->light - a->light) * cx) / area;
    const float bias = part->front ? FRONT : 0, through = 1 - part->alpha;
    const v4 most_light = {part->alpha, part->alpha, part->alpha, part->alpha};
    const v4 right = {ACROSS[0], ACROSS[1], ACROSS[2], ACROSS[3]}, down = {DOWN[0], DOWN[1], DOWN[2], DOWN[3]};
    const int top = within(f->top, (uint32_t)last), bottom = within(ceilf(f->bottom), (uint32_t)last);
    for (int y = top > first ? top : first; y < bottom; y++) {
        i4 from = {0}, to = {0};
        int least = (int)width, most = 0;
        for (int k = 0; k < SAMPLES; k++) {
            float enters, leaves;
            if (!across(f, (float)y + DOWN[k], &enters, &leaves)) continue;
            from[k] = within(ceilf(enters - ACROSS[k]), width), to[k] = within(ceilf(leaves - ACROSS[k]), width);
            if (from[k] < to[k]) least = from[k] < least ? from[k] : least, most = to[k] > most ? to[k] : most;
        }
        const size_t row = (size_t)(y - first) * width;
        const v4 n_row = a->near + ((float)y + down - a->y) * n_y + (right - a->x) * n_x + bias;
        for (int x = least; x < most; x++) {
            v4 *near = &p.near[row + (size_t)x], *light = &p.light[(row + (size_t)x) * SAMPLES];
            if (!p.touched[row + (size_t)x]) p.touched[row + (size_t)x] = 1, *near = (v4){0}, memset(light, 0, SAMPLES * sizeof *light);
            const v4 n = n_row + (float)x * n_x;
            const i4 hits = (x >= from) & (x < to) & (n >= *near);
            const int which = __builtin_ia32_movmskps((v4)hits);
            if (!which) continue;
            *near = (v4)((hits & (i4)n) | (~hits & (i4)*near));
            if (depth_only) continue;
            const int one = __builtin_ctz((unsigned)which); // the light of a pixel is that of its first sample in here
            v4 lit = (a->light + ((float)x + ACROSS[one] - a->x) * l_x + ((float)y + DOWN[one] - a->y) * l_y) / (n[one] - bias);
            lit = __builtin_ia32_minps(__builtin_ia32_maxps(lit, (v4){0}), most_light);
            for (int k = 0; k < SAMPLES; k++) if (which >> k & 1) light[k] = lit + light[k] * through;
        }
    }
}

void paint_scene(const scene *s, const hk_pose *eye, float tangent, uint8_t *rgba, uint32_t width, uint32_t height) {
    if (!(tangent > 0) || !width || !height || width > WIDEST || height > WIDEST || !ready(width)) return;
    project(s, eye, tangent, (float)width, (float)height);
    float top = INFINITY, bottom = 0;
    for (int i = 0; i < p.count; i++) top = fminf(top, p.faces[i].top), bottom = fmaxf(bottom, p.faces[i].bottom);
    const int end = within(ceilf(bottom), height);
    for (int first = within(top, height); first < end; first += BAND) {
        const int last = first + BAND < end ? first + BAND : end;
        memset(p.touched, 0, (size_t)(last - first) * width); // most of the picture has nothing of this in it
        int i = 0;
        for (int n = 0; n < s->count; n++) { // in their order. What is see-through leaves its nearest surface first, and is seen through once
            const scene_part *part = &s->parts[n];
            int next = i;
            while (next < p.count && p.faces[next].part == n) next++;
            for (int pass = part->hides || part->alpha < 1 ? 0 : 1; pass < (part->hides ? 1 : 2); pass++)
                for (int k = i; k < next; k++)
                    if (p.faces[k].top < (float)last && p.faces[k].bottom > (float)first) fill(&p.faces[k], part, !pass, first, last, width);
            i = next;
        }
        for (int y = first; y < last; y++) {
            const size_t start = (size_t)(y - first) * width;
            for (uint32_t x = 0; x < width; x++) {
                if (!p.touched[start + x]) continue;
                const v4 *light = &p.light[(start + x) * SAMPLES], c = (light[0] + light[1] + light[2] + light[3]) / SAMPLES;
                uint8_t *to = rgba + ((size_t)y * width + x) * 4;
                if (!(c[3] > 0)) continue;
                for (int j = 0; j < 3; j++) to[j] = p.coded[(int)(fminf(c[j] + p.linear[to[j]] * fmaxf(1 - c[3], 0), 1) * 65535 + 0.5f)];
            }
        }
    }
}

// ---- What there is to show

static int64_t now_ns(void) {
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

// For whoever looks for a fault: where the module's folder has one named `pictures`, a reload leaves there what the headset was given,
// at half the size. They show the game, and stay on this machine. Nothing makes that folder.
#define KEPT_MOST 60
#define KEPT_EVERY 700000000
static void keep(const hands_reload_state *r, const uint8_t *rgba, uint32_t width, uint32_t height, int64_t now) {
    static struct { int count; int64_t at; int step; } k;
    if (r->step == RELOAD_REST || !r->armed || k.count >= KEPT_MOST || ((int)r->step == k.step && now - k.at < KEPT_EVERY)) return;
    char path[4200];
    snprintf(path, sizeof path, "%.*s/pictures/%lld-%02d-step%d.ppm", (int)host->mod_dir.len, (const char *)host->mod_dir.data, (long long)(now / 1000000000), k.count, (int)r->step);
    FILE *f = fopen(path, "wb");
    k.at = now, k.step = (int)r->step;
    if (!f) { k.count = KEPT_MOST; return; }
    const uint32_t w = width / 2, h = height / 2;
    uint8_t *row = malloc((size_t)w * 3);
    fprintf(f, "P6 %u %u 255\n", w, h);
    for (uint32_t y = 0; row && y < h; y++) {
        for (uint32_t x = 0; x < w; x++) memcpy(row + (size_t)x * 3, rgba + ((size_t)(2 * y) * width + 2 * x) * 4, 3);
        fwrite(row, 3, w, f);
    }
    free(row);
    fclose(f);
    if (!k.count++) say(PENGVIN_LOG_INFO, "reload: pictures of it are kept in the module's folder");
}

bool paint_things(const game_picture *g, uint8_t *rgba, uint32_t width, uint32_t height) {
    static scene all;
    static hands_reload_state reload;
    static hand_shape shape[2];
    const hands_show show = hands_wanted();
    if ((show != SHOW_RELOAD && show != SHOW_WORDS)) return false; // drawn hands are more than belongs in this picture
    if (!all.vertices) all.vertices = malloc(SCENE_VERTICES * sizeof *all.vertices);
    if (!all.indices) all.indices = malloc(SCENE_INDICES * sizeof *all.indices);
    if (!all.vertices || !all.indices) return false;

    scene_moment m = {.show = show, .click = hands_see_click(), .now = now_ns(), .tangent = g->tangent, .shape = (float)width / (float)height};
    memcpy(m.head, g->eye, sizeof m.head), memcpy(m.turn, g->eye + 3, sizeof m.turn);
    reload_view view = {0};
    controllers_see(&view);
    for (int i = 0; i < 2; i++) {
        const float *h = g->hand[i];
        const reload_hand *now = &view.hand[i];
        if (g->which >> i & 1) { // where the character's hand is in this picture
            m.hand[i] = (hk_pose){{h[3], h[4], h[5], h[6]}, {g->eye[0] + h[0], g->eye[1] + h[1], g->eye[2] + h[2]}};
            m.seen[i] = true;
            if (own_hands_shape(i, &shape[i])) m.behind[i] = &shape[i];
        } else if (now->held && sound(now->at, now->way)) { // the character does something else with it: where the player's is
            m.hand[i] = (hk_pose){{now->way.x, now->way.y, now->way.z, now->way.w}, {now->at.x, now->at.y, now->at.z}};
            m.seen[i] = true;
        }
    }
    hands_see_reload(&reload);
    m.reload = reload;
    scene_build(&m, &all);
    const hk_pose eye = {{g->eye[3], g->eye[4], g->eye[5], g->eye[6]}, {g->eye[0], g->eye[1], g->eye[2]}};
    paint_scene(&all, &eye, g->tangent, rgba, width, height);
    keep(&reload, rgba, width, height, m.now);
    if (all.carries) hands_carry_drawn(scene_in_view(&m, all.carried_at), g->which >> reload.left_handed & 1);
    return true;
}
