/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef HANDSKIT_HK_JOINTS_H
#define HANDSKIT_HK_JOINTS_H

#include "hk_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hk_bone {
    uint8_t from, to;
} hk_bone;

const char *hk_joint_name(int joint);
const char *hk_joint_short_name(int joint);
int hk_joint_by_name(const char *name);
int hk_joint_parent(int joint);
int hk_joint_only_child(int joint);
const uint8_t *hk_joint_order(void);
const hk_bone *hk_bones(void);

#ifdef __cplusplus
}
#endif

#endif
