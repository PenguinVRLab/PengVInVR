// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The drawn hands: one swapchain with a layer for each eye, drawn on the screen's own device and queue and handed in as a
// projection layer over the screen. The game's picture comes first: nothing here waits, and whatever fails ends the hands
// for this session and nothing else.

#define _GNU_SOURCE
#include "draw.h"
#include "module.h"
#include "scene.h"

#include "hk_nearfield.h"

#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr_platform.h>

#include "shaders.h"

#define SCALE 0.75f     // of the size the runtime recommends for an eye
#define MOST 1600u      // pixels a side
#define NEAR 0.03f      // metres
#define FAR 10.0f
#define SLOTS 3         // frames the card may be behind
#define STAND_IN_NS (250000000) // how old an image may be that stands in for a new one
#define FAULTS 100      // frames in a row that may fail
#define TRIES 5         // set-ups that may fail,
#define FORGET_NS 10000000000 // and after this long without a failure they are forgotten
#define KEEP_NS 30000000000   // so long after the hands were last wanted the card keeps their images
#ifndef TRY_FRAMES
#define TRY_FRAMES 90   // from one that failed to the next
#endif
#define MARGIN 4        // pixels around what is drawn
#define AWAY 0.5f       // metres from the eye to where its picture of the hands stands
#define DEPTH VK_FORMAT_D16_UNORM

#define DRAW_XR(X)                                                                                                      \
    X(EnumerateViewConfigurationViews) X(LocateViews) X(LocateSpace) X(GetActionStateFloat) X(CreateSwapchain)           \
    X(DestroySwapchain) X(EnumerateSwapchainImages) X(AcquireSwapchainImage) X(WaitSwapchainImage) X(ReleaseSwapchainImage)
#define DRAW_VK(X)                                                                                                      \
    X(GetPhysicalDeviceMemoryProperties) X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) \
    X(CreateImageView) X(DestroyImageView) X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer)                 \
    X(DestroyFramebuffer) X(CreateShaderModule) X(DestroyShaderModule) X(CreatePipelineLayout) X(DestroyPipelineLayout)  \
    X(CreateGraphicsPipelines) X(DestroyPipeline) X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements)        \
    X(BindBufferMemory) X(AllocateMemory) X(FreeMemory) X(MapMemory) X(CreateFence) X(DestroyFence) X(GetFenceStatus)     \
    X(ResetFences) X(AllocateCommandBuffers) X(FreeCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) X(QueueSubmit) \
    X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdSetViewport) X(CmdSetScissor)                       \
    X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdPushConstants) X(CmdDrawIndexed)

struct drawing {
#define X(name) PFN_xr##name name;
    struct { DRAW_XR(X) } xr;
#undef X
#define X(name) PFN_vk##name name;
    struct { DRAW_VK(X) } vk;
#undef X
    bool failed;     // what is here cannot be used any more
    int tries, wait; // set-ups that failed, and frames until the next
    int step;   // of the set-up, one a frame
    int faults; // frames in a row that failed
    int64_t tried_at; // the last failure
    XrTime drawn_for, off_at; // the last image's moment; when the hands were first not wanted, or 0

    hk_hand_asset glove[2];
    bool has_glove[2];
    hands_reload_state reload;
    scene scene;
    float (*seen)[3]; // its corners as an eye sees them, see bounds

    VkRenderPass pass;
    VkPipelineLayout layout;
    VkPipeline pipeline[2]; // colour; and depth alone, for what is see-through
    uint32_t width, height; // of an eye
    XrSwapchain swapchain;
    XrSwapchainImageVulkan2KHR images[16];
    uint32_t image_count;
    VkImage smooth[2]; // four samples a pixel: colour, depth
    VkDeviceMemory smooth_memory[2];
    VkImageView smooth_view[2], view[16][2];
    VkFramebuffer target[16][2];
    VkBuffer shapes; // SLOTS times vertices, then indices
    VkDeviceMemory shapes_memory;
    uint8_t *mapped;
    VkFence done[SLOTS];
    VkCommandBuffer cmd[SLOTS];
    unsigned slot;

    bool acquired, has_layer;
    uint32_t index;
    XrCompositionLayerQuad layer[2]; // for each eye
};

typedef struct { float eye_from_room[16], eye_alpha[4], glow_gain[4]; } pushed;

#define SLOT_BYTES (SCENE_VERTICES * sizeof(hk_vertex) + SCENE_INDICES * sizeof(uint32_t))

