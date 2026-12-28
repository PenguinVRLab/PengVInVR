/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
#ifndef CAMKIT_CK_TYPES_H
#define CAMKIT_CK_TYPES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CK_MAX_OPS 32
#define CK_MAX_GUARDS 16
#define CK_MAX_SCENES 8
#define CK_MAX_HOPS 8
#define CK_MAX_MATRIX_OPS 8
#define CK_MAX_PATTERN 128
#define CK_SCAN_RETRY_TICKS 60u

typedef struct ck_host {
    uint32_t struct_size;
    void *ctx;
    int (*read)(void *ctx, uint32_t addr, int width, uint32_t *out);
    int (*write)(void *ctx, uint32_t addr, int width, uint32_t bits);
    uint32_t addr_lo;
    uint32_t addr_hi;
    int (*read_block)(void *ctx, uint32_t addr, uint32_t len, const uint8_t **view);
} ck_host;

typedef enum ck_encoding {
    CK_ENC_F32 = 0,
    CK_ENC_S16Q12 = 1,
    CK_ENC_S16 = 2,
    CK_ENC_S32 = 3,
    CK_ENC_F32HI = 4
} ck_encoding;

typedef struct ck_wrap {
    float period;
    float lo;
} ck_wrap;

#ifdef __cplusplus
}
#endif

#endif
