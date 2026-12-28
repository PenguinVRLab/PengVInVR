// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Where the headset or the glasses are reached, and how their service is started (runtime.c).
#ifndef PVVR_RUNTIME_H
#define PVVR_RUNTIME_H

#include "module.h"

#include <openxr/openxr.h>

// The "Headset" setting, in the order the player sees it.
enum { RUNTIME_ANY, RUNTIME_WIVRN, RUNTIME_GLASSES, RUNTIME_SYSTEM, RUNTIME_KINDS };

// The next runtime to try, from *at = 0 on; NULL: there is no other. *name is what to call it. *why is set when a service
// runs but cannot be used.
PFN_xrGetInstanceProcAddr runtime_next(unsigned *at, uint32_t wanted, const char *module_folder, const char **name,
                                       const char **why);

// Starts the service the setting asks for, for as long as this process runs. For when none runs. What it is doing, to be
// told to the player, or why it does nothing; *starting says which.
const char *runtime_start(uint32_t wanted, const char *module_folder, bool *starting);

// The game's sound to the headset's own speaker, or back to where the system has it. through: the name runtime_next gave.
void runtime_sound(const char *through, const char *module_folder, bool on);

#endif
