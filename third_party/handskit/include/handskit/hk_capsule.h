/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_capsule.h — the capsule hand: a hand from the joints alone, no asset. One tapered capsule per bone
 * of the 24 between two VALID joints, with the two joints' runtime radii, and one sphere per VALID joint; 12 segments
 * around, 6 latitude bands; triangles counter-clockwise seen from outside in the right-handed frame. A hand that is not
 * active, or has no valid joint, gives nothing. Unlike the joint route a capsule hand draws partially.
 * No static state.
 */
#ifndef HANDSKIT_HK_CAPSULE_H
#define HANDSKIT_HK_CAPSULE_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HK_CAP_SEG 12  /* vertices around a tube or a sphere's ring */
#define HK_CAP_RINGS 6 /* latitude bands of a sphere */

/* A tapered capsule from a (radius ra) to b (radius rb); a == b is a sphere. */
typedef struct hk_capsule {
    float a[3], b[3];
    float ra, rb;
} hk_capsule;

/* Joints to capsules: bones first, then a sphere per valid joint. out holds HK_MAX_CAPSULES. Returns the count. */
uint32_t hk_capsules(const hk_hand_joints *h, hk_capsule *out);

/* Does this frame need the near-field layer at all? 1 iff either hand would give a capsule. h[0] left, h[1] right. */
int hk_layer_needed(const hk_hand_joints h[2]);

/* The mesh: position + normal, 32-bit indices, triangle list. */
typedef struct hk_mesh_vertex {
    float p[3];
    float n[3];
} hk_mesh_vertex;

/* The mesh's trigonometry (the same every frame). The caller may own one: hk_cap_tables_init once, then point
 * hk_mesh.tables at it. NULL computes it per capsule, with the same expressions, so the mesh is bit-identical. */
typedef struct hk_cap_tables {
    float ring_c[HK_CAP_SEG + 1], ring_s[HK_CAP_SEG + 1];
    float sphere_n[(HK_CAP_RINGS + 1) * (HK_CAP_SEG + 1)][3];
} hk_cap_tables;
void hk_cap_tables_init(hk_cap_tables *t);

typedef struct hk_mesh {
    hk_mesh_vertex *v;
    uint32_t *i;
    uint32_t nv, ni;     /* written */
    uint32_t vcap, icap; /* capacities; an overflow sets the flag and writes nothing more */
    uint8_t overflow;
    const hk_cap_tables *tables; /* optional, see above */
} hk_mesh;

/* Vertices and indices one capsule adds (for sizing a buffer). */
uint32_t hk_capsule_vertices(const hk_capsule *c);
uint32_t hk_capsule_indices(const hk_capsule *c);

/* Append one capsule's triangles. */
void hk_mesh_capsule(hk_mesh *m, const hk_capsule *c);

/* The whole hand: capsules, then their mesh. Returns the capsule count. */
uint32_t hk_mesh_hand(hk_mesh *m, const hk_hand_joints *h);

#ifdef __cplusplus
}
#endif

#endif /* HANDSKIT_HK_CAPSULE_H */