#define XR(call) do { const XrResult r_ = d->xr.call; if (XR_FAILED(r_)) return failed("xr" #call, r_); } while (0)
#define VK(call) do { const VkResult r_ = d->vk.call; if (r_ != VK_SUCCESS) return failed("vk" #call, r_); } while (0)
static const char *failed(const char *call, int result) {
    static _Thread_local char line[96];
    snprintf(line, sizeof line, "%.*s: result %d", (int)strcspn(call, "("), call, result);
    return line;
}

// ---- Set-up, one step a frame

static const char *find_functions(drawing *d, const draw_ground *g) {
#define X(name)                                                                                                         \
    if (XR_FAILED(g->get(g->instance, "xr" #name, (PFN_xrVoidFunction *)&d->xr.name)) || !d->xr.name)                    \
        return "the runtime lacks xr" #name;
    DRAW_XR(X)
#undef X
    void *loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    PFN_vkGetInstanceProcAddr get = NULL;
    if (loader) *(void **)&get = dlsym(loader, "vkGetInstanceProcAddr");
    if (!get) return "no Vulkan loader";
#define X(name)                                                                                                         \
    if (!(d->vk.name = (PFN_vk##name)get(g->vk_instance, "vk" #name))) return "Vulkan lacks vk" #name;
    DRAW_VK(X)
#undef X
    d->scene.vertices = malloc(SCENE_VERTICES * sizeof *d->scene.vertices);
    d->scene.indices = malloc(SCENE_INDICES * sizeof *d->scene.indices);
    d->seen = malloc(SCENE_VERTICES * sizeof *d->seen);
    return d->scene.vertices && d->scene.indices && d->seen ? NULL : "out of memory";
}

// Without its glove a hand is drawn plainly, so this cannot fail.
static void load_glove(drawing *d, int side) {
    char path[4200], why[128] = "it cannot be read";
    snprintf(path, sizeof path, "%s/gloves/glove-v1.1_%s.glb", hands_folder(), side ? "right" : "left");
    enum { LARGEST = 4 << 20 };
    FILE *file = fopen(path, "rb");
    uint8_t *bytes = file ? malloc(LARGEST) : NULL;
    const size_t length = bytes ? fread(bytes, 1, LARGEST, file) : 0;
    if (file) fclose(file);
    if (length && length < LARGEST && hk_gltf_load(bytes, length, side ? HK_RIGHT : HK_LEFT, &d->glove[side], why, sizeof why) == HK_OK) {
        d->has_glove[side] = scene_glove_fits(&d->glove[side], side, &d->scene);
        if (!d->has_glove[side]) snprintf(why, sizeof why, "it is not of a hand's size");
    }
    free(bytes);
    if (!d->has_glove[side]) say(PENGVIN_LOG_WARN, "hands: a plain hand instead of %s: %s", path, why);
}

static const char *make_pipeline(drawing *d, const draw_ground *g) {
    const VkSampleCountFlagBits four = VK_SAMPLE_COUNT_4_BIT;
    const VkAttachmentDescription parts[] = {
        {.format = g->format, .samples = four, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {.format = DEPTH, .samples = four, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL},
        // OpenXR takes a released colour image in this layout.
        {.format = g->format, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
    const VkAttachmentReference colour = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                depth = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL},
                                resolved = {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1,
                                      .pColorAttachments = &colour, .pResolveAttachments = &resolved, .pDepthStencilAttachment = &depth};
    // Both eyes and every frame draw in the same two images, one after the other.
    const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency after = {.srcSubpass = VK_SUBPASS_EXTERNAL, .srcStageMask = stages, .dstStageMask = stages,
                                       .srcAccessMask = writes, .dstAccessMask = writes | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                                                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
    const VkRenderPassCreateInfo pass = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 3, .pAttachments = parts,
                                         .subpassCount = 1, .pSubpasses = &sub, .dependencyCount = 1, .pDependencies = &after};
    VK(CreateRenderPass(g->device, &pass, NULL, &d->pass));
    const VkPushConstantRange range = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pushed)};
    const VkPipelineLayoutCreateInfo layout = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1,
                                               .pPushConstantRanges = &range};
    VK(CreatePipelineLayout(g->device, &layout, NULL, &d->layout));

    const VkShaderModuleCreateInfo code[2] = {
        {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof HANDS_VERT, .pCode = HANDS_VERT},
        {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof HANDS_FRAG, .pCode = HANDS_FRAG}};
    VkShaderModule shader[2] = {0};
    VkResult made = d->vk.CreateShaderModule(g->device, &code[0], NULL, &shader[0]);
    if (made == VK_SUCCESS) made = d->vk.CreateShaderModule(g->device, &code[1], NULL, &shader[1]);
    const VkPipelineShaderStageCreateInfo stage[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = shader[0], .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = shader[1], .pName = "main"}};
    const VkVertexInputBindingDescription vertices = {0, sizeof(hk_vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription fields[] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(hk_vertex, p)},
                                                        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(hk_vertex, n)},
                                                        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(hk_vertex, c)}};
    const VkPipelineVertexInputStateCreateInfo input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &vertices, .vertexAttributeDescriptionCount = 3, .pVertexAttributeDescriptions = fields};
    const VkPipelineInputAssemblyStateCreateInfo triangles = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                              .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkPipelineViewportStateCreateInfo viewport = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                                        .viewportCount = 1, .scissorCount = 1};
    const VkPipelineRasterizationStateCreateInfo raster = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                           .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1}; // the glove is open at the wrist
    const VkPipelineMultisampleStateCreateInfo samples = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                          .rasterizationSamples = four};
    const VkPipelineDepthStencilStateCreateInfo nearest = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                           .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE,
                                                           .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
    const VkPipelineColorBlendAttachmentState over = {
        .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_ONE, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = 0xf};
    const VkPipelineColorBlendAttachmentState nothing = {0};
    const VkPipelineColorBlendStateCreateInfo blend[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &over},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &nothing}};
    const VkDynamicState moving[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                                      .dynamicStateCount = 2, .pDynamicStates = moving};
    VkGraphicsPipelineCreateInfo info[2] = {{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stage, .pVertexInputState = &input,
        .pInputAssemblyState = &triangles, .pViewportState = &viewport, .pRasterizationState = &raster, .pMultisampleState = &samples,
        .pDepthStencilState = &nearest, .pColorBlendState = &blend[0], .pDynamicState = &dynamic, .layout = d->layout, .renderPass = d->pass}};
    info[1] = info[0];
    info[1].pColorBlendState = &blend[1];
    if (made == VK_SUCCESS) made = d->vk.CreateGraphicsPipelines(g->device, VK_NULL_HANDLE, 2, info, NULL, d->pipeline);
    d->vk.DestroyShaderModule(g->device, shader[0], NULL);
    d->vk.DestroyShaderModule(g->device, shader[1], NULL);
    return made == VK_SUCCESS ? NULL : failed("vkCreateGraphicsPipelines(", made);
}

