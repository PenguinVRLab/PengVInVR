/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_GRIP_H
#define HANDSKIT_HK_GRIP_H

#include "hk_gltf.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hk_angles {
    float deg[HK_JOINTS][2];
} hk_angles;

extern const hk_angles hk_glove_v1_1_fist[2];
extern const hk_angles hk_glove_v1_1_pinch[2];

void hk_angles_lerp(const hk_angles *a, const hk_angles *b, float t, hk_angles *out);

void hk_fk(const hk_hand_asset *a, const hk_angles *ang, float T[HK_JOINTS][16]);

void hk_fk_joint(const hk_hand_asset *a, const float T[HK_JOINTS][16], int joint, float out[3]);

void hk_fk_joint_poses(const hk_hand_asset *a, const float T[HK_JOINTS][16], float poses[HK_JOINTS][16]);

void hk_grip_skin(const hk_hand_asset *a, const float T[HK_JOINTS][16], const float world_from_asset[16],
                  hk_vertex *out);

void hk_grip_in_asset(const hk_hand_asset *a, const hk_angles *fist, float grip[16]);

void hk_grip_place(const float world_from_grip[16], const float grip_in_asset[16], float world_from_asset[16]);

void hk_mat_to_pose(const float m[16], hk_pose *out);

#ifdef __cplusplus
}
#endif

#endif
