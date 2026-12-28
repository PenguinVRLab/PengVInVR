// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The drawn hands as a layer over the game's screen (draw.c). The headset's thread only, and nothing in here waits.
#ifndef PVVR_DRAW_H
#define PVVR_DRAW_H

#include "controllers.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

typedef struct drawing drawing; // one session's; NULL to begin with

// What the screen already has.
typedef struct {
    PFN_xrGetInstanceProcAddr get;
    XrInstance instance;
    XrSystemId system;
    XrSession session;
    XrSpace room;
    const controllers *hands;
    VkInstance vk_instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    VkCommandPool pool;
    VkFormat format;
} draw_ground;

// Between xrBeginFrame and xrEndFrame: what to hand in over the screen, one for the left eye and one for the right, or NULL. They
// stay the drawing's. Not one projection layer: beside one, WiVRn cuts the screen to the angles of the first projection layer.
// In first person, where the game's picture is all around, the reload's things are painted into that instead (paint.h).
const XrCompositionLayerQuad *draw_frame(drawing **d, const draw_ground *g, XrTime at);

// xrEndFrame refused a frame with this layer in it. True: the layer may be why; there will be none for a while.
bool draw_refused(drawing *d, XrResult why);

// With the card at rest and the session still there.
void draw_drop(drawing **d, const draw_ground *g);

#endif
