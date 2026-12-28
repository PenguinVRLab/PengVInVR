/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef CAMKIT_CK_MATH_H
#define CAMKIT_CK_MATH_H

#include "ck_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CK_PI_F 3.14159265358979323846f

int ck_enc_width(int encoding);

int ck_encode_write(const ck_host *h, uint32_t addr, float value, int encoding);

int ck_decode_read(const ck_host *h, uint32_t addr, int encoding, float *out);

uint16_t ck_f32hi_from_float(float value);
float ck_float_from_f32hi(uint16_t hi);
uint32_t ck_encode_bits(float value, int encoding);

float ck_quantise_in_clamp(float value, int encoding, float lo, float hi);

typedef struct ck_euler {
    float yaw;
    float pitch;
    float roll;
} ck_euler;

ck_euler ck_quat_to_euler_yxz(float x, float y, float z, float w);

void ck_quat_mul(const float a[4], const float b[4], float out[4]);

void ck_quat_relative(const float ref[4], const float q[4], float out[4]);

float ck_wrap_value(float v, ck_wrap w);

float ck_wrap_arc(float d, ck_wrap w);

void ck_mat3_mul(const float a[9], const float b[9], float out[9]);
void ck_mat3_transpose(const float a[9], float out[9]);
void ck_mat3_from_euler_yxz(float yaw, float pitch, float roll, float out[9]);

float ck_clampf(float v, float lo, float hi);

#ifdef __cplusplus
}
#endif

#endif
