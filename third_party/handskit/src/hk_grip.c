/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_grip.c — the grip route. */
#pragma STDC FP_CONTRACT OFF
#include <math.h>
#include <string.h>

#include "hk_grip.h"
#include "hk_joints.h"
#include "hk_mat.h"
#include "hk_skin.h"

/* glove-v1.1: {flex, swing} degrees. */
#define HK_FIST(TS)                                                                                                  \
    { { { 0, 0 }, { 0, 0 },                                                                                          \
        { 19.0f, 20.75f * (TS) }, { 26.5f, 0 }, { 69.5f, 0 }, { 0, 0 },                                              \
        { 0.0f, 0 }, { 80.0f, 0 }, { 95.0f, 0 }, { 45.0f, 0 }, { 0, 0 },                                             \
        { 0.0f, 0 }, { 82.0f, 0 }, { 96.0f, 0 }, { 45.0f, 0 }, { 0, 0 },                                             \
        { 4.0f, 0 }, { 84.0f, 0 }, { 96.0f, 0 }, { 46.0f, 0 }, { 0, 0 },                                             \
        { 8.0f, 0 }, { 86.0f, 0 }, { 94.0f, 0 }, { 46.0f, 0 }, { 0, 0 } } }
#define HK_PINCH(TS)                                                                                                 \
    { { { 0, 0 }, { 0, 0 },                                                                                          \
        { 30.0f, 9.0f * (TS) }, { 20.0f, 0 }, { 35.75f, 0 }, { 0, 0 },                                               \
        { 0.0f, 0 }, { 42.0f, 0 }, { 52.0f, 0 }, { 28.0f, 0 }, { 0, 0 },                                             \
        { 0.0f, 0 }, { 22.0f, 0 }, { 30.0f, 0 }, { 16.0f, 0 }, { 0, 0 },                                             \
        { 2.0f, 0 }, { 30.0f, 0 }, { 36.0f, 0 }, { 18.0f, 0 }, { 0, 0 },                                             \
        { 4.0f, 0 }, { 38.0f, 0 }, { 40.0f, 0 }, { 20.0f, 0 }, { 0, 0 } } }

const hk_angles hk_glove_v1_1_fist[2] = { HK_FIST(-1.0f), HK_FIST(1.0f) };
const hk_angles hk_glove_v1_1_pinch[2] = { HK_PINCH(-1.0f), HK_PINCH(1.0f) };

void hk_angles_lerp(const hk_angles *a, const hk_angles *b, float t, hk_angles *out)
{
    int j, k;
    if (!isfinite(t)) {
        t = 0.0f;
    }
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    for (j = 0; j < HK_JOINTS; j++) {
        for (k = 0; k < 2; k++) {
            out->deg[j][k] = a->deg[j][k] + (b->deg[j][k] - a->deg[j][k]) * t;
        }
    }
}

static const float *rest_p(const hk_hand_asset *a, int j)
{
    return &a->rest[j][12];
}

/* The hand's back from the rest positions (across the knuckles x along the middle finger), signed per side, and the
 * thumbward direction (little -> index knuckle). */
static void hand_back(const hk_hand_asset *a, float back[3], float thumbward[3], float across[3])
{
    float along[3], c[3];
    hk_v3_sub(rest_p(a, HK_INDEX_PROXIMAL), rest_p(a, HK_LITTLE_PROXIMAL), across);
    hk_v3_sub(rest_p(a, HK_MIDDLE_PROXIMAL), rest_p(a, HK_WRIST), along);
    hk_v3_cross(across, along, c);
    hk_v3_norm(c, c);
    if (a->side == HK_RIGHT) {
        hk_v3_scale(c, -1.0f, back);
    } else {
        memcpy(back, c, sizeof(c));
    }
    hk_v3_norm(across, thumbward);
}

