/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_TYPES_H
#define HANDSKIT_HK_TYPES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HK_JOINTS 26
#define HK_BONES 24
#define HK_MAX_CAPSULES (HK_BONES + HK_JOINTS)

typedef enum hk_joint {
    HK_PALM = 0,
    HK_WRIST = 1,
    HK_THUMB_METACARPAL = 2,
    HK_THUMB_PROXIMAL = 3,
    HK_THUMB_DISTAL = 4,
    HK_THUMB_TIP = 5,
    HK_INDEX_METACARPAL = 6,
    HK_INDEX_PROXIMAL = 7,
    HK_INDEX_INTERMEDIATE = 8,
    HK_INDEX_DISTAL = 9,
    HK_INDEX_TIP = 10,
    HK_MIDDLE_METACARPAL = 11,
    HK_MIDDLE_PROXIMAL = 12,
    HK_MIDDLE_INTERMEDIATE = 13,
    HK_MIDDLE_DISTAL = 14,
    HK_MIDDLE_TIP = 15,
    HK_RING_METACARPAL = 16,
    HK_RING_PROXIMAL = 17,
    HK_RING_INTERMEDIATE = 18,
    HK_RING_DISTAL = 19,
    HK_RING_TIP = 20,
    HK_LITTLE_METACARPAL = 21,
    HK_LITTLE_PROXIMAL = 22,
    HK_LITTLE_INTERMEDIATE = 23,
    HK_LITTLE_DISTAL = 24,
    HK_LITTLE_TIP = 25
} hk_joint;

typedef enum hk_side { HK_LEFT = 0, HK_RIGHT = 1 } hk_side;

typedef struct hk_pose {
    float q[4];
    float p[3];
} hk_pose;

typedef struct hk_joint_loc {
    hk_pose pose;
    float radius;
    uint8_t valid;
    uint8_t tracked;
    uint64_t flags;
} hk_joint_loc;

typedef struct hk_hand_joints {
    uint8_t active;
    uint8_t held;
    hk_joint_loc j[HK_JOINTS];
} hk_hand_joints;

typedef struct hk_vertex {
    float p[3];
    float n[3];
    float c[3];
} hk_vertex;

#ifdef __cplusplus
}
#endif

#endif
