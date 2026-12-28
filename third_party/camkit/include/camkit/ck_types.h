/* SPDX-FileCopyrightText: 2026 Patrick Carey
 * SPDX-License-Identifier: MIT
 */
/* ck_types.h — camkit's boundary: the host callbacks, the encodings, the wrap, the limits. Plain C99, POD only.
 *
 * camkit never touches guest memory itself. Every read and write goes through ck_host, and byte order, address
 * masking and halfword placement are the host's, inside its callbacks.
 */
#ifndef CAMKIT_CK_TYPES_H
#define CAMKIT_CK_TYPES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed maxima. A profile over a maximum is the host loader's to refuse; camkit never
 * truncates silently: ck_profile_check() names the first field over its maximum. */
#define CK_MAX_OPS 32
#define CK_MAX_GUARDS 16
#define CK_MAX_SCENES 8
#define CK_MAX_HOPS 8
#define CK_MAX_MATRIX_OPS 8
#define CK_MAX_PATTERN 128      /* AOB signature bytes */
#define CK_SCAN_RETRY_TICKS 60u /* a failed AOB scan is retried after this many ticks */

/* The host. read/write return 0 on success, non-zero when the address cannot be accessed (camkit then treats the
 * value as unreadable: the op writes nothing, the guard fails). width is 1, 2 or 4 bytes; `bits` and `*out` carry the
 * value in the low `width` bytes, in host order (the host splices a halfword into its own word layout).
 *
 * [addr_lo, addr_hi) is the window every address camkit computes must lie in. A pointer read from the guest is a link only when it is
 * non-zero, 4-byte aligned and inside the window. */
typedef struct ck_host {
    uint32_t struct_size; /* sizeof(ck_host): checked by the engine */
    void *ctx;
    int (*read)(void *ctx, uint32_t addr, int width, uint32_t *out);
    int (*write)(void *ctx, uint32_t addr, int width, uint32_t bits);
    uint32_t addr_lo;
    uint32_t addr_hi; /* exclusive; 0 means 2^32 */
    /* Optional (NULL: a CK_BASE_SCAN base never resolves): a read-only view of `len` guest bytes at `addr`, for the
     * AOB scan. Returns 0 and sets *view, or non-zero. */
    int (*read_block)(void *ctx, uint32_t addr, uint32_t len, const uint8_t **view);
} ck_host;

/* Encodings. Every encoding decodes, so delta and anchored work on every one. */
typedef enum ck_encoding {
    CK_ENC_F32 = 0,    /* IEEE f32, 4 bytes */
    CK_ENC_S16Q12 = 1, /* value x 4096, rounded, saturated, 2 bytes */
    CK_ENC_S16 = 2,    /* value rounded, saturated, 2 bytes */
    CK_ENC_S32 = 3,    /* value rounded, saturated, 4 bytes */
    CK_ENC_F32HI = 4   /* the upper half of an f32 (a lui immediate), 2 bytes, written only when it differs */
} ck_encoding;

/* Wrap {period, lo}: a wrapped value folds into [lo, lo + period). period 0 = no wrap. */
typedef struct ck_wrap {
    float period;
    float lo;
} ck_wrap;

#ifdef __cplusplus
}
#endif

#endif /* CAMKIT_CK_TYPES_H */
