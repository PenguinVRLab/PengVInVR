/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_NEARFIELD_H
#define HANDSKIT_HK_NEARFIELD_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HK_NF_SCALE_MIN 0.25f
#define HK_NF_EXTENT_MIN 16u

typedef struct hk_fov {
    float angle_left, angle_right, angle_up, angle_down;
} hk_fov;

uint32_t hk_nf_scaled_extent(uint32_t full, float scale);
void hk_nf_mat_mul(const float a[16], const float b[16], float out[16]);
void hk_nf_mat_apply(const float m[16], const float v[3], float out[3], float *w);
void hk_nf_quat_rotate(const float q[4], const float v[3], float out[3]);
void hk_nf_view_matrix(const hk_pose *eye, float out[16]);
void hk_nf_projection(const hk_fov *fov, float near_z, float far_z, float out[16]);

#ifdef __cplusplus
}
#endif

#endif
