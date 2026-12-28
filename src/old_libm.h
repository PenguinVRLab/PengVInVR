// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#define OLD(name) __asm__(".symver " #name "," #name "@GLIBC_2.2.5");
OLD(acosf) OLD(asinf) OLD(atan2f) OLD(coshf) OLD(fmod) OLD(fmodf) OLD(hypot) OLD(hypotf) OLD(log10f) OLD(remainder)
OLD(remainderf) OLD(sinhf) OLD(sqrtf) OLD(tanhf)
#undef OLD