static const char *take_memory(drawing *d, const draw_ground *g, VkMemoryRequirements needs, VkMemoryPropertyFlags want, VkDeviceMemory *into) {
    VkPhysicalDeviceMemoryProperties have;
    d->vk.GetPhysicalDeviceMemoryProperties(g->physical, &have);
    uint32_t type = 0;
    while (type < have.memoryTypeCount &&
           !((needs.memoryTypeBits >> type & 1) && (have.memoryTypes[type].propertyFlags & want) == want)) type++;
    if (type == have.memoryTypeCount) return "the card has no memory for it";
    const VkMemoryAllocateInfo info = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = needs.size, .memoryTypeIndex = type};
    VK(AllocateMemory(g->device, &info, NULL, into));
    return NULL;
}

static const char *make_swapchain(drawing *d, const draw_ground *g) {
    XrViewConfigurationView view[2] = {{.type = XR_TYPE_VIEW_CONFIGURATION_VIEW}, {.type = XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t count = 0;
    XR(EnumerateViewConfigurationViews(g->instance, g->system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &count, view));
    if (count != 2 || !view[0].recommendedImageRectWidth || !view[0].recommendedImageRectHeight) return "the runtime says no size for an eye";
    d->width = hk_nf_scaled_extent(view[0].recommendedImageRectWidth, SCALE);
    d->height = hk_nf_scaled_extent(view[0].recommendedImageRectHeight, SCALE);
    if (d->width > MOST) d->width = MOST;
    if (d->height > MOST) d->height = MOST;
    const XrSwapchainCreateInfo info = {
        .type = XR_TYPE_SWAPCHAIN_CREATE_INFO, .usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT,
        .format = g->format, .sampleCount = 1, .width = d->width, .height = d->height, .faceCount = 1, .arraySize = 2, .mipCount = 1};
    XR(CreateSwapchain(g->session, &info, &d->swapchain));
    for (int i = 0; i < 16; i++) d->images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR;
    XR(EnumerateSwapchainImages(d->swapchain, 16, &d->image_count, (XrSwapchainImageBaseHeader *)d->images));

    for (int i = 0; i < 2; i++) {
        const VkImageCreateInfo image = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = i ? DEPTH : g->format,
            .extent = {d->width, d->height, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_4_BIT,
            .usage = VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT |
                     (i ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)};
        VK(CreateImage(g->device, &image, NULL, &d->smooth[i]));
        VkMemoryRequirements needs;
        d->vk.GetImageMemoryRequirements(g->device, d->smooth[i], &needs);
        const char *why = take_memory(d, g, needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &d->smooth_memory[i]);
        if (why) return why;
        VK(BindImageMemory(g->device, d->smooth[i], d->smooth_memory[i], 0));
        const VkImageViewCreateInfo seen = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = d->smooth[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = image.format,
            .subresourceRange = {i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VK(CreateImageView(g->device, &seen, NULL, &d->smooth_view[i]));
    }
    for (uint32_t i = 0; i < d->image_count; i++)
        for (uint32_t eye = 0; eye < 2; eye++) {
            const VkImageViewCreateInfo seen = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = d->images[i].image, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = g->format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, eye, 1}};
            VK(CreateImageView(g->device, &seen, NULL, &d->view[i][eye]));
            const VkImageView parts[] = {d->smooth_view[0], d->smooth_view[1], d->view[i][eye]};
            const VkFramebufferCreateInfo target = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = d->pass, .attachmentCount = 3,
                                                    .pAttachments = parts, .width = d->width, .height = d->height, .layers = 1};
            VK(CreateFramebuffer(g->device, &target, NULL, &d->target[i][eye]));
        }
    return NULL;
}

static const char *make_slots(drawing *d, const draw_ground *g) {
    const VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SLOTS * SLOT_BYTES,
                                     .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VK(CreateBuffer(g->device, &info, NULL, &d->shapes));
    VkMemoryRequirements needs;
    d->vk.GetBufferMemoryRequirements(g->device, d->shapes, &needs);
    const char *why = take_memory(d, g, needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &d->shapes_memory);
    if (why) return why;
    VK(BindBufferMemory(g->device, d->shapes, d->shapes_memory, 0));
    VK(MapMemory(g->device, d->shapes_memory, 0, VK_WHOLE_SIZE, 0, (void **)&d->mapped));
    const VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    for (int i = 0; i < SLOTS; i++) VK(CreateFence(g->device, &fence, NULL, &d->done[i]));
    const VkCommandBufferAllocateInfo cmd = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g->pool,
                                             .commandBufferCount = SLOTS};
    VK(AllocateCommandBuffers(g->device, &cmd, d->cmd));
    return NULL;
}

