/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef CAMKIT_CK_FOV_H
#define CAMKIT_CK_FOV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CK_FOV_MIN_DEG 1.0f
#define CK_FOV_MAX_DEG 170.0f
#define CK_FOV_HOLD_NARROWEST_DEG 50.0f
#define CK_FOV_MAX_PAIRS 16

typedef enum ck_fov_model {
    CK_FOV_TAN = 0,
    CK_FOV_INVTAN = 1,
    CK_FOV_DEGREES = 2,
    CK_FOV_ANGLE = 3
} ck_fov_model;

typedef struct ck_fov_cal {
    uint32_t model;
    uint32_t npairs;
    float constant[CK_FOV_MAX_PAIRS];
    float deg[CK_FOV_MAX_PAIRS];
    float k;
    float fit_error_deg;
} ck_fov_cal;

int ck_fov_fit(ck_fov_cal *cal);

float ck_fov_deg_from_constant(const ck_fov_cal *cal, float constant);

float ck_fov_constant_from_deg(const ck_fov_cal *cal, float deg);

float ck_fov_clamp_to_measured_deg(const ck_fov_cal *cal, float deg, int hold_wide, int hold_narrow);

float ck_fov_clamp_to_measured_constant(const ck_fov_cal *cal, float constant, int hold_wide);

float ck_fov_widen_deg(float game_deg, float factor);

float ck_fov_lerp_deg(float from_deg, float to_deg, float t);

#ifdef __cplusplus
}
#endif

#endif
