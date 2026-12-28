// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_RUNTIME_H
#define PVVR_RUNTIME_H

#include "module.h"

#include <openxr/openxr.h>

enum { RUNTIME_ANY, RUNTIME_WIVRN, RUNTIME_GLASSES, RUNTIME_SYSTEM, RUNTIME_KINDS };

PFN_xrGetInstanceProcAddr runtime_next(unsigned *at, uint32_t wanted, const char *module_folder, const char **name,
                                       const char **why);

const char *runtime_start(uint32_t wanted, const char *module_folder, bool *starting);

void runtime_sound(const char *through, const char *module_folder, bool on);

#endif
