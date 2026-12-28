/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* ck_fov.c — the field-of-view maths (ck_fov.h). */
#include "camkit/ck_fov.h"

#include "camkit/ck_math.h"

#include <math.h>

#pragma STDC FP_CONTRACT OFF

static float deg_to_rad(float d)
{
    return d * (CK_PI_F / 180.0f);
}

static float rad_to_deg(float r)
{
    return r * (180.0f / CK_PI_F);
}

static float half_tan(float deg)
{
    return tanf(deg_to_rad(deg) * 0.5f);
}

int ck_fov_fit(ck_fov_cal *cal)
{
    double sum_k = 0.0, k;
    float worst = 0.0f;
    uint32_t i;
    cal->k = 0.0f;
    cal->fit_error_deg = 0.0f;
    if (cal->npairs < 2 || cal->npairs > CK_FOV_MAX_PAIRS)
        return 0;
    for (i = 0; i < cal->npairs; i++) {
        const float constant = cal->constant[i], deg = cal->deg[i];
        float t;
        if (!isfinite(constant) || !isfinite(deg))
            return 0;
        if (deg < CK_FOV_MIN_DEG || deg > CK_FOV_MAX_DEG)
            return 0;
        t = half_tan(deg);
        if (t <= 0.0f)
            return 0;
        switch (cal->model) {
        case CK_FOV_TAN:
            sum_k += (double)constant / (double)t;
            break;
        case CK_FOV_INVTAN:
            if (constant == 0.0f)
                return 0;
            sum_k += (double)constant * (double)t;
            break;
        case CK_FOV_DEGREES:
            sum_k += (double)constant / (double)deg;
            break;
        case CK_FOV_ANGLE: {
            const float tc = (constant > 0.0f && constant < 180.0f) ? half_tan(constant) : 0.0f;
            if (!(tc > 0.0f))
                return 0;
            sum_k += (double)t / (double)tc;
            break;
        }
        default:
            return 0;
        }
    }
    k = sum_k / (double)cal->npairs;
    if (!isfinite(k) || k == 0.0)
        return 0;
    cal->k = (float)k;
    for (i = 0; i < cal->npairs; i++) {
        const float predicted = ck_fov_deg_from_constant(cal, cal->constant[i]);
        if (!isfinite(predicted)) {
            cal->k = 0.0f;
            return 0;
        }
        worst = fmaxf(worst, fabsf(predicted - cal->deg[i]));
    }
    cal->fit_error_deg = worst;
    return 1;
}

float ck_fov_deg_from_constant(const ck_fov_cal *cal, float constant)
{
    float t;
    if (cal->k == 0.0f || !isfinite(cal->k) || !isfinite(constant))
        return NAN;
    switch (cal->model) {
    case CK_FOV_TAN:
        t = constant / cal->k;
        break;
    case CK_FOV_INVTAN:
        if (constant == 0.0f)
            return NAN;
        t = cal->k / constant;
        break;
    case CK_FOV_DEGREES: {
        const float d = constant / cal->k;
        return (d > 0.0f && isfinite(d)) ? d : NAN;
    }
    case CK_FOV_ANGLE:
        if (!(constant > 0.0f) || !(constant < 180.0f))
            return NAN;
        t = cal->k * half_tan(constant);
        break;
    default:
        return NAN;
    }
    if (!(t > 0.0f) || !isfinite(t))
        return NAN;
    return rad_to_deg(2.0f * atanf(t));
}

float ck_fov_constant_from_deg(const ck_fov_cal *cal, float deg)
{
    float t;
    if (cal->k == 0.0f || !isfinite(cal->k) || !isfinite(deg))
        return NAN;
    if (deg < CK_FOV_MIN_DEG || deg > CK_FOV_MAX_DEG)
        return NAN;
    t = half_tan(deg);
    if (!(t > 0.0f))
        return NAN;
    switch (cal->model) {
    case CK_FOV_TAN:
        return cal->k * t;
    case CK_FOV_INVTAN:
        return cal->k / t;
    case CK_FOV_DEGREES:
        return cal->k * deg;
    case CK_FOV_ANGLE:
        return rad_to_deg(2.0f * atanf(t / cal->k));
    default:
        return NAN;
    }
}

float ck_fov_clamp_to_measured_deg(const ck_fov_cal *cal, float deg, int hold_wide, int hold_narrow)
{
    float lo = INFINITY, hi = -INFINITY;
    uint32_t i;
    if (!isfinite(deg))
        return deg;
    for (i = 0; i < cal->npairs && i < CK_FOV_MAX_PAIRS; i++) {
        if (!isfinite(cal->deg[i]))
            continue;
        lo = fminf(lo, cal->deg[i]);
        hi = fmaxf(hi, cal->deg[i]);
    }
    if (!(lo <= hi))
        return deg;
    if (hold_narrow)
        deg = fmaxf(deg, fminf(CK_FOV_HOLD_NARROWEST_DEG, lo));
    if (hold_wide)
        deg = fminf(deg, hi);
    return deg;
}

float ck_fov_clamp_to_measured_constant(const ck_fov_cal *cal, float constant, int hold_wide)
{
    float wide_deg = -INFINITY, wide_c = 0.0f;
    uint32_t i;
    if (!isfinite(constant))
        return constant;
    for (i = 0; i < cal->npairs && i < CK_FOV_MAX_PAIRS; i++) {
        if (!isfinite(cal->constant[i]) || !isfinite(cal->deg[i]))
            continue;
        if (cal->deg[i] > wide_deg) {
            wide_deg = cal->deg[i];
            wide_c = cal->constant[i];
        }
    }
    if (!isfinite(wide_deg) || !hold_wide)
        return constant;
    if (cal->model != CK_FOV_INVTAN) /* tan, degrees and angle grow with the angle */
        return fminf(constant, wide_c);
    return fmaxf(constant, wide_c);
}

float ck_fov_widen_deg(float game_deg, float factor)
{
    float t;
    if (!isfinite(game_deg) || !isfinite(factor) || factor <= 0.0f)
        return NAN;
    t = half_tan(ck_clampf(game_deg, CK_FOV_MIN_DEG, CK_FOV_MAX_DEG)) * factor;
    if (!(t > 0.0f) || !isfinite(t))
        return NAN;
    return ck_clampf(rad_to_deg(2.0f * atanf(t)), CK_FOV_MIN_DEG, CK_FOV_MAX_DEG);
}

float ck_fov_lerp_deg(float from_deg, float to_deg, float t)
{
    const float u = ck_clampf(t, 0.0f, 1.0f);
    if (!isfinite(from_deg) || !isfinite(to_deg))
        return NAN;
    {
        const float a = half_tan(ck_clampf(from_deg, CK_FOV_MIN_DEG, CK_FOV_MAX_DEG));
        const float b = half_tan(ck_clampf(to_deg, CK_FOV_MIN_DEG, CK_FOV_MAX_DEG));
        const float m = a + (b - a) * u;
        if (!(m > 0.0f) || !isfinite(m))
            return NAN;
        return rad_to_deg(2.0f * atanf(m));
    }
}
