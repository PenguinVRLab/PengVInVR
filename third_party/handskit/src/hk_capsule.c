/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_capsule.c — the capsule hand. The trigonometry table
 * is computed per call: no static state. */
#pragma STDC FP_CONTRACT OFF
#include <math.h>
#include <string.h>

#include "hk_capsule.h"
#include "hk_joints.h"
#include "hk_mat.h"

static int joint_drawn(const hk_joint_loc *j)
{
    int all = 0;
    return j->valid || all;
}

static float joint_radius(const hk_joint_loc *j)
{
    return j->radius;
}

static hk_capsule cap(const float *a, const float *b, float ra, float rb)
{
    hk_capsule c;
    memcpy(c.a, a, sizeof(c.a));
    memcpy(c.b, b, sizeof(c.b));
    c.ra = ra;
    c.rb = rb;
    return c;
}

uint32_t hk_capsules(const hk_hand_joints *h, hk_capsule *out)
{
    hk_bone bones[HK_BONES];
    uint32_t n = 0, b, k;
    if (!h->active) {
        return 0;
    }
    memcpy(bones, hk_bones(), sizeof(bones));
    for (b = 0; b < HK_BONES; b++) {
        const hk_joint_loc *ja = &h->j[bones[b].from];
        const hk_joint_loc *jb = &h->j[bones[b].to];
        if (!joint_drawn(ja) || !joint_drawn(jb)) {
            continue;
        }
        out[n++] = cap(ja->pose.p, jb->pose.p, joint_radius(ja), joint_radius(jb));
    }
    for (k = 0; k < HK_JOINTS; k++) {
        const hk_joint_loc *j = &h->j[k];
        if (!joint_drawn(j)) {
            continue;
        }
        out[n++] = cap(j->pose.p, j->pose.p, joint_radius(j), joint_radius(j));
    }
    return n;
}

int hk_layer_needed(const hk_hand_joints h[2])
{
    int k;
    uint32_t j;
    for (k = 0; k < 2; k++) {
        if (!h[k].active) {
            continue;
        }
        for (j = 0; j < HK_JOINTS; j++) {
            if (joint_drawn(&h[k].j[j])) {
                return 1;
            }
        }
    }
    return 0;
}

/* ---- mesh ---- */
typedef hk_cap_tables tabs;

static void tables(tabs *t, int sphere)
{
    uint32_t s, ring;
    for (s = 0; s <= HK_CAP_SEG; s++) {
        const float th = 2.0f * HK_PI_F * (float)s / (float)HK_CAP_SEG;
        t->ring_c[s] = cosf(th);
        t->ring_s[s] = sinf(th);
    }
    if (!sphere) {
        return;
    }
    for (ring = 0; ring <= HK_CAP_RINGS; ring++) {
        const float phi = HK_PI_F * (float)ring / (float)HK_CAP_RINGS;
        const float sp = sinf(phi), cp = cosf(phi);
        for (s = 0; s <= HK_CAP_SEG; s++) {
            float *n = t->sphere_n[ring * (HK_CAP_SEG + 1) + s];
            hk_v3_set(n, sp * t->ring_c[s], cp, sp * t->ring_s[s]);
        }
    }
}

void hk_cap_tables_init(hk_cap_tables *t)
{
    tables(t, 1);
}

/* the caller's tables, else computed into *own */
static const tabs *get_tables(const hk_mesh *m, tabs *own, int sphere)
{
    if (m->tables) {
        return m->tables;
    }
    tables(own, sphere);
    return own;
}

static int is_sphere(const hk_capsule *c)
{
    float d[3];
    hk_v3_sub(c->b, c->a, d);
    return sqrtf(hk_v3_dot(d, d)) < 1e-6f;
}

uint32_t hk_capsule_vertices(const hk_capsule *c)
{
    return is_sphere(c) ? (HK_CAP_RINGS + 1) * (HK_CAP_SEG + 1) : 2 * HK_CAP_SEG;
}

uint32_t hk_capsule_indices(const hk_capsule *c)
{
    return is_sphere(c) ? 6 * HK_CAP_RINGS * HK_CAP_SEG : 6 * HK_CAP_SEG;
}

static void put_vertex(hk_mesh *m, const float p[3], const float n_in[3])
{
    hk_mesh_vertex *v;
    float n[3];
    memcpy(n, n_in, sizeof(n));
    if (m->nv >= m->vcap) {
        m->overflow = 1;
        return;
    }
    v = &m->v[m->nv++];
    memcpy(v->p, p, sizeof(v->p));
    memcpy(v->n, n, sizeof(v->n));
}

