/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_SKIN_H
#define HANDSKIT_HK_SKIN_H

#include "hk_gltf.h"

#ifdef __cplusplus
extern "C" {
#endif

int hk_joints_drawable(const hk_hand_joints *h, uint32_t weighted_mask);
int hk_drawable(const hk_hand_asset *a, const hk_hand_joints *h);

void hk_joint_matrix(const hk_hand_asset *a, const hk_pose *pose, int joint, float m34[12]);

uint32_t hk_skin_joints(const hk_hand_asset *a, const hk_hand_joints *h, hk_vertex *out);

void hk_skin_matrices(const hk_hand_asset *a, const float m34[HK_JOINTS][12], hk_vertex *out);

#ifdef __cplusplus
}
#endif

#endif
