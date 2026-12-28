/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* ck_math.c — encodings, the head decomposition, the reference, the wrap (ck_math.h). */
#include "camkit/ck_math.h"

#include <math.h>
#include <string.h>

#pragma STDC FP_CONTRACT OFF

static uint32_t f2u(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static float u2f(uint32_t u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

/* Round to nearest (half away from zero) with saturation to [lo, hi], clamped in double BEFORE the conversion. */
static long long saturate_round(float v, double lo, double hi)
{
    double d = (double)v;
    if (d < lo)
        d = lo;
    if (hi < d)
        d = hi;
    return llround(d);
}

int ck_enc_width(int encoding)
{
    switch (encoding) {
    case CK_ENC_F32:
    case CK_ENC_S32:
        return 4;
    case CK_ENC_S16Q12:
    case CK_ENC_S16:
    case CK_ENC_F32HI:
        return 2;
    default:
        return 0;
    }
}

uint16_t ck_f32hi_from_float(float value)
{
    return (uint16_t)((f2u(value) + 0x8000u) >> 16);
}

float ck_float_from_f32hi(uint16_t hi)
{
    return u2f((uint32_t)hi << 16);
}

uint32_t ck_encode_bits(float value, int encoding)
{
    switch (encoding) {
    case CK_ENC_F32:
        return f2u(value);
    case CK_ENC_S16Q12:
        return (uint32_t)(uint16_t)(int16_t)saturate_round(value * 4096.0f, -32768.0, 32767.0);
    case CK_ENC_S16:
        return (uint32_t)(uint16_t)(int16_t)saturate_round(value, -32768.0, 32767.0);
    case CK_ENC_S32:
        return (uint32_t)(int32_t)saturate_round(value, -2147483648.0, 2147483647.0);
    case CK_ENC_F32HI:
        return ck_f32hi_from_float(value);
    default:
        return 0;
    }
}

static float decode_bits(uint32_t bits, int encoding)
{
    switch (encoding) {
    case CK_ENC_S16Q12:
        return (float)(int16_t)(uint16_t)bits * (1.0f / 4096.0f);
    case CK_ENC_S16:
        return (float)(int16_t)(uint16_t)bits;
    case CK_ENC_S32:
        return (float)(int32_t)bits;
    case CK_ENC_F32HI:
        return ck_float_from_f32hi((uint16_t)bits);
    default:
        return u2f(bits);
    }
}

float ck_quantise_in_clamp(float value, int encoding, float lo, float hi)
{
    uint32_t bits;
    float d, c;
    int up;
    if (!isfinite(value) || encoding == CK_ENC_F32 || ck_enc_width(encoding) == 0)
        return value;
    bits = ck_encode_bits(value, encoding);
    d = decode_bits(bits, encoding);
    if (hi < d)
        up = 0;
    else if (d < lo)
        up = 1;
    else
        return value;
    switch (encoding) {
    case CK_ENC_S16Q12:
    case CK_ENC_S16: {
        long n = (long)(int16_t)(uint16_t)bits;
        if (up ? n == 32767L : n == -32768L)
            return value;
        n += up ? 1L : -1L;
        c = encoding == CK_ENC_S16 ? (float)n : (float)n * (1.0f / 4096.0f);
        break;
    }
    case CK_ENC_S32: {
        long long n = (long long)(int32_t)bits;
        if (up ? n == 2147483647LL : n == -2147483647LL - 1LL)
            return value;
        n += up ? 1LL : -1LL;
        c = (float)n;
        break;
    }
    default: { /* CK_ENC_F32HI: step the halfword's magnitude */
        const uint32_t hb = bits & 0xFFFFu;
        const int neg = (hb & 0x8000u) != 0;
        uint32_t nb;
        if (up)
            nb = !neg ? hb + 1u : (hb == 0x8000u ? 0x0001u : hb - 1u);
        else
            nb = neg ? hb + 1u : (hb == 0x0000u ? 0x8001u : hb - 1u);
        c = ck_float_from_f32hi((uint16_t)nb);
        break;
    }
    }
    if (!isfinite(c) || c < lo || hi < c || decode_bits(ck_encode_bits(c, encoding), encoding) != c)
        return value;
    return c;
}

int ck_encode_write(const ck_host *h, uint32_t addr, float value, int encoding)
{
    const int width = ck_enc_width(encoding);
    uint32_t bits;
    if (!isfinite(value) || width == 0 || !h || !h->write)
        return 0;
    bits = ck_encode_bits(value, encoding);
    if (encoding == CK_ENC_F32HI && h->read) {
        uint32_t now = 0;
        if (h->read(h->ctx, addr, 2, &now) == 0 && (now & 0xFFFFu) == bits)
            return 0; /* the same halfword: no write, so a recompiled block is not thrown away every frame */
    }
    h->write(h->ctx, addr, width, bits);
    return 1;
}

int ck_decode_read(const ck_host *h, uint32_t addr, int encoding, float *out)
{
    const int width = ck_enc_width(encoding);
    uint32_t raw = 0;
    float v;
    if (width == 0 || !h || !h->read || h->read(h->ctx, addr, width, &raw) != 0)
        return 0;
    switch (encoding) {
    case CK_ENC_F32:
        v = u2f(raw);
        break;
    case CK_ENC_S16Q12:
        v = (float)(int16_t)(uint16_t)raw * (1.0f / 4096.0f);
        break;
    case CK_ENC_S16:
        v = (float)(int16_t)(uint16_t)raw;
        break;
    case CK_ENC_S32:
        v = (float)(int32_t)raw;
        break;
    case CK_ENC_F32HI:
        v = ck_float_from_f32hi((uint16_t)raw);
        break;
    default:
        return 0;
    }
    if (!isfinite(v))
        return 0;
    *out = v;
    return 1;
}

ck_euler ck_quat_to_euler_yxz(float x, float y, float z, float w)
{
    ck_euler e = {0.0f, 0.0f, 0.0f};
    const float n2 = x * x + y * y + z * z + w * w;
    float inv, sinp;
    if (!isfinite(n2) || n2 < 1e-12f)
        return e;
    inv = 1.0f / sqrtf(n2);
    x *= inv;
    y *= inv;
    z *= inv;
    w *= inv;
    sinp = 2.0f * (w * x - y * z);
    if (fabsf(sinp) >= 1.0f)
        e.pitch = copysignf(CK_PI_F * 0.5f, sinp);
    else
        e.pitch = asinf(sinp);
    e.yaw = atan2f(2.0f * (w * y + x * z), 1.0f - 2.0f * (x * x + y * y));
    e.roll = atan2f(2.0f * (w * z + x * y), 1.0f - 2.0f * (x * x + z * z));
    return e;
}

void ck_quat_mul(const float a[4], const float b[4], float out[4])
{
    const float ax = a[0], ay = a[1], az = a[2], aw = a[3];
    const float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    out[0] = aw * bx + ax * bw + ay * bz - az * by;
    out[1] = aw * by - ax * bz + ay * bw + az * bx;
    out[2] = aw * bz + ax * by - ay * bx + az * bw;
    out[3] = aw * bw - ax * bx - ay * by - az * bz;
}

void ck_quat_relative(const float ref[4], const float q[4], float out[4])
{
    const float conj[4] = {-ref[0], -ref[1], -ref[2], ref[3]};
    ck_quat_mul(conj, q, out);
}

float ck_wrap_value(float v, ck_wrap w)
{
    if (!(w.period > 0.0f))
        return v;
    if (w.lo == 0.0f) {
        /* Exactly this (no subtraction of 0, so a -0 stays -0) */
        v = fmodf(v, w.period);
        return (v < 0.0f) ? v + w.period : v;
    }
    v = fmodf(v - w.lo, w.period);
    if (v < 0.0f)
        v += w.period;
    return v + w.lo;
}

float ck_wrap_arc(float d, ck_wrap w)
{
    if (!(w.period > 0.0f))
        return d;
    return remainderf(d, w.period);
}

void ck_mat3_mul(const float a[9], const float b[9], float out[9])
{
    int i, j, k;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++) {
            float s = 0.0f;
            for (k = 0; k < 3; k++)
                s += a[i * 3 + k] * b[k * 3 + j];
            out[i * 3 + j] = s;
        }
}

void ck_mat3_transpose(const float a[9], float out[9])
{
    int i, j;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++)
            out[i * 3 + j] = a[j * 3 + i];
}

void ck_mat3_from_euler_yxz(float yaw, float pitch, float roll, float out[9])
{
    const float cy = cosf(yaw), sy = sinf(yaw);
    const float cx = cosf(pitch), sx = sinf(pitch);
    const float cz = cosf(roll), sz = sinf(roll);
    const float ry[9] = {cy, 0.0f, sy, 0.0f, 1.0f, 0.0f, -sy, 0.0f, cy};
    const float rx[9] = {1.0f, 0.0f, 0.0f, 0.0f, cx, -sx, 0.0f, sx, cx};
    const float rz[9] = {cz, -sz, 0.0f, sz, cz, 0.0f, 0.0f, 0.0f, 1.0f};
    float yx[9];
    ck_mat3_mul(ry, rx, yx);
    ck_mat3_mul(yx, rz, out);
}

float ck_clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : (hi < v) ? hi : v;
}
