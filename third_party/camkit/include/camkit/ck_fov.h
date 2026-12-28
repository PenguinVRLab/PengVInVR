/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* ck_fov.h — the field-of-view maths. FOV is not head-look; this is the maths a later FOV module would drive, with no guest access.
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
    CK_FOV_TAN = 0,     /* constant = k * tan(fov / 2) */
    CK_FOV_INVTAN = 1,  /* constant = k / tan(fov / 2) */
    CK_FOV_DEGREES = 2, /* constant = k * fov */
    CK_FOV_ANGLE = 3    /* constant = 2 atan(tan(fov / 2) / k), in degrees */
} ck_fov_model;

typedef struct ck_fov_cal {
    uint32_t model;  /* ck_fov_model */
    uint32_t npairs; /* >= 2 for a fit */
    float constant[CK_FOV_MAX_PAIRS];
    float deg[CK_FOV_MAX_PAIRS];
    float k;            /* fitted; 0 = not fitted */
    float fit_error_deg; /* the worst residual over the pairs */
} ck_fov_cal;

/* Fit k (the mean of each pair's k) and the worst residual. 0 when the pairs cannot give a fit (fewer than two, a
 * non-finite or out-of-range member, a degenerate constant for the model); k is then 0. */
int ck_fov_fit(ck_fov_cal *cal);

/* constant -> degrees; NaN when unfitted or not invertible. */
float ck_fov_deg_from_constant(const ck_fov_cal *cal, float constant);

/* degrees -> constant; NaN when unfitted or the angle is outside [CK_FOV_MIN_DEG, CK_FOV_MAX_DEG]. */
float ck_fov_constant_from_deg(const ck_fov_cal *cal, float deg);

/* Hold `deg` inside the measured angles: the wide side at the widest measured pair, the narrow side at
 * min(CK_FOV_HOLD_NARROWEST_DEG, the narrowest measured). A non-finite deg or no finite pair returns deg. */
float ck_fov_clamp_to_measured_deg(const ck_fov_cal *cal, float deg, int hold_wide, int hold_narrow);

/* Hold a lever constant so it never passes the widest measured pair's constant (the direction follows the model). */
float ck_fov_clamp_to_measured_constant(const ck_fov_cal *cal, float constant, int hold_wide);

/* Widen by `factor` in tan space (the game's own zoom kept as a ratio). NaN on a bad input. */
float ck_fov_widen_deg(float game_deg, float factor);

/* Interpolate two fields of view in tan space; t clamped to [0, 1]. NaN on a bad input. */
float ck_fov_lerp_deg(float from_deg, float to_deg, float t);

#ifdef __cplusplus
}
#endif

#endif /* CAMKIT_CK_FOV_H */
