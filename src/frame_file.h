// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// A .pvvr file: this header, then the colour, depth and motion texels, rows packed, little-endian.
#ifndef PVVR_FRAME_FILE_H
#define PVVR_FRAME_FILE_H

#include <stdint.h>

#define PVVR_MAGIC {'P', 'V', 'V', 'R', '0', '0', '0', '1'}

typedef struct {
    char magic[8];
    uint32_t width, height;
    uint32_t colour_format, depth_format, motion_format; // VkFormat
    uint32_t reserved;
    uint64_t colour_bytes, depth_bytes, motion_bytes;
} pvvr_header;

_Static_assert(sizeof(pvvr_header) == 56, "the file header's size is part of the format");

static inline uint64_t pvvr_payload(const pvvr_header *h) {
    return h->colour_bytes + h->depth_bytes + h->motion_bytes;
}

#endif
