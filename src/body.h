// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The character's body turns with the player's view. The game turns a body that stands by
// steps of its own, late and at its own speed; while the look follows the head or the gun (aim_core.h), the body is put where the look is instead.
#ifndef PVVR_BODY_H
#define PVVR_BODY_H

#include <stdbool.h>

// ---- Script thread
bool body_free(void);       // nothing else has the character's body: no climbing, falling, swimming and the like
void body_tick(double dt);  // once per game frame, after aim_tick

#endif
