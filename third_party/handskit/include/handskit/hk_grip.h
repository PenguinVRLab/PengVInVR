/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_grip.h — the grip route: forward kinematics from joint angles, for a hand drawn while a controller
 * is in it. The rest frame comes from the asset.
 *
 * Per joint, parents first: bone direction d toward the only child other than PALM (WRIST and PALM: toward
 * MIDDLE_PROXIMAL; a tip: from its parent). back = normalize(cross(INDEX_PROXIMAL - LITTLE_PROXIMAL, MIDDLE_PROXIMAL -
 * WRIST)), negated on the right hand. On the thumb back' = normalize-perpendicular-to-d(0.8 back + 0.6 thumbward).
 * flex axis = normalize(cross(d, -back')). R = Rot(back, swing) x Rot(flex axis, flex). T_n = T_parent x Tr(P_n) x R x
 * Tr(-P_n), P_n the rest position. T_n is the skin matrix (no IBM). All matrices column-major float[16].
 */
#ifndef HANDSKIT_HK_GRIP_H
#define HANDSKIT_HK_GRIP_H

#include "hk_gltf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Per joint {flex, swing} in degrees. All zero = the open pose = the rest pose. */
typedef struct hk_angles {
    float deg[HK_JOINTS][2];
} hk_angles;

/* glove-v1.1's Fist and Pinch, [HK_LEFT] and [HK_RIGHT], the thumb METACARPAL's swing negated on the left. */
extern const hk_angles hk_glove_v1_1_fist[2];
extern const hk_angles hk_glove_v1_1_pinch[2];

/* out = a + (b - a) t per angle, t clamped to 0..1, a non-finite t is 0. */
void hk_angles_lerp(const hk_angles *a, const hk_angles *b, float t, hk_angles *out);

/* Forward kinematics: T[j] = joint j's rest-space transform for these angles (uses the rest POSITIONS only). */
void hk_fk(const hk_hand_asset *a, const hk_angles *ang, float T[HK_JOINTS][16]);

/* Joint j's posed position: T[j] applied to its rest position. */
void hk_fk_joint(const hk_hand_asset *a, const float T[HK_JOINTS][16], int joint, float out[3]);

/* Joint poses for the joint route: poses[j] = T[j] x rest[j] (the asset's rest frame; no general inverse). Skinned by
 * hk_skin_joints these give hk_grip_skin's vertices (the two routes agree). */
void hk_fk_joint_poses(const hk_hand_asset *a, const float T[HK_JOINTS][16], float poses[HK_JOINTS][16]);

/* Skin by the grip route: M_j = world_from_asset x T[j]; a->nv vertices into out. world_from_asset NULL = identity. */
void hk_grip_skin(const hk_hand_asset *a, const float T[HK_JOINTS][16], const float world_from_asset[16],
                  hk_vertex *out);

/* The asset's grip frame in the fist pose `fist`: -Z along the knuckle line from LITTLE toward INDEX; +X = the hand's
 * back on the right hand, minus it on the left, made perpendicular to Z; +Y = Z x X; origin = the centre of a
 * least-squares (Kasa) circle through the middle finger's PROXIMAL, INTERMEDIATE, DISTAL and TIP, at their mean
 * position along Z. */
void hk_grip_in_asset(const hk_hand_asset *a, const hk_angles *fist, float grip[16]);

/* Placing a hand: world_from_asset = world_from_grip x rigid_inverse(grip_in_asset). */
void hk_grip_place(const float world_from_grip[16], const float grip_in_asset[16], float world_from_asset[16]);

/* A rigid column-major matrix as a pose (quaternion x,y,z,w with w >= 0, position). */
void hk_mat_to_pose(const float m[16], hk_pose *out);

#ifdef __cplusplus
}
#endif

#endif /* HANDSKIT_HK_GRIP_H */
