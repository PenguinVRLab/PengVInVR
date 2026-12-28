/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* hk_mat.h — internal: small vector and column-major 4x4 helpers (Rodrigues'
 * rotation, the quaternion's rotation matrix, the rigid inverse). Not a public header. */
#ifndef HANDSKIT_HK_MAT_H
#define HANDSKIT_HK_MAT_H

#include <math.h>
#include <string.h>

#define HK_PI_F 3.14159265358979323846f

static inline void hk_v3_set(float o[3], float x, float y, float z)
{
    o[0] = x;
    o[1] = y;
    o[2] = z;
}
static inline void hk_v3_sub(const float a[3], const float b[3], float o[3])
{
    hk_v3_set(o, a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}
static inline void hk_v3_add(const float a[3], const float b[3], float o[3])
{
    hk_v3_set(o, a[0] + b[0], a[1] + b[1], a[2] + b[2]);
}
static inline void hk_v3_scale(const float a[3], float s, float o[3])
{
    hk_v3_set(o, a[0] * s, a[1] * s, a[2] * s);
}
static inline float hk_v3_dot(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
static inline void hk_v3_cross(const float a[3], const float b[3], float o[3])
{
    float r[3];
    r[0] = a[1] * b[2] - a[2] * b[1];
    r[1] = a[2] * b[0] - a[0] * b[2];
    r[2] = a[0] * b[1] - a[1] * b[0];
    memcpy(o, r, sizeof(r));
}
/* Normalised; a vector shorter than 1e-12 becomes zero. */
static inline void hk_v3_norm(const float a[3], float o[3])
{
    const float l = sqrtf(hk_v3_dot(a, a));
    if (l > 1e-12f) {
        hk_v3_scale(a, 1.0f / l, o);
    } else {
        hk_v3_set(o, 0.0f, 0.0f, 0.0f);
    }
}

static inline void hk_m4_identity(float m[16])
{
    int i;
    for (i = 0; i < 16; i++) {
        m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    }
}
/* o = a x b; o may alias a or b. */
static inline void hk_m4_mul(const float a[16], const float b[16], float o[16])
{
    float r[16];
    int c, row, k;
    for (c = 0; c < 4; c++) {
        for (row = 0; row < 4; row++) {
            float s = 0.0f;
            for (k = 0; k < 4; k++) {
                s += a[k * 4 + row] * b[c * 4 + k];
            }
            r[c * 4 + row] = s;
        }
    }
    memcpy(o, r, sizeof(r));
}
static inline void hk_m4_translation(const float t[3], float m[16])
{
    hk_m4_identity(m);
    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
}
/* Rotation of `radians` about the axis (normalised here), right-handed. */
static inline void hk_m4_rotation(const float axis[3], float radians, float m[16])
{
    float a[3];
    const float c = cosf(radians), s = sinf(radians), t = 1.0f - c;
    hk_v3_norm(axis, a);
    hk_m4_identity(m);
    m[0] = t * a[0] * a[0] + c;
    m[1] = t * a[0] * a[1] + s * a[2];
    m[2] = t * a[0] * a[2] - s * a[1];
    m[4] = t * a[0] * a[1] - s * a[2];
    m[5] = t * a[1] * a[1] + c;
    m[6] = t * a[1] * a[2] + s * a[0];
    m[8] = t * a[0] * a[2] + s * a[1];
    m[9] = t * a[1] * a[2] - s * a[0];
    m[10] = t * a[2] * a[2] + c;
}
static inline void hk_m4_point(const float m[16], const float p[3], float o[3])
{
    float r[3];
    r[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    r[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    r[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
    memcpy(o, r, sizeof(r));
}
static inline void hk_m4_dir(const float m[16], const float d[3], float o[3])
{
    float r[3];
    r[0] = m[0] * d[0] + m[4] * d[1] + m[8] * d[2];
    r[1] = m[1] * d[0] + m[5] * d[1] + m[9] * d[2];
    r[2] = m[2] * d[0] + m[6] * d[1] + m[10] * d[2];
    memcpy(o, r, sizeof(r));
}
static inline void hk_m4_from_basis(const float x[3], const float y[3], const float z[3], const float o[3], float m[16])
{
    m[0] = x[0], m[1] = x[1], m[2] = x[2], m[3] = 0.0f;
    m[4] = y[0], m[5] = y[1], m[6] = y[2], m[7] = 0.0f;
    m[8] = z[0], m[9] = z[1], m[10] = z[2], m[11] = 0.0f;
    m[12] = o[0], m[13] = o[1], m[14] = o[2], m[15] = 1.0f;
}
/* The inverse of a rigid transform: the rotation transposed, the translation -R^T t. o may not alias m. */
static inline void hk_m4_rigid_inverse(const float m[16], float o[16])
{
    int c, row;
    float t[3], ti[3];
    hk_m4_identity(o);
    for (c = 0; c < 3; c++) {
        for (row = 0; row < 3; row++) {
            o[c * 4 + row] = m[row * 4 + c];
        }
    }
    hk_v3_set(t, m[12], m[13], m[14]);
    hk_m4_dir(o, t, ti);
    o[12] = -ti[0];
    o[13] = -ti[1];
    o[14] = -ti[2];
}
/* The rotation matrix of the unit quaternion (x, y, z, w), row-major R[r][c]. */
static inline void hk_quat_r33(const float q[4], float R[3][3])
{
    const float xx = q[0] * q[0], yy = q[1] * q[1], zz = q[2] * q[2];
    const float xy = q[0] * q[1], xz = q[0] * q[2], yz = q[1] * q[2];
    const float wx = q[3] * q[0], wy = q[3] * q[1], wz = q[3] * q[2];
    R[0][0] = 1.0f - 2.0f * (yy + zz), R[0][1] = 2.0f * (xy - wz), R[0][2] = 2.0f * (xz + wy);
    R[1][0] = 2.0f * (xy + wz), R[1][1] = 1.0f - 2.0f * (xx + zz), R[1][2] = 2.0f * (yz - wx);
    R[2][0] = 2.0f * (xz - wy), R[2][1] = 2.0f * (yz + wx), R[2][2] = 1.0f - 2.0f * (xx + yy);
}

#endif /* HANDSKIT_HK_MAT_H */
