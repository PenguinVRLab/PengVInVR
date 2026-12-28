// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Is a function of the game the one this was made for?
#ifndef CODE_IS_H
#define CODE_IS_H
#include "module.h"

// Whether the first `bytes` of a function of the game, 16 at most, are those this was made for: by their checksum (FNV-1a, 64 bits), so that
// nothing of the game itself is in here. `got` has them then, or is NULL.
static inline bool code_is(uint32_t at, size_t bytes, uint64_t sum, uint8_t *got) {
    uint8_t is[16];
    if (bytes > sizeof is || !host->memory.read(host->title_base + at, is, bytes)) return false;
    uint64_t of = 0xCBF29CE484222325u;
    for (size_t i = 0; i < bytes; i++) {
        of = (of ^ is[i]) * 0x100000001B3u;
        if (got) got[i] = is[i];
    }
    return of == sum;
}

#endif
