/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_nearfield.c — the near-field layer's per-eye maths. */
#pragma STDC FP_CONTRACT OFF
#include <math.h>
#include <string.h>

#include "hk_mat.h"
#include "hk_nearfield.h"

uint32_t hk_nf_scaled_extent(uint32_t full, float scale)
{
    int clamp = 1;
    uint32_t n;
    if (!(scale > 0.0f) || !isfinite(scale)) {
        scale = 1.0f; /* NaN, zero, negative, infinite: the full size */
    }
    if (clamp) {
        scale = scale < HK_NF_SCALE_MIN ? HK_NF_SCALE_MIN : scale > 1.0f ? 1.0f : scale;
    }
    n = (uint32_t)((float)full * scale + 0.5f);
    if (n < HK_NF_EXTENT_MIN) {
        n = HK_NF_EXTENT_MIN;
    }
    return n < full ? n : full;
}

void hk_nf_mat_mul(const float a[16], const float b[16], float out[16])
{
    hk_m4_mul(a, b, out);
}

void hk_nf_mat_apply(const float m[16], const float v[3], float out[3], float *w)
{
    float r[4];
    int i;
    for (i = 0; i < 4; i++) {
        r[i] = m[0 * 4 + i] * v[0] + m[1 * 4 + i] * v[1] + m[2 * 4 + i] * v[2] + m[3 * 4 + i];
    }
    out[0] = r[0];
    out[1] = r[1];
    out[2] = r[2];
    *w = r[3];
}

void hk_nf_quat_rotate(const float q[4], const float v[3], float out[3])
{
    /* v' = v + 2w(q x v) + 2 q x (q x v), q = (x, y, z) */
    const float tx = 2.0f * (q[1] * v[2] - q[2] * v[1]);
    const float ty = 2.0f * (q[2] * v[0] - q[0] * v[2]);
    const float tz = 2.0f * (q[0] * v[1] - q[1] * v[0]);
    float r[3];
    r[0] = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    r[1] = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    r[2] = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
    memcpy(out, r, sizeof(r));
}

void hk_nf_view_matrix(const hk_pose *eye, float out[16])
{
    float r[3][3];
    int c, rr;
    hk_quat_r33(eye->q, r);
    /* out = [R^T | -R^T t], column-major: out[c*4 + r] */
    for (c = 0; c < 3; c++) {
        for (rr = 0; rr < 3; rr++) {
            out[c * 4 + rr] = r[c][rr]; /* R^T[r][c] = R[c][r] */
        }
        out[c * 4 + 3] = 0.0f;
    }
    for (rr = 0; rr < 3; rr++) {
        out[12 + rr] = -(r[0][rr] * eye->p[0] + r[1][rr] * eye->p[1] + r[2][rr] * eye->p[2]);
    }
    out[15] = 1.0f;
}

void hk_nf_projection(const hk_fov *fov, float near_z, float far_z, float out[16])
{
    float tl = tanf(fov->angle_left), tr = tanf(fov->angle_right);
    float tu = tanf(fov->angle_up), td = tanf(fov->angle_down);
    float tw, th;
    int i;
    tw = tr - tl; /* > 0 */
    th = td - tu; /* < 0: the Vulkan Y flip */
    for (i = 0; i < 16; i++) {
        out[i] = 0.0f;
    }
    out[0] = 2.0f / tw;
    out[8] = (tr + tl) / tw;
    out[5] = 2.0f / th;
    out[9] = (tu + td) / th;
    out[10] = -far_z / (far_z - near_z);
    out[14] = -(far_z * near_z) / (far_z - near_z);
    out[11] = -1.0f;
}
