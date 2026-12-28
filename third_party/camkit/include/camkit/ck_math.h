/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* ck_math.h — encodings, the head decomposition, the reference, the wrap.
 * Pure: no global state; guest memory only through a ck_host parameter.
 */
#ifndef CAMKIT_CK_MATH_H
#define CAMKIT_CK_MATH_H

#include "ck_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CK_PI_F 3.14159265358979323846f

/* The width in bytes an encoding reads and writes (2 or 4); 0 for an unknown encoding. */
int ck_enc_width(int encoding);

/* Encode `value` and write it at `addr`. A non-finite value, or an unknown encoding, writes nothing.
 * Returns 1 when a write was issued, 0 when not (F32HI: not when the guest already holds the same halfword). */
int ck_encode_write(const ck_host *h, uint32_t addr, float value, int encoding);

/* Read and decode. Returns 1 and sets *out, or 0 when the read failed or the value is not finite. */
int ck_decode_read(const ck_host *h, uint32_t addr, int encoding, float *out);

/* The encodings' bit patterns, pure. */
uint16_t ck_f32hi_from_float(float value); /* (bits + 0x8000) >> 16: the nearest float whose low half is zero */
float ck_float_from_f32hi(uint16_t hi);
uint32_t ck_encode_bits(float value, int encoding); /* the bits ck_encode_write would write (value must be finite) */

/* A clamped value for a quantised encoding: when the grid step `value` rounds to decodes outside [lo, hi] (a clamp
 * that falls between steps), the neighbouring step inside the clamp; when no step lies inside, `value` unchanged (the
 * nearest step is written, as before). f32 is returned unchanged. Every scalar write applies it after the clamp. */
float ck_quantise_in_clamp(float value, int encoding, float lo, float hi);

/* Intrinsic Y-X-Z Euler angles in radians. */
typedef struct ck_euler {
    float yaw;
    float pitch;
    float roll;
} ck_euler;

/* Quaternion (x, y, z, w) to yaw/pitch/roll: normalised first; a zero or non-finite quaternion gives 0/0/0; pitch is
 * clamped to +/-pi/2 at the pole. */
ck_euler ck_quat_to_euler_yxz(float x, float y, float z, float w);

/* Hamilton product a (x) b, quaternions as {x, y, z, w}. */
void ck_quat_mul(const float a[4], const float b[4], float out[4]);

/* The rotation relative to the reference: out = conj(ref) (x) q. */
void ck_quat_relative(const float ref[4], const float q[4], float out[4]);

/* Fold v into [w.lo, w.lo + w.period); period 0 returns v. With {360, 0} it folds an angle in degrees. */
float ck_wrap_value(float v, ck_wrap w);

/* The shortest arc of a difference in the wrap's period (remainderf); period 0 returns d. */
float ck_wrap_arc(float d, ck_wrap w);

/* 3x3 rotations, row-major m[r * 3 + c]. */
void ck_mat3_mul(const float a[9], const float b[9], float out[9]); /* out = a . b (out may not alias a or b) */
void ck_mat3_transpose(const float a[9], float out[9]);
void ck_mat3_from_euler_yxz(float yaw, float pitch, float roll, float out[9]); /* Ry . Rx . Rz */

/* std::clamp's float semantics: (v < lo) ? lo : (hi < v) ? hi : v. A NaN v comes back as NaN. */
float ck_clampf(float v, float lo, float hi);

#ifdef __cplusplus
}
#endif

#endif /* CAMKIT_CK_MATH_H */