static const char *set_up(drawing *d, const draw_ground *g) {
    switch (d->step++) {
    case 0: return find_functions(d, g);
    case 1: return load_glove(d, 0), NULL;
    case 2: return load_glove(d, 1), NULL;
    case 3: return make_pipeline(d, g);
    case 4: return make_swapchain(d, g);
    default: return make_slots(d, g);
    }
}
#define STEPS 6

// ---- A frame

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static float pressed(drawing *d, const draw_ground *g, XrAction action, int hand, float otherwise) {
    XrActionStateFloat state = {.type = XR_TYPE_ACTION_STATE_FLOAT};
    const XrActionStateGetInfo which = {.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = action, .subactionPath = g->hands->side[hand]};
    return XR_SUCCEEDED(d->xr.GetActionStateFloat(g->session, &which, &state)) && state.isActive ? state.currentState : otherwise;
}

// Both hands as the frame's own moment will have them; a hand counts by the rule controllers.c has.
static void see_hands(drawing *d, const draw_ground *g, XrTime at, scene_moment *m) {
    const XrSpaceLocationFlags all = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                     XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    for (int i = 0; i < 2; i++) {
        XrSpaceLocation l = {.type = XR_TYPE_SPACE_LOCATION};
        if (!g->hands->space[i] || XR_FAILED(d->xr.LocateSpace(g->hands->space[i], g->room, at, &l)))
            l.locationFlags = 0;
        const XrPosef *p = &l.pose;
        m->seen[i] = (l.locationFlags & all) == all &&
                     (sound((vec){p->position.x, p->position.y, p->position.z},
                                            (turn){p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w}));
        if (m->seen[i])
            m->hand[i] = (hk_pose){{p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w}, {p->position.x, p->position.y, p->position.z}};
        if (!m->seen[i]) continue;
        m->trigger[i] = pressed(d, g, g->hands->trigger, i, 0);
        m->squeeze[i] = pressed(d, g, g->hands->squeeze, i, m->trigger[i]); // a controller without a grip closes by its trigger
    }
}

