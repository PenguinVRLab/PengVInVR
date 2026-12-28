/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_skin.h — the joint route and the drawable rule: linear-blend skinning on the CPU.
 * The skin matrix of joint j is pose_j x IBM_j, pose_j exactly as located in the base space (never composed with its
 * parent's). v' = sum_k w_k M_{j_k} v; n' = normalize(sum_k w_k R(M_{j_k}) n), a zero-length result the zero vector;
 * a zero weight reads no matrix. The colour is the asset's, unchanged.
 * hk_skin_matrices is the same loop with the matrices
 * given, so the grip route (hk_grip) skins with the same arithmetic.
 */
#ifndef HANDSKIT_HK_SKIN_H
#define HANDSKIT_HK_SKIN_H

#include "hk_gltf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Active, and every joint whose bit is set in weighted_mask VALID. */
int hk_joints_drawable(const hk_hand_joints *h, uint32_t weighted_mask);
/* hk_joints_drawable with the asset's mask, and an asset with vertices. */
int hk_drawable(const hk_hand_asset *a, const hk_hand_joints *h);

/* The 3x4 joint matrix pose x IBM_joint, row-major ([r][c] at r * 4 + c), as the skin uses it. */
void hk_joint_matrix(const hk_hand_asset *a, const hk_pose *pose, int joint, float m34[12]);

/* Skin the asset onto the joints: a->nv vertices into out (which holds a->nv). Returns a->nv, or 0 when not drawable
 * (nothing written then). */
uint32_t hk_skin_joints(const hk_hand_asset *a, const hk_hand_joints *h, hk_vertex *out);

/* Skin with the 26 row-major 3x4 matrices given (any route). Writes a->nv vertices. */
void hk_skin_matrices(const hk_hand_asset *a, const float m34[HK_JOINTS][12], hk_vertex *out);

#ifdef __cplusplus
}
#endif

#endif /* HANDSKIT_HK_SKIN_H */
