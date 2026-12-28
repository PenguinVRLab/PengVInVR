/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_nearfield.h — the near-field layer's per-eye maths: the view matrix is the rigid
 * inverse of the eye pose the runtime located; the projection is built from that view's four tangents, asymmetric,
 * never symmetrised, with Vulkan's top-down image (Y negated) and [0, 1] depth; the layer's image size from the
 * runtime's per-eye size and a scale. Column-major float[16] (what a GLSL mat4 reads); -Z forward in eye space.
 * The Vulkan pass itself is the caller's.
 */
#ifndef HANDSKIT_HK_NEARFIELD_H
#define HANDSKIT_HK_NEARFIELD_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HK_NF_SCALE_MIN 0.25f /* the scale's floor: a quarter of the per-eye size per axis */
#define HK_NF_EXTENT_MIN 16u  /* no layer image under this many pixels per axis (unless the full size is) */

/* An eye's field of view as XrFovf gives it: angles in radians, left and down negative for a centred lens. */
typedef struct hk_fov {
    float angle_left, angle_right, angle_up, angle_down;
} hk_fov;

/* The layer image's size along one axis: scale clamped to [HK_NF_SCALE_MIN, 1] (not a positive finite number = 1),
 * rounded, at least HK_NF_EXTENT_MIN, never more than full. */
uint32_t hk_nf_scaled_extent(uint32_t full, float scale);
/* out = a x b (column-major 4x4); out may alias a or b. */
void hk_nf_mat_mul(const float a[16], const float b[16], float out[16]);
/* out = m x (v, 1), the w component in *w. */
void hk_nf_mat_apply(const float m[16], const float v[3], float out[3], float *w);
/* v rotated by the unit quaternion q (x, y, z, w). */
void hk_nf_quat_rotate(const float q[4], const float v[3], float out[3]);
/* World (the base space) to eye: the rigid inverse of the eye pose. */
void hk_nf_view_matrix(const hk_pose *eye, float out[16]);
/* Vulkan clip space from the eye's tangents: Y down, depth 0 at near_z and 1 at far_z. */
void hk_nf_projection(const hk_fov *fov, float near_z, float far_z, float out[16]);

#ifdef __cplusplus
}
#endif

#endif /* HANDSKIT_HK_NEARFIELD_H */