typedef struct { int32_t x0, y0, x1, y1; } area;

// The pixels an eye needs, with a margin: the box around every triangle that is in view, cut at the near plane. Empty: none is.
static area bounds(const drawing *d, const float m[16]) {
    const scene *s = &d->scene;
    float (*const seen)[3] = d->seen; // x and y, divided by w for what is in front, and w
    for (uint32_t i = 0; i < s->vertex_count; i++) {
        const float *p = s->vertices[i].p, w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15], by = w > NEAR ? 1 / w : 1;
        for (int k = 0; k < 2; k++) seen[i][k] = (m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k]) * by;
        seen[i][2] = w;
    }
    float least[2] = {1, 1}, most[2] = {-1, -1};
    for (const scene_part *part = s->parts; part < s->parts + s->count; part++) {
        if (part->hides) continue;
        for (uint32_t n = 0; n + 2 < part->indices; n += 3) {
            const uint32_t *three = &s->indices[part->first_index + n];
            float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
            for (int i = 0; i < 3; i++) {
                const float *a = seen[part->first_vertex + three[i]], *b = seen[part->first_vertex + three[(i + 1) % 3]];
                const bool front = a[2] > NEAR;
                if (front)
                    for (int k = 0; k < 2; k++) low[k] = fminf(low[k], a[k]), high[k] = fmaxf(high[k], a[k]);
                if (front == (b[2] > NEAR)) continue;
                const float *in = front ? a : b, *out = front ? b : a, t = (NEAR - out[2]) / (in[2] - out[2]);
                for (int k = 0; k < 2; k++) { // where this edge goes through the near plane
                    const float at = (out[k] + t * (in[k] * in[2] - out[k])) / NEAR;
                    low[k] = fminf(low[k], at), high[k] = fmaxf(high[k], at);
                }
            }
            if (!(high[0] > -1 && high[1] > -1 && low[0] < 1 && low[1] < 1)) continue;
            for (int k = 0; k < 2; k++) least[k] = fminf(least[k], fmaxf(low[k], -1)), most[k] = fmaxf(most[k], fminf(high[k], 1));
        }
    }
    const float w = (float)d->width, h = (float)d->height;
    if (!(least[0] <= most[0] && least[1] <= most[1])) return (area){0};
    return (area){(int32_t)fmaxf((least[0] + 1) / 2 * w - MARGIN, 0), (int32_t)fmaxf((least[1] + 1) / 2 * h - MARGIN, 0),
                  (int32_t)fminf((most[0] + 1) / 2 * w + 1 + MARGIN, w), (int32_t)fminf((most[1] + 1) / 2 * h + 1 + MARGIN, h)};
}

// The commands for one eye. What is handed in is `a`; a little more around it is cleared, as its edge is sampled.
static void draw_eye(drawing *d, VkCommandBuffer cmd, int eye, area a, const float m[16], const XrVector3f *from) {
    const int32_t w = (int32_t)d->width, h = (int32_t)d->height;
    const area c = {a.x0 > 1 ? a.x0 - 2 : 0, a.y0 > 1 ? a.y0 - 2 : 0, a.x1 < w - 1 ? a.x1 + 2 : w, a.y1 < h - 1 ? a.y1 + 2 : h};
    const VkRect2D part = {{c.x0, c.y0}, {(uint32_t)(c.x1 - c.x0), (uint32_t)(c.y1 - c.y0)}};
    const VkClearValue clear[3] = {{.color = {{0, 0, 0, 0}}}, {.depthStencil = {1, 0}}};
    const VkRenderPassBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = d->pass,
                                         .framebuffer = d->target[d->index][eye], .renderArea = part, .clearValueCount = 3, .pClearValues = clear};
    d->vk.CmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    d->vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipeline[0]);
    d->vk.CmdSetScissor(cmd, 0, 1, &part);
    const VkDeviceSize vertices = d->slot * SLOT_BYTES, indices = vertices + SCENE_VERTICES * sizeof(hk_vertex);
    d->vk.CmdBindVertexBuffers(cmd, 0, 1, &d->shapes, &vertices);
    d->vk.CmdBindIndexBuffer(cmd, d->shapes, indices, VK_INDEX_TYPE_UINT32);
    for (int i = 0; i < d->scene.count; i++) {
        const scene_part *p = &d->scene.parts[i];
        pushed push = {.eye_alpha = {from->x, from->y, from->z, p->alpha}, .glow_gain = {p->glow, p->gain}};
        memcpy(push.eye_from_room, m, sizeof push.eye_from_room);
        d->vk.CmdPushConstants(cmd, d->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
        const VkViewport nearest = {0, 0, (float)w, (float)h, 0, p->front ? 0.1f : 1}; // nearer than all that is not
        d->vk.CmdSetViewport(cmd, 0, 1, &nearest);
        if (p->hides) {
            d->vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipeline[1]);
            d->vk.CmdDrawIndexed(cmd, p->indices, 1, p->first_index, (int32_t)p->first_vertex, 0);
            d->vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipeline[0]);
            continue;
        }
        if (p->alpha < 1) { // its nearest surface first, so that it is seen through once, not once for each wall
            d->vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipeline[1]);
            d->vk.CmdDrawIndexed(cmd, p->indices, 1, p->first_index, (int32_t)p->first_vertex, 0);
            d->vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipeline[0]);
        }
        d->vk.CmdDrawIndexed(cmd, p->indices, 1, p->first_index, (int32_t)p->first_vertex, 0);
    }
    d->vk.CmdEndRenderPass(cmd);
}

