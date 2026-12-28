/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_CAPSULE_H
#define HANDSKIT_HK_CAPSULE_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HK_CAP_SEG 12
#define HK_CAP_RINGS 6

typedef struct hk_capsule {
    float a[3], b[3];
    float ra, rb;
} hk_capsule;

uint32_t hk_capsules(const hk_hand_joints *h, hk_capsule *out);

int hk_layer_needed(const hk_hand_joints h[2]);

typedef struct hk_mesh_vertex {
    float p[3];
    float n[3];
} hk_mesh_vertex;

typedef struct hk_cap_tables {
    float ring_c[HK_CAP_SEG + 1], ring_s[HK_CAP_SEG + 1];
    float sphere_n[(HK_CAP_RINGS + 1) * (HK_CAP_SEG + 1)][3];
} hk_cap_tables;
void hk_cap_tables_init(hk_cap_tables *t);

typedef struct hk_mesh {
    hk_mesh_vertex *v;
    uint32_t *i;
    uint32_t nv, ni;
    uint32_t vcap, icap;
    uint8_t overflow;
    const hk_cap_tables *tables;
} hk_mesh;

uint32_t hk_capsule_vertices(const hk_capsule *c);
uint32_t hk_capsule_indices(const hk_capsule *c);

void hk_mesh_capsule(hk_mesh *m, const hk_capsule *c);

uint32_t hk_mesh_hand(hk_mesh *m, const hk_hand_joints *h);

#ifdef __cplusplus
}
#endif

#endif
