/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_gltf.h — load one hand (.glb, glTF 2.0 binary) and hold it to its contract
 * (glove profile, v0). Every refusal returns one code and writes "CODE: reason" into `why`; a test asserts the
 * code, never the reason's wording. The reader is cgltf v1.15 (thirdparty/cgltf, MIT); this is the only module that
 * uses it, and no cgltf type appears here.
 *
 * The refusal codes are an enum; the side and profile are read by a top-level-only reader of the default scene's extras (else scenes[0]'s); a negative weight is WEIGHTS.SUM; each joint's rest frame is
 * kept (for the grip route); the weighted joints as a 26-bit mask; the base colour factor returned as well as applied.
 */
#ifndef HANDSKIT_HK_GLTF_H
#define HANDSKIT_HK_GLTF_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HK_GLTF_MAX_TRIS 10000u
#define HK_GLTF_MAX_VERTS 16384u
#define HK_GLTF_MAX_JSON_DEPTH 64u /* objects and arrays nested in the JSON chunk */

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

/* "OK", "FORMAT", "JOINTS", "BIND", "AXES", "SIDE", "TRIS", "WEIGHTS.COUNT", "WEIGHTS.SUM", "WEIGHTS.UNWEIGHTED",
 * "MATERIAL", "PROFILE", "NOMEM"; "?" otherwise. */
const char *hk_err_code(hk_err e);

/* A loaded hand, in the asset's (bind) space. Arrays are malloc'd by hk_gltf_load and freed by hk_gltf_free. */
typedef struct hk_hand_asset {
    uint32_t nv, ni;
    float *pos;      /* nv x 3 */
    float *nrm;      /* nv x 3 */
    float *col;      /* nv x 3: COLOR_0.rgb x baseColorFactor.rgb, linear (white x factor without COLOR_0) */
    uint8_t *jnt;    /* nv x 4: joint values; 0 where the weight is 0 */
    float *wgt;      /* nv x 4 */
    uint32_t *idx;   /* ni */
    float ibm[HK_JOINTS][16];  /* inverse bind matrices by joint value, column-major */
    float rest[HK_JOINTS][16]; /* each joint node's world (rest) transform by joint value, column-major */
    uint32_t weighted_mask;    /* bit j set: joint j carries weight in some vertex */
    hk_side side;
    float base_color[4];       /* the material's baseColorFactor (1,1,1,1 without a material) */
    uint8_t double_sided;      /* returned, not enforced */
    float wrist_to_middle_tip_m;
} hk_hand_asset;

/* Parse and check one .glb held in memory. `want` is the hand the caller wants; a file naming the other is refused
 * SIDE. On success returns HK_OK and fills *out; on a refusal returns the code, writes "CODE: reason" into why (when
 * why_len > 0) and leaves *out zeroed. */
hk_err hk_gltf_load(const void *glb, size_t size, hk_side want, hk_hand_asset *out, char *why, size_t why_len);

/* Free a loaded hand and zero it. Safe on a zeroed one. */
void hk_gltf_free(hk_hand_asset *a);

#ifdef __cplusplus
}
#endif

#endif /* HANDSKIT_HK_GLTF_H */