// Draws and hands in one image. d->has_layer tells whether there is one to show.
static const char *render(drawing *d, const draw_ground *g, XrTime at, hands_show show) {
    const bool had = d->has_layer;
    d->has_layer = false;
    scene_moment m = {.glove = {d->has_glove[0] ? &d->glove[0] : NULL, d->has_glove[1] ? &d->glove[1] : NULL}, .now = now_ns()};
    see_hands(d, g, at, &m);
    hands_see_reload(&d->reload);
    m.reload = d->reload;
    m.click = hands_see_click();
    m.show = show;
    if (!m.seen[0] && !m.seen[1] && !m.click.dpad && !m.click.wheel) return NULL;

    XrView view[2] = {{.type = XR_TYPE_VIEW}, {.type = XR_TYPE_VIEW}};
    const XrViewLocateInfo locate = {.type = XR_TYPE_VIEW_LOCATE_INFO, .viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     .displayTime = at, .space = g->room};
    XrViewState state = {.type = XR_TYPE_VIEW_STATE};
    uint32_t count = 0;
    XR(LocateViews(g->session, &locate, &state, 2, &count, view));
    const XrViewStateFlags valid = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
    if (count != 2 || (state.viewStateFlags & valid) != valid) return NULL;
    const XrVector3f *l = &view[0].pose.position, *r = &view[1].pose.position;
    m.head[0] = (l->x + r->x) / 2, m.head[1] = (l->y + r->y) / 2, m.head[2] = (l->z + r->z) / 2;
    const XrQuaternionf *looks = &view[0].pose.orientation;
    m.turn[0] = looks->x, m.turn[1] = looks->y, m.turn[2] = looks->z, m.turn[3] = looks->w;
    scene_build(&m, &d->scene);

    float matrix[2][16];
    area a[2];
    for (int eye = 0; eye < 2; eye++) {
        const XrPosef *p = &view[eye].pose;
        const XrFovf *f = &view[eye].fov;
        float to_eye[16], onto[16];
        hk_nf_view_matrix(&(hk_pose){{p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w},
                                     {p->position.x, p->position.y, p->position.z}}, to_eye);
        hk_nf_projection(&(hk_fov){f->angleLeft, f->angleRight, f->angleUp, f->angleDown}, NEAR, FAR, onto);
        hk_nf_mat_mul(onto, to_eye, matrix[eye]);
        a[eye] = bounds(d, matrix[eye]);
    }
    const bool any[2] = {a[0].x1 > a[0].x0 && a[0].y1 > a[0].y0, a[1].x1 > a[1].x0 && a[1].y1 > a[1].y0};
    if (!any[0] && !any[1]) return NULL;
    for (int eye = 0; eye < 2; eye++)
        if (!any[eye]) a[eye] = (area){0, 0, 8, 8}; // an empty corner

    // The card or the runtime is behind: the last image once more, or none.
    const bool stands_in = had && at - d->drawn_for < STAND_IN_NS;
    const VkResult done = d->vk.GetFenceStatus(g->device, d->done[d->slot]);
    if (done == VK_NOT_READY) return d->has_layer = stands_in, NULL;
    if (done != VK_SUCCESS) return failed("vkGetFenceStatus(", done);
    if (!d->acquired) XR(AcquireSwapchainImage(d->swapchain, NULL, &d->index));
    d->acquired = true;
    const XrSwapchainImageWaitInfo now = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, .timeout = 0};
    const XrResult ready = d->xr.WaitSwapchainImage(d->swapchain, &now);
    if (ready == XR_TIMEOUT_EXPIRED) return d->has_layer = stands_in, NULL; // waited for again in the next frame
    if (ready != XR_SUCCESS || d->index >= d->image_count) return d->failed = true, failed("xrWaitSwapchainImage(", ready);

    d->failed = true; // from here on a failure leaves the image half used
    memcpy(d->mapped + d->slot * SLOT_BYTES, d->scene.vertices, d->scene.vertex_count * sizeof(hk_vertex));
    memcpy(d->mapped + d->slot * SLOT_BYTES + SCENE_VERTICES * sizeof(hk_vertex), d->scene.indices, d->scene.index_count * sizeof(uint32_t));
    const VkCommandBuffer cmd = d->cmd[d->slot];
    const VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK(BeginCommandBuffer(cmd, &begin));
    for (int eye = 0; eye < 2; eye++) draw_eye(d, cmd, eye, a[eye], matrix[eye], &view[eye].pose.position);
    VK(EndCommandBuffer(cmd));
    VK(ResetFences(g->device, 1, &d->done[d->slot]));
    const VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    const VkResult sent = d->vk.QueueSubmit(g->queue, 1, &submit, d->done[d->slot]);
    if (sent != VK_SUCCESS) { // nothing will signal this fence any more, and the next set-up waits for all there are
        d->vk.DestroyFence(g->device, d->done[d->slot], NULL), d->done[d->slot] = VK_NULL_HANDLE;
        return failed("vkQueueSubmit(", sent);
    }
    XR(ReleaseSwapchainImage(d->swapchain, NULL));
    d->failed = d->acquired = false;
    d->slot = (d->slot + 1) % SLOTS;
    d->drawn_for = at;
    if (d->tries && m.now - d->tried_at > FORGET_NS) d->tries = 0;

    // Each eye's part stands at arm's length before the eye it was drawn for, just as large as it looks from there.
    for (int eye = 0; eye < 2; eye++) {
        const XrFovf *f = &view[eye].fov;
        const XrPosef *p = &view[eye].pose;
        const float l = tanf(f->angleLeft), u = tanf(f->angleUp), x = (tanf(f->angleRight) - l) / (float)d->width, y = (u - tanf(f->angleDown)) / (float)d->height;
        const float left = l + x * (float)a[eye].x0, right = l + x * (float)a[eye].x1, up = u - y * (float)a[eye].y0, down = u - y * (float)a[eye].y1;
        float off[3];
        hk_nf_quat_rotate((const float[4]){p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w}, (const float[3]){(left + right) / 2 * AWAY, (up + down) / 2 * AWAY, -AWAY}, off);
        d->layer[eye] = (XrCompositionLayerQuad){
            .type = XR_TYPE_COMPOSITION_LAYER_QUAD,
            .layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
            .space = g->room, .eyeVisibility = eye ? XR_EYE_VISIBILITY_RIGHT : XR_EYE_VISIBILITY_LEFT,
            .subImage = {d->swapchain, {{a[eye].x0, a[eye].y0}, {a[eye].x1 - a[eye].x0, a[eye].y1 - a[eye].y0}}, (uint32_t)eye},
            .pose = {p->orientation, {p->position.x + off[0], p->position.y + off[1], p->position.z + off[2]}},
            .size = {(right - left) * AWAY, (up - down) * AWAY}};
    }
    d->has_layer = true;
    if (d->scene.carries) { // for the log: a player who says that nothing was in the hand is right, or looked past it
        bool in_view = false;
        for (int eye = 0; eye < 2; eye++) {
            float p[3], w;
            hk_nf_mat_apply(matrix[eye], d->scene.carried_at, p, &w);
            in_view = in_view || (w > 0 && fabsf(p[0]) < w && fabsf(p[1]) < w);
        }
        hands_carry_drawn(in_view, false);
    }
    return NULL;
}