/* counter-clockwise from outside */
static void put_tri(hk_mesh *m, uint32_t a, uint32_t b, uint32_t c)
{
    int swap = 0;
    if (m->ni + 3 > m->icap) {
        m->overflow = 1;
        return;
    }
    m->i[m->ni++] = a;
    m->i[m->ni++] = swap ? c : b;
    m->i[m->ni++] = swap ? b : c;
}

static void mesh_sphere(hk_mesh *m, const float c[3], float r)
{
    tabs own;
    const tabs *t = get_tables(m, &own, 1);
    const uint32_t base = m->nv;
    uint32_t k, ring, s;
    for (k = 0; k < (HK_CAP_RINGS + 1) * (HK_CAP_SEG + 1); k++) {
        float p[3];
        hk_v3_scale(t->sphere_n[k], r, p);
        hk_v3_add(c, p, p);
        put_vertex(m, p, t->sphere_n[k]);
    }
    /* y = cos(phi) up, x = sin(phi)cos(th), z = sin(phi)sin(th): with the ring below (ring+1) and the next segment
     * (s+1), (a, b+1, b) is counter-clockwise from outside. */
    for (ring = 0; ring < HK_CAP_RINGS; ring++) {
        for (s = 0; s < HK_CAP_SEG; s++) {
            const uint32_t a = base + ring * (HK_CAP_SEG + 1) + s;
            const uint32_t b = a + HK_CAP_SEG + 1;
            put_tri(m, a, b + 1, b);
            put_tri(m, a, a + 1, b + 1);
        }
    }
}

static void perp(const float v[3], float o[3])
{
    float a[3], x[3];
    if (fabsf(v[1]) < 0.9f) {
        hk_v3_set(a, 0.0f, 1.0f, 0.0f);
    } else {
        hk_v3_set(a, 1.0f, 0.0f, 0.0f);
    }
    hk_v3_cross(a, v, x);
    {
        /* A near-zero vector becomes +Y */
        const float l = sqrtf(hk_v3_dot(x, x));
        if (l > 1e-9f) {
            hk_v3_scale(x, 1.0f / l, o);
        } else {
            hk_v3_set(o, 0.0f, 1.0f, 0.0f);
        }
    }
}

static void norm_or_y(const float v[3], float o[3])
{
    const float l = sqrtf(hk_v3_dot(v, v));
    if (l > 1e-9f) {
        hk_v3_scale(v, 1.0f / l, o);
    } else {
        hk_v3_set(o, 0.0f, 1.0f, 0.0f);
    }
}

static void mesh_tube(hk_mesh *m, const hk_capsule *c)
{
    tabs own;
    const tabs *t;
    float ab[3], axis[3], u[3], w[3];
    float len, lean;
    const uint32_t base = m->nv;
    uint32_t s;
    hk_v3_sub(c->b, c->a, ab);
    len = sqrtf(hk_v3_dot(ab, ab));
    hk_v3_scale(ab, 1.0f / len, axis);
    perp(axis, u);
    hk_v3_cross(axis, u, w); /* u, w, axis right-handed */
    /* a tapered tube's normal leans against the taper: n = radial - axis * (rb - ra) / len */
    lean = (c->rb - c->ra) / len;
    t = get_tables(m, &own, 0);
    for (s = 0; s < HK_CAP_SEG; s++) {
        float radial[3], tmp[3], n[3], p[3];
        hk_v3_scale(u, t->ring_c[s], radial);
        hk_v3_scale(w, t->ring_s[s], tmp);
        hk_v3_add(radial, tmp, radial);
        hk_v3_scale(axis, lean, tmp);
        hk_v3_sub(radial, tmp, tmp);
        norm_or_y(tmp, n);
        hk_v3_scale(radial, c->ra, p);
        hk_v3_add(c->a, p, p);
        put_vertex(m, p, n);
        hk_v3_scale(radial, c->rb, p);
        hk_v3_add(c->b, p, p);
        put_vertex(m, p, n);
    }
    for (s = 0; s < HK_CAP_SEG; s++) {
        const uint32_t s1 = (s + 1) % HK_CAP_SEG;
        const uint32_t a0 = base + 2 * s, b0 = a0 + 1;
        const uint32_t a1 = base + 2 * s1, b1 = a1 + 1;
        put_tri(m, a0, a1, b1);
        put_tri(m, a0, b1, b0);
    }
}

void hk_mesh_capsule(hk_mesh *m, const hk_capsule *c)
{
    if (is_sphere(c)) {
        mesh_sphere(m, c->a, c->ra);
    } else {
        mesh_tube(m, c);
    }
}

uint32_t hk_mesh_hand(hk_mesh *m, const hk_hand_joints *h)
{
    hk_capsule caps[HK_MAX_CAPSULES];
    const uint32_t n = hk_capsules(h, caps);
    uint32_t k;
    for (k = 0; k < n; k++) {
        hk_mesh_capsule(m, &caps[k]);
    }
    return n;
}
