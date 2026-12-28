/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_GLTF_H
#define HANDSKIT_HK_GLTF_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HK_GLTF_MAX_TRIS 10000u
#define HK_GLTF_MAX_VERTS 16384u
#define HK_GLTF_MAX_JSON_DEPTH 64u

typedef enum hk_err {
    HK_OK = 0,
    HK_ERR_FORMAT,
    HK_ERR_JOINTS,
    HK_ERR_BIND,
    HK_ERR_AXES,
    HK_ERR_SIDE,
    HK_ERR_TRIS,
    HK_ERR_WEIGHTS_COUNT,
    HK_ERR_WEIGHTS_SUM,
    HK_ERR_WEIGHTS_UNWEIGHTED,
    HK_ERR_MATERIAL,
    HK_ERR_PROFILE,
    HK_ERR_NOMEM
} hk_err;

const char *hk_err_code(hk_err e);

typedef struct hk_hand_asset {
    uint32_t nv, ni;
    float *pos;
    float *nrm;
    float *col;
    uint8_t *jnt;
    float *wgt;
    uint32_t *idx;
    float ibm[HK_JOINTS][16];
    float rest[HK_JOINTS][16];
    uint32_t weighted_mask;
    hk_side side;
    float base_color[4];
    uint8_t double_sided;
    float wrist_to_middle_tip_m;
} hk_hand_asset;

hk_err hk_gltf_load(const void *glb, size_t size, hk_side want, hk_hand_asset *out, char *why, size_t why_len);

void hk_gltf_free(hk_hand_asset *a);

#ifdef __cplusplus
}
#endif

#endif