static void give_up(drawing *d, const char *why) {
    d->failed = true;
    d->has_layer = false;
    d->wait = TRY_FRAMES;
    d->tried_at = now_ns();
    if (++d->tries == 1) say(PENGVIN_LOG_WARN, "hands: not shown for now: %s", why);
    else if (d->tries == TRIES) say(PENGVIN_LOG_WARN, "hands: not shown any more until the next session: %s", why);
}

// Gives everything back, once the card is done with it. Until then false.
static bool put_away(drawing **at_d, const draw_ground *g) {
    drawing *d = *at_d;
    for (int i = 0; i < SLOTS; i++)
        if (d->done[i] && d->vk.GetFenceStatus(g->device, d->done[i]) == VK_NOT_READY) return false;
    const XrSwapchain chain = d->swapchain;
    const PFN_xrDestroySwapchain destroy = d->xr.DestroySwapchain;
    draw_drop(at_d, g);
    if (chain) destroy(chain);
    return true;
}

// Another try. False: not yet, or not any more.
static bool start_again(drawing **at_d, const draw_ground *g) {
    const int tries = (*at_d)->tries;
    const int64_t tried_at = (*at_d)->tried_at;
    if (tries >= TRIES || --(*at_d)->wait > 0 || !put_away(at_d, g) || !(*at_d = calloc(1, sizeof **at_d))) return false;
    (*at_d)->tries = tries;
    (*at_d)->tried_at = tried_at;
    return true;
}

