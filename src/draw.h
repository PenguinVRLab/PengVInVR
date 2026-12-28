// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PVVR_DRAW_H
#define PVVR_DRAW_H

#include "controllers.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

typedef struct drawing drawing;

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

const XrCompositionLayerQuad *draw_frame(drawing **d, const draw_ground *g, XrTime at);

bool draw_refused(drawing *d, XrResult why);

void draw_drop(drawing **d, const draw_ground *g);

#endif
