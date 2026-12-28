/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_joints.h — the joints' names, their hierarchy and the 24 bones.
 * WRIST is the root; PALM and the five METACARPALs are its children; every further joint is the child of the previous
 * joint of its digit (the thumb has no INTERMEDIATE).
 */
#ifndef HANDSKIT_HK_JOINTS_H
#define HANDSKIT_HK_JOINTS_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hk_bone {
    uint8_t from, to; /* joint values, from the wrist outwards */
} hk_bone;

/* "XR_HAND_JOINT_PALM_EXT" ...; NULL outside 0..25. */
const char *hk_joint_name(int joint);
/* "PALM" ... (the name without XR_HAND_JOINT_ and _EXT); NULL outside 0..25. */
const char *hk_joint_short_name(int joint);
/* The joint whose full name this is; -1 if none (an exact, case-sensitive match). */
int hk_joint_by_name(const char *name);
/* The parent joint; -1 for WRIST and outside 0..25. */
int hk_joint_parent(int joint);
/* The joint's only child other than PALM; -1 when it has none or more than one. */
int hk_joint_only_child(int joint);
/* The 26 joints, parents before children: WRIST, PALM, then each digit from its metacarpal out. */
const uint8_t *hk_joint_order(void);
/* The 24 bones, in digit order (thumb, index, middle, ring, little), each from the wrist outwards. */
const hk_bone *hk_bones(void);

#ifdef __cplusplus
}
#endif

#endif /* HANDSKIT_HK_JOINTS_H */