void hk_fk(const hk_hand_asset *a, const hk_angles *ang, float T[HK_JOINTS][16])
{
    const uint8_t *order = hk_joint_order();
    float back[3], thumbward[3], across[3];
    int oi;
    hand_back(a, back, thumbward, across);
    for (oi = 0; oi < HK_JOINTS; oi++) {
        const int n = order[oi];
        const int p = hk_joint_parent(n);
        const int ch = hk_joint_only_child(n);
        float base[16], d[3], b[3], flex_axis[3], nb[3], R[16], Rs[16], Rf[16], tr[16], P[3], mP[3], tmp[16];
        float fl, sw;
        if (p < 0) {
            hk_m4_identity(base);
        } else {
            memcpy(base, T[p], sizeof(base));
        }
        /* the bone direction */
        if (n == HK_WRIST || n == HK_PALM) {
            hk_v3_sub(rest_p(a, HK_MIDDLE_PROXIMAL), rest_p(a, n), d);
        } else if (ch >= 0) {
            hk_v3_sub(rest_p(a, ch), rest_p(a, n), d);
        } else {
            hk_v3_sub(rest_p(a, n), rest_p(a, p), d);
        }
        hk_v3_norm(d, d);
        /* the thumb's back leans toward the index, made perpendicular to the bone */
        memcpy(b, back, sizeof(b));
        if (n >= HK_THUMB_METACARPAL && n <= HK_THUMB_TIP) {
            int lean = 1;
            if (lean) {
                float t1[3], t2[3];
                hk_v3_scale(back, 0.8f, t1);
                hk_v3_scale(thumbward, 0.6f, t2);
                hk_v3_add(t1, t2, b);
                hk_v3_scale(d, hk_v3_dot(b, d), t1);
                hk_v3_sub(b, t1, b);
                hk_v3_norm(b, b);
            }
        }
        hk_v3_scale(b, -1.0f, nb);
        hk_v3_cross(d, nb, flex_axis);
        hk_v3_norm(flex_axis, flex_axis);
        fl = ang->deg[n][0] * (HK_PI_F / 180.0f);
        sw = ang->deg[n][1] * (HK_PI_F / 180.0f);
        hk_m4_rotation(back, sw, Rs);
        hk_m4_rotation(flex_axis, fl, Rf);
        hk_m4_mul(Rs, Rf, R); /* swing after flex, about the hand's back */
        memcpy(P, rest_p(a, n), sizeof(P));
        hk_v3_scale(P, -1.0f, mP);
        hk_m4_translation(P, tr);
        hk_m4_mul(base, tr, tmp);
        hk_m4_mul(tmp, R, tmp);
        hk_m4_translation(mP, tr);
        hk_m4_mul(tmp, tr, T[n]);
    }
}

void hk_fk_joint(const hk_hand_asset *a, const float T[HK_JOINTS][16], int joint, float out[3])
{
    hk_m4_point(T[joint], rest_p(a, joint), out);
}

void hk_fk_joint_poses(const hk_hand_asset *a, const float T[HK_JOINTS][16], float poses[HK_JOINTS][16])
{
    int j;
    for (j = 0; j < HK_JOINTS; j++) {
        hk_m4_mul(T[j], a->rest[j], poses[j]);
    }
}

/* column-major 4x4 to the skin's row-major 3x4 */
static void to_m34(const float m[16], float o[12])
{
    int r, c;
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 4; c++) {
            o[r * 4 + c] = m[c * 4 + r];
        }
    }
}

void hk_grip_skin(const hk_hand_asset *a, const float T[HK_JOINTS][16], const float world_from_asset[16],
                  hk_vertex *out)
{
    float W[16], M[HK_JOINTS][12], m[16];
    int j;
    if (world_from_asset) {
        memcpy(W, world_from_asset, sizeof(W));
    } else {
        hk_m4_identity(W);
    }
    for (j = 0; j < HK_JOINTS; j++) {
        hk_m4_mul(W, T[j], m);
        to_m34(m, M[j]);
    }
    hk_skin_matrices(a, (const float(*)[12])M, out);
}