const XrCompositionLayerQuad *draw_frame(drawing **at_d, const draw_ground *g, XrTime at) {
    drawing *d = *at_d;
    const hands_show show = hands_wanted(); // once: it may change in the middle of a frame
    if (!show || !g->hands->attached || g->hands->over) {
        if (!d) return NULL;
        d->has_layer = false;
        if (!d->off_at) d->off_at = at;
        if (at - d->off_at > KEEP_NS) put_away(at_d, g);
        return NULL;
    }
    if (d) d->off_at = 0;
    if (d && d->failed && !start_again(at_d, g)) return NULL;
    if (!*at_d) *at_d = calloc(1, sizeof **at_d);
    if (!(d = *at_d)) return NULL;
    const char *why;
    if (d->step < STEPS) {
        why = set_up(d, g);
        d->failed = why != NULL;
        if (d->step == STEPS && !why)
            say(PENGVIN_LOG_INFO, "hands: shown over the screen, %ux%u an eye, %s", d->width, d->height,
                d->has_glove[0] && d->has_glove[1] ? "with gloves" : "plain");
    } else {
        why = render(d, g, at, show);
        d->faults = why ? d->faults + 1 : 0;
        if (d->faults >= FAULTS) d->failed = true;
    }
    if (why && d->failed) give_up(d, why);
    return !why && d->has_layer ? d->layer : NULL;
}

bool draw_refused(drawing *d, XrResult why) {
    if (why == XR_ERROR_SESSION_LOST || why == XR_ERROR_INSTANCE_LOST || why == XR_ERROR_SESSION_NOT_RUNNING) return false;
    give_up(d, failed("xrEndFrame(", why));
    return true;
}

void draw_drop(drawing **at_d, const draw_ground *g) {
    drawing *d = *at_d;
    if (!d) return;
    if (d->vk.CmdDrawIndexed) { // the last to be looked up: all are there
        for (int i = 0; i < SLOTS; i++) d->vk.DestroyFence(g->device, d->done[i], NULL);
        if (d->cmd[0]) d->vk.FreeCommandBuffers(g->device, g->pool, SLOTS, d->cmd);
        d->vk.DestroyBuffer(g->device, d->shapes, NULL);
        d->vk.FreeMemory(g->device, d->shapes_memory, NULL);
        for (int i = 0; i < 16; i++)
            for (int eye = 0; eye < 2; eye++) {
                d->vk.DestroyFramebuffer(g->device, d->target[i][eye], NULL);
                d->vk.DestroyImageView(g->device, d->view[i][eye], NULL);
            }
        for (int i = 0; i < 2; i++) {
            d->vk.DestroyImageView(g->device, d->smooth_view[i], NULL);
            d->vk.DestroyImage(g->device, d->smooth[i], NULL);
            d->vk.FreeMemory(g->device, d->smooth_memory[i], NULL);
        }
        for (int i = 0; i < 2; i++) d->vk.DestroyPipeline(g->device, d->pipeline[i], NULL);
        d->vk.DestroyPipelineLayout(g->device, d->layout, NULL);
        d->vk.DestroyRenderPass(g->device, d->pass, NULL);
    }
    // The swapchain goes with the session, or by put_away.
    for (int i = 0; i < 2; i++) hk_gltf_free(&d->glove[i]);
    free(d->scene.vertices);
    free(d->scene.indices);
    free(d->seen);
    free(d);
    *at_d = NULL;
}
