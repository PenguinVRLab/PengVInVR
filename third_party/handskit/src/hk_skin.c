/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_skin.c — the joint route and the drawable rule. */
#pragma STDC FP_CONTRACT OFF
#include <math.h>
#include <string.h>

#include "hk_joints.h"
#include "hk_mat.h"
#include "hk_skin.h"

int hk_joints_drawable(const hk_hand_joints *h, uint32_t weighted_mask)
{
    int j;
    if (!h || !h->active) {
        return 0;
    }
    for (j = 0; j < HK_JOINTS; j++) {
        if ((weighted_mask >> j) & 1u) {
            if (!h->j[j].valid) {
                return 0;
            }
        }
    }
    return 1;
}

int hk_drawable(const hk_hand_asset *a, const hk_hand_joints *h)
{
    return a && a->nv && hk_joints_drawable(h, a->weighted_mask);
}

void hk_joint_matrix(const hk_hand_asset *a, const hk_pose *pose, int joint, float m[12])
{
    float R[3][3];
    const float *t = pose->p;
    const float *b = a->ibm[joint]; /* column-major: b[c * 4 + r] */
    int r, c;
    hk_quat_r33(pose->q, R);
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 4; c++) {
            /* (P B)[r][c] = sum_k R[r][k] B[k][c] + t[r] B[3][c] */
            m[r * 4 + c] = R[r][0] * b[c * 4 + 0] + R[r][1] * b[c * 4 + 1] + R[r][2] * b[c * 4 + 2] + t[r] * b[c * 4 + 3];
        }
    }
}


void hk_skin_matrices(const hk_hand_asset *a, const float M[HK_JOINTS][12], hk_vertex *out)
{
    int ninf = 4;
    uint32_t v;
    for (v = 0; v < a->nv; v++) {
        float B[12];
        const uint8_t *jk = &a->jnt[v * 4];
        const float *w = &a->wgt[v * 4];
        const float *p = &a->pos[v * 3];
        const float *n = &a->nrm[v * 3];
        hk_vertex *o = &out[v];
        float wsum = 0.0f, nn[3], l;
        int i, e, r;
        memset(B, 0, sizeof(B));
        for (i = 0; i < ninf; i++) {
            if (w[i] > 0.0f) { /* a zero weight reads no matrix */
                const float *m = M[jk[i]];
                for (e = 0; e < 12; e++) {
                    B[e] += w[i] * m[e];
                }
                wsum += w[i];
            }
        }
        if (ninf == 1 && wsum > 0.0f) {
            for (e = 0; e < 12; e++) {
                B[e] /= wsum;
            }
        }
        for (r = 0; r < 3; r++) {
            o->p[r] = B[r * 4 + 0] * p[0] + B[r * 4 + 1] * p[1] + B[r * 4 + 2] * p[2] + B[r * 4 + 3];
        }
        for (r = 0; r < 3; r++) {
            nn[r] = B[r * 4 + 0] * n[0] + B[r * 4 + 1] * n[1] + B[r * 4 + 2] * n[2];
        }
        l = sqrtf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
        l = l > 1e-12f ? 1.0f / l : 0.0f;
        for (r = 0; r < 3; r++) {
            o->n[r] = nn[r] * l;
        }
        memcpy(o->c, &a->col[v * 3], sizeof(o->c));
    }
}

uint32_t hk_skin_joints(const hk_hand_asset *a, const hk_hand_joints *h, hk_vertex *out)
{
    float M[HK_JOINTS][12];
    const hk_pose *use[HK_JOINTS];
    int j;
    if (!hk_drawable(a, h)) {
        return 0;
    }
    for (j = 0; j < HK_JOINTS; j++) {
        use[j] = &h->j[j].pose;
    }
    for (j = 0; j < HK_JOINTS; j++) {
        if ((a->weighted_mask >> j) & 1u) {
            hk_joint_matrix(a, use[j], j, M[j]);
        } else {
            memset(M[j], 0, sizeof(M[j]));
        }
    }
    hk_skin_matrices(a, (const float(*)[12])M, out);
    return a->nv;
}