void hk_grip_in_asset(const hk_hand_asset *a, const hk_angles *fist, float grip[16])
{
    static const int ring[4] = { HK_MIDDLE_PROXIMAL, HK_MIDDLE_INTERMEDIATE, HK_MIDDLE_DISTAL, HK_MIDDLE_TIP };
    float T[HK_JOINTS][16];
    float back[3], thumbward[3], across[3], x[3], y[3], z[3], t1[3], origin[3];
    double sxx = 0, sxy = 0, syy = 0, sx = 0, sy = 0, sxr = 0, syr = 0, sr = 0, A[3][3], B[3], det, cu = 0.0, cv = 0.0;
    float along_z = 0.0f;
    int i, flip_x = 1;
    hk_fk(a, fist, T);
    hand_back(a, back, thumbward, across);
    /* -Z from the little finger toward the index (the OpenXR grip's tube) */
    hk_v3_scale(across, -1.0f, z);
    hk_v3_norm(z, z);
    /* +X: the back on the right hand, minus it on the left */
    if (a->side == HK_RIGHT || !flip_x) {
        memcpy(x, back, sizeof(x));
    } else {
        hk_v3_scale(back, -1.0f, x);
    }
    hk_v3_scale(z, hk_v3_dot(x, z), t1);
    hk_v3_sub(x, t1, x);
    hk_v3_norm(x, x);
    hk_v3_cross(z, x, y);
    for (i = 0; i < 4; i++) {
        float p[3];
        double u, v, r2;
        hk_fk_joint(a, (const float(*)[16])T, ring[i], p);
        u = hk_v3_dot(p, x);
        v = hk_v3_dot(p, y);
        r2 = u * u + v * v;
        sxx += u * u, sxy += u * v, syy += v * v, sx += u, sy += v;
        sxr += u * r2, syr += v * r2, sr += r2;
        along_z += hk_v3_dot(p, z) / 4.0f;
    }
    /* [sxx sxy sx; sxy syy sy; sx sy 4] [a b c]' = [sxr syr sr]'; centre = (a/2, b/2) */
    A[0][0] = sxx, A[0][1] = sxy, A[0][2] = sx;
    A[1][0] = sxy, A[1][1] = syy, A[1][2] = sy;
    A[2][0] = sx, A[2][1] = sy, A[2][2] = 4.0;
    B[0] = sxr, B[1] = syr, B[2] = sr;
    det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
          A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (fabs(det) > 1e-18) {
        const double da = B[0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (B[1] * A[2][2] - A[1][2] * B[2]) +
                          A[0][2] * (B[1] * A[2][1] - A[1][1] * B[2]);
        const double db = A[0][0] * (B[1] * A[2][2] - A[1][2] * B[2]) - B[0] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
                          A[0][2] * (A[1][0] * B[2] - B[1] * A[2][0]);
        cu = 0.5 * da / det;
        cv = 0.5 * db / det;
    }
    {
        float a1[3], a2[3], a3[3];
        hk_v3_scale(x, (float)cu, a1);
        hk_v3_scale(y, (float)cv, a2);
        hk_v3_scale(z, along_z, a3);
        hk_v3_add(a1, a2, origin);
        hk_v3_add(origin, a3, origin);
    }
    hk_m4_from_basis(x, y, z, origin, grip);
}

void hk_grip_place(const float world_from_grip[16], const float grip_in_asset[16], float world_from_asset[16])
{
    float inv[16];
    hk_m4_rigid_inverse(grip_in_asset, inv);
    hk_m4_mul(world_from_grip, inv, world_from_asset);
}

void hk_mat_to_pose(const float m[16], hk_pose *out)
{
    /* rotation matrix R[r][c] = m[c * 4 + r] to a quaternion (the largest-diagonal method) */
    const float r00 = m[0], r11 = m[5], r22 = m[10];
    const float r01 = m[4], r02 = m[8], r10 = m[1], r12 = m[9], r20 = m[2], r21 = m[6];
    const float tr = r00 + r11 + r22;
    float x, y, z, w, s;
    if (tr > 0.0f) {
        s = sqrtf(tr + 1.0f) * 2.0f;
        w = 0.25f * s, x = (r21 - r12) / s, y = (r02 - r20) / s, z = (r10 - r01) / s;
    } else if (r00 > r11 && r00 > r22) {
        s = sqrtf(1.0f + r00 - r11 - r22) * 2.0f;
        w = (r21 - r12) / s, x = 0.25f * s, y = (r01 + r10) / s, z = (r02 + r20) / s;
    } else if (r11 > r22) {
        s = sqrtf(1.0f + r11 - r00 - r22) * 2.0f;
        w = (r02 - r20) / s, x = (r01 + r10) / s, y = 0.25f * s, z = (r12 + r21) / s;
    } else {
        s = sqrtf(1.0f + r22 - r00 - r11) * 2.0f;
        w = (r10 - r01) / s, x = (r02 + r20) / s, y = (r12 + r21) / s, z = 0.25f * s;
    }
    if (w < 0.0f) {
        x = -x, y = -y, z = -z, w = -w;
    }
    s = sqrtf(x * x + y * y + z * z + w * w);
    out->q[0] = x / s, out->q[1] = y / s, out->q[2] = z / s, out->q[3] = w / s;
    out->p[0] = m[12], out->p[1] = m[13], out->p[2] = m[14];
}
