// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The virtual screen: PengVIn's finished picture, HUD included, on a flat screen that stands still in front of the
// player, through the OpenXR service of a headset (WiVRn) or of the PenguinLens glasses; see runtime.c.
//
// The picture comes from PengVIn's card grab: the frame as presented, as display-encoded RGBA8 in memory, read back on
// a thread of PengVIn's own. It is copied unchanged into an sRGB swapchain on this module's own Vulkan device, so
// nothing here touches PengVIn's device or queues.
//
// Threads: PengVIn's grab thread puts a picture in the mailbox; the thread here owns OpenXR and Vulkan. Frames are
// asked for only while the headset shows them.

#define _GNU_SOURCE
#include "aim_core.h"
#include "head.h"
#include "module.h"
#include "paint.h"
#include "runtime.h"
#include "view.h"

#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define VK_NO_PROTOTYPES
#define XR_NO_PROTOTYPES
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "controllers.h"
#include "draw.h"

#define RETRY_SECONDS 10  // between looks for a headset
#define SYSTEM_SECONDS 60 // the same through the system's OpenXR, which fills the game's log at each failure
// Glasses show a small part of what a headset does, and a screen made for a headset runs out of it on every side. So there it is
// made smaller, its shape kept, until it is this much of what they show.
#define GLASSES_UNDER 60 // degrees from top to bottom: headsets see 90 and more, glasses 20 to 30
#define FILLS (0.85f) // of their height
#define FILLS_ACROSS 0.95f // and no more than this of their width, for a very wide picture
#define LEAST_SEEN 15 // degrees: whatever they say they show, the picture never becomes a strip
#ifndef START_SECONDS
#define START_SECONDS 15 // a service gets this long to start, with a look every second
#endif
#define EXIT_SECONDS 3    // for the runtime to end a session
#define QUIT_SECONDS 1    // the same when the game quits: less than module.c waits
#define FAR_AWAY 100.0f   // metres to the world around the viewer: two eyes see it 0.04 degrees apart
#define IN_FLIGHT 3u      // grabs asked for and not yet answered
#define LOST_NS 500000000 // a grab not answered by then never will be
#define EMPTY_NS 3000000000 // the headset is on without a picture for this long before the log says so

typedef struct {
    uint8_t *rgba;
    size_t capacity;
    uint32_t width, height;
    unsigned asked; // the newest frame of the game's camera when it was asked for (head.c)
} picture;

static struct {
    pengvin_config_id_t on, width, distance, kind, sound, fitted;
    pthread_t thread;
    pthread_mutex_t lock; // stop, box
    pthread_cond_t wake;
    bool stop;
    bool again; // a setting was changed: look at once
    picture box; // the newest picture not yet shown
    bool box_full;
    uint32_t box_seq;

    atomic_bool wanted;   // the headset shows frames
    atomic_bool recentre;
    atomic_bool waiting; // in xrCreateInstance, which WiVRn answers only once a headset is there
    atomic_bool left; // the game went on quitting without the thread: it may not touch PengVIn any more
    atomic_uint asked, answered;
    atomic_uint asked_when[16]; // picture.asked, by the request's number
    _Atomic int64_t asked_at, ticked_at;
    atomic_bool sound_wanted; // as the game's thread read it last: the headset's may outlive the game's table of functions
    // The headset's thread's own.
    unsigned shown;    // picture.asked of the one it took last
    unsigned placings; // how often the screen was placed, in all sessions
} s = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static bool quitting(void) {
    pthread_mutex_lock(&s.lock);
    const bool stop = s.stop;
    pthread_mutex_unlock(&s.lock);
    return stop;
}

static bool room_for(picture *p, size_t bytes) {
    if (p->capacity >= bytes) return true;
    uint8_t *more = realloc(p->rgba, bytes);
    if (!more) return false;
    p->rgba = more;
    p->capacity = bytes;
    return true;
}

// ---- Pictures from PengVIn

static void ask(void) {
    if (!atomic_load(&s.wanted) || atomic_load(&s.left)) return;
    const int64_t now = now_ns();
    if (atomic_load(&s.asked) - atomic_load(&s.answered) >= IN_FLIGHT && now - atomic_load(&s.asked_at) < LOST_NS) return;
    atomic_store(&s.asked_at, now);
    uint32_t seq = atomic_fetch_add(&s.asked, 1) + 1;
    if (seq == 0) seq = atomic_fetch_add(&s.asked, 1) + 1; // 0 cancels a request
    atomic_store(&s.asked_when[seq % 16], head_frame());
    host->gpu_ext.card_grab_request_cropped(host->gpu_ext.ctx, seq, false, NULL);
}

static void on_picture(uintptr_t user, uint32_t seq, uint32_t width, uint32_t height, bool has_rect,
                       const uint32_t (*rect)[4], const uint8_t *rgba, size_t bytes) {
    (void)user, (void)has_rect, (void)rect;
    // Each grab ends on a thread of its own: an older one can come after a newer.
    unsigned answered = atomic_load(&s.answered);
    while ((int32_t)(seq - answered) > 0 && !atomic_compare_exchange_weak(&s.answered, &answered, seq)) {}
    if (!rgba || !width || !height || bytes < (size_t)width * height * 4) return;
    pthread_mutex_lock(&s.lock);
    if ((int32_t)(seq - s.box_seq) > 0 && room_for(&s.box, (size_t)width * height * 4)) {
        memcpy(s.box.rgba, rgba, (size_t)width * height * 4);
        s.box.width = width;
        s.box.height = height;
        s.box.asked = atomic_load(&s.asked_when[seq % 16]);
        s.box_seq = seq;
        s.box_full = true;
        head_saw(s.box.asked, rgba, width, height);
    }
    pthread_mutex_unlock(&s.lock);
}

static void on_grab(uintptr_t user) {
    (void)user;
    host->gpu_ext.card_grab_take_cropped(host->gpu_ext.ctx, on_picture, 0);
    // The game's own ticks ask for the next one; a menu can have none.
    if (now_ns() - atomic_load(&s.ticked_at) > 100000000) ask();
}

void screen_tick(void) {
    atomic_store(&s.ticked_at, now_ns());
    atomic_store(&s.sound_wanted, s.sound && host->config.get_bool(host->config.ctx, s.sound));
    ask();
}

static bool take_picture(picture *into) {
    pthread_mutex_lock(&s.lock);
    const bool full = s.box_full;
    if (full) {
        const picture was = *into;
        *into = s.box;
        s.box = was;
        s.box_full = false;
        s.shown = into->asked;
    }
    pthread_mutex_unlock(&s.lock);
    return full;
}

// ---- The headset

#define XR_FUNCTIONS(X)                                                                                                 \
    X(DestroyInstance) X(GetInstanceProperties) X(GetSystem) X(GetSystemProperties) X(PollEvent)                        \
    X(EnumerateEnvironmentBlendModes) X(CreateSession) X(DestroySession) X(BeginSession) X(EndSession)                  \
    X(RequestExitSession) X(CreateReferenceSpace) X(LocateSpace) X(EnumerateSwapchainFormats) X(CreateSwapchain)        \
    X(DestroySwapchain) X(EnumerateSwapchainImages) X(AcquireSwapchainImage) X(WaitSwapchainImage)                      \
    X(ReleaseSwapchainImage) X(WaitFrame) X(BeginFrame) X(EndFrame) X(GetVulkanGraphicsRequirements2KHR)                \
    X(CreateVulkanInstanceKHR) X(GetVulkanGraphicsDevice2KHR) X(CreateVulkanDeviceKHR)

#define VK_FUNCTIONS(X)                                                                                                 \
    X(DestroyInstance) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceMemoryProperties) X(DestroyDevice)  \
    X(DeviceWaitIdle) X(GetDeviceQueue) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers)            \
    X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdPipelineBarrier) X(CmdCopyBufferToImage) X(QueueSubmit)              \
    X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences) X(CreateBuffer) X(DestroyBuffer)                     \
    X(GetBufferMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindBufferMemory) X(MapMemory)

typedef struct {
#define X(name) PFN_xr##name name;
    struct { XR_FUNCTIONS(X) } xr;
#undef X
#define X(name) PFN_vk##name name;
    struct { VK_FUNCTIONS(X) } vk;
#undef X
    PFN_xrGetInstanceProcAddr get;
    controllers hands;
    drawing *drawn; // the player's hands, over the screen
    XrInstance instance;
    XrSystemId system;
    XrSystemProperties limits;
    XrSession session;
    XrSpace local, head;
    XrEnvironmentBlendMode blend;

    VkInstance vk_instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence copied;
    VkBuffer staging;
    VkDeviceMemory staging_memory;
    uint8_t *mapped;
    size_t staging_size;

    VkFormat format;
    XrSwapchain swapchain;
    XrSwapchainImageVulkan2KHR images[16];
    uint32_t width, height;
    bool has_image; // the swapchain holds a picture

    uint32_t refused_width, refused_height; // the last picture too large for the headset
    int64_t empty_since;                    // when the session began; 0 once a picture came, or its lack was said

    bool anchored, positioned; // positioned: the anchor has a real position
    uint32_t kind;       // the setting it was reached by
    const char *service; // what it was reached through
    XrTime moves_at;           // when the runtime will move the space under the screen; 0: it will not
    XrPosef anchor; // the head when the screen was placed: level, turned the way it faced
    head_place facing; // the head now, kept only for head look
    bool faced;
    bool follows;       // the screen is where head look puts it
    bool switched_on;   // head look, at the frame before
    head_anchor placed; // the anchor again, as head look takes it

    // The world around the viewer. lens 0: the picture is on the screen.
    PFN_xrLocateViews views; // NULL: the runtime does not say what the headset sees
    float lens;              // the tangent of half the angle drawn, top to bottom
    bool measured;           // what it shows is known
    float fits;              // glasses: what fit is while the player wants it; 0: a headset
    float fit, fit_across;   // glasses: the tangents of half the angles the picture may have, top to bottom and across; 0: a headset
    bool painted;            // the reload's things are in the picture on show already
    bool around;             // shown so at the frame before
} headset;

static const char *xr_failed(const char *what, XrResult r) {
    static _Thread_local char line[96];
    snprintf(line, sizeof line, "%.*s: XrResult %d", (int)strnlen(what, 64), what, r);
    return line;
}
// "CreateSession(h->instance, ...)" becomes "CreateSession".
static const char *call_name(const char *call) {
    static _Thread_local char name[64];
    snprintf(name, sizeof name, "xr%.*s", (int)strcspn(call, "("), call);
    return name;
}
#define XR(call) do { const XrResult r_ = h->xr.call; if (XR_FAILED(r_)) return xr_failed(call_name(#call), r_); } while (0)
#define VK(call) do { if (h->vk.call != VK_SUCCESS) return "Vulkan: " #call; } while (0)

static const char *connect_through(headset *h, PFN_xrGetInstanceProcAddr get) {
    PFN_xrCreateInstance create = NULL;
    if (XR_FAILED(get(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&create)))
        return "the runtime lacks xrCreateInstance";
    const char *extension = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    const XrInstanceCreateInfo info = {
        .type = XR_TYPE_INSTANCE_CREATE_INFO,
        .applicationInfo = {.applicationName = "PengVInVR", .engineName = "PengVInVR", .apiVersion = XR_MAKE_VERSION(1, 0, 0)},
        .enabledExtensionCount = 1,
        .enabledExtensionNames = &extension,
    };
    h->get = get;
    atomic_store(&s.waiting, true);
    const XrResult made = create(&info, &h->instance);
    atomic_store(&s.waiting, false);
    if (XR_FAILED(made)) {
        h->instance = XR_NULL_HANDLE;
        return xr_failed("no headset service answered, xrCreateInstance", made);
    }
#define X(name)                                                                                                         \
    if (XR_FAILED(get(h->instance, "xr" #name, (PFN_xrVoidFunction *)&h->xr.name))) {                                   \
        if (!h->xr.DestroyInstance) h->instance = XR_NULL_HANDLE;                                                       \
        return "the runtime lacks xr" #name;                                                                            \
    }
    XR_FUNCTIONS(X)
#undef X
    // Only the world around the viewer asks for it.
    if (XR_FAILED(get(h->instance, "xrLocateViews", (PFN_xrVoidFunction *)&h->views))) h->views = NULL;
    const XrSystemGetInfo want = {.type = XR_TYPE_SYSTEM_GET_INFO, .formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
    XR(GetSystem(h->instance, &want, &h->system));
    h->limits.type = XR_TYPE_SYSTEM_PROPERTIES;
    XR(GetSystemProperties(h->instance, h->system, &h->limits));
    XrEnvironmentBlendMode modes[8];
    uint32_t count = 0;
    XR(EnumerateEnvironmentBlendModes(h->instance, h->system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 8, &count, modes));
    if (!count) return "the runtime offers no blend mode";
    h->blend = modes[0]; // the runtime's own preference
    return NULL;
}

static uint32_t wanted_kind(void) {
    return atomic_load(&s.left) ? RUNTIME_ANY : host->config.get_choice(host->config.ctx, s.kind);
}

// The first runtime, of those the player's setting allows, that has a headset. With none, its service is started, unless
// starting is NULL.
static const char *connect_runtime(headset *h, bool *starting) {
    char folder[4096];
    snprintf(folder, sizeof folder, "%.*s", (int)host->mod_dir.len, (const char *)host->mod_dir.data);
    const uint32_t kind = wanted_kind();
    const char *why = NULL, *name = NULL;
    PFN_xrGetInstanceProcAddr get;
    for (unsigned at = 0; (get = runtime_next(&at, kind, folder, &name, &why));) {
        *h = (headset){.kind = kind, .service = name};
        const char *failed = connect_through(h, get);
        if (!failed) return NULL;
        why = failed;
        if (h->instance) h->xr.DestroyInstance(h->instance);
    }
    *h = (headset){0};
    if (!starting || quitting()) return why ? why : "the headset service has not started yet";
    const char *started = runtime_start(kind, folder, starting);
    return why && !*starting ? why : started;
}

static const char *make_device(headset *h) {
    void *loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    PFN_vkGetInstanceProcAddr get = NULL;
    if (loader) *(void **)&get = dlsym(loader, "vkGetInstanceProcAddr");
    if (!get) return "no Vulkan loader";
    XrGraphicsRequirementsVulkan2KHR needs = {.type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    XR(GetVulkanGraphicsRequirements2KHR(h->instance, h->system, &needs)); // must come before the session
    const VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "PengVInVR",
                                   .apiVersion = VK_API_VERSION_1_1};
    const VkInstanceCreateInfo instance_info = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    const XrVulkanInstanceCreateInfoKHR xr_instance = {.type = XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR, .systemId = h->system,
                                                       .pfnGetInstanceProcAddr = get, .vulkanCreateInfo = &instance_info};
    VkResult made = VK_SUCCESS;
    XR(CreateVulkanInstanceKHR(h->instance, &xr_instance, &h->vk_instance, &made));
    if (made != VK_SUCCESS) return h->vk_instance = VK_NULL_HANDLE, "the runtime's Vulkan instance was refused";
#define X(name)                                                                                                         \
    if (!(h->vk.name = (PFN_vk##name)get(h->vk_instance, "vk" #name))) return "Vulkan lacks vk" #name;
    VK_FUNCTIONS(X)
#undef X
    const XrVulkanGraphicsDeviceGetInfoKHR which = {.type = XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR, .systemId = h->system,
                                                    .vulkanInstance = h->vk_instance};
    XR(GetVulkanGraphicsDevice2KHR(h->instance, &which, &h->physical));
    VkQueueFamilyProperties families[16];
    uint32_t count = 16, family = 0;
    h->vk.GetPhysicalDeviceQueueFamilyProperties(h->physical, &count, families);
    while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    if (family == count) return "the headset's card has no graphics queue";
    const float priority = 1;
    const VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family,
                                           .queueCount = 1, .pQueuePriorities = &priority};
    const VkDeviceCreateInfo device_info = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
                                            .pQueueCreateInfos = &queue};
    const XrVulkanDeviceCreateInfoKHR xr_device = {.type = XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR, .systemId = h->system,
                                                   .pfnGetInstanceProcAddr = get, .vulkanPhysicalDevice = h->physical,
                                                   .vulkanCreateInfo = &device_info};
    XR(CreateVulkanDeviceKHR(h->instance, &xr_device, &h->device, &made));
    if (made != VK_SUCCESS) return h->device = VK_NULL_HANDLE, "the runtime's Vulkan device was refused";
    h->vk.GetDeviceQueue(h->device, family, 0, &h->queue);

    const VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = family};
    VK(CreateCommandPool(h->device, &pool, NULL, &h->pool));
    const VkCommandBufferAllocateInfo cmd = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = h->pool,
                                             .commandBufferCount = 1};
    VK(AllocateCommandBuffers(h->device, &cmd, &h->cmd));
    const VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    VK(CreateFence(h->device, &fence, NULL, &h->copied));

    const XrGraphicsBindingVulkan2KHR binding = {.type = XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR, .instance = h->vk_instance,
                                                 .physicalDevice = h->physical, .device = h->device, .queueFamilyIndex = family};
    const XrSessionCreateInfo session = {.type = XR_TYPE_SESSION_CREATE_INFO, .next = &binding, .systemId = h->system};
    XR(CreateSession(h->instance, &session, &h->session));
    XrReferenceSpaceCreateInfo space = {.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO, .poseInReferenceSpace.orientation.w = 1};
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    XR(CreateReferenceSpace(h->session, &space, &h->local));
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XR(CreateReferenceSpace(h->session, &space, &h->head));

    // The picture is display-encoded, so an sRGB format shows it right; the runtime reads a UNORM one as linear.
    int64_t offered[64];
    XR(EnumerateSwapchainFormats(h->session, 64, &count, offered));
    static const VkFormat WANTED[] = {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM,
                                      VK_FORMAT_B8G8R8A8_UNORM};
    for (size_t w = 0; w < 4 && !h->format; w++)
        for (uint32_t i = 0; i < count; i++)
            if (offered[i] == WANTED[w]) h->format = WANTED[w];
    if (!h->format) return "the runtime offers no 8-bit colour format";
    if (h->format == VK_FORMAT_R8G8B8A8_UNORM || h->format == VK_FORMAT_B8G8R8A8_UNORM)
        say(PENGVIN_LOG_WARN, "screen: the runtime offers no sRGB format; the picture will look washed out");
    return NULL;
}

static const char *make_staging(headset *h, size_t bytes) {
    if (h->staging_size >= bytes) return NULL;
    h->vk.DestroyBuffer(h->device, h->staging, NULL);
    h->vk.FreeMemory(h->device, h->staging_memory, NULL);
    h->staging = VK_NULL_HANDLE;
    h->staging_memory = VK_NULL_HANDLE;
    h->staging_size = 0;
    const VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes,
                                     .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VK(CreateBuffer(h->device, &info, NULL, &h->staging));
    VkMemoryRequirements needs;
    h->vk.GetBufferMemoryRequirements(h->device, h->staging, &needs);
    VkPhysicalDeviceMemoryProperties have;
    h->vk.GetPhysicalDeviceMemoryProperties(h->physical, &have);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = 0;
    while (type < have.memoryTypeCount &&
           !((needs.memoryTypeBits >> type & 1) && (have.memoryTypes[type].propertyFlags & want) == want)) type++;
    if (type == have.memoryTypeCount) return "no memory the card can read the picture from";
    const VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = needs.size,
                                        .memoryTypeIndex = type};
    VK(AllocateMemory(h->device, &alloc, NULL, &h->staging_memory));
    VK(BindBufferMemory(h->device, h->staging, h->staging_memory, 0));
    VK(MapMemory(h->device, h->staging_memory, 0, VK_WHOLE_SIZE, 0, (void **)&h->mapped));
    h->staging_size = bytes;
    return NULL;
}

static const char *make_swapchain(headset *h, uint32_t width, uint32_t height) {
    if (h->swapchain && h->width == width && h->height == height) return NULL;
    if (h->swapchain) XR(DestroySwapchain(h->swapchain));
    h->swapchain = XR_NULL_HANDLE;
    h->has_image = false;
    const XrSwapchainCreateInfo info = {
        .type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
        .usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT,
        .format = h->format, .sampleCount = 1, .width = width, .height = height, .faceCount = 1, .arraySize = 1, .mipCount = 1};
    XR(CreateSwapchain(h->session, &info, &h->swapchain));
    for (int i = 0; i < 16; i++) h->images[i] = (XrSwapchainImageVulkan2KHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR};
    uint32_t count = 0;
    XR(EnumerateSwapchainImages(h->swapchain, 16, &count, (XrSwapchainImageBaseHeader *)h->images));
    h->width = width;
    h->height = height;
    say(PENGVIN_LOG_INFO, "screen: showing %ux%u, VkFormat %d", width, height, h->format);
    return NULL;
}

static void barrier(headset *h, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst,
                    VkPipelineStageFlags before, VkPipelineStageFlags after) {
    const VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = src, .dstAccessMask = dst, .oldLayout = from,
        .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    h->vk.CmdPipelineBarrier(h->cmd, before, after, 0, 0, NULL, 0, NULL, 1, &b);
}

static const char *show(headset *h, const picture *p) {
    const XrSystemGraphicsProperties *most = &h->limits.graphicsProperties;
    if (p->width > most->maxSwapchainImageWidth || p->height > most->maxSwapchainImageHeight) {
        // A new session would not help: wait for another size.
        if (p->width != h->refused_width || p->height != h->refused_height)
            say(PENGVIN_LOG_ERROR, "screen: the game's %ux%u picture is larger than the headset takes (%ux%u)", p->width,
                p->height, most->maxSwapchainImageWidth, most->maxSwapchainImageHeight);
        h->refused_width = p->width;
        h->refused_height = p->height;
        h->has_image = false;
        return NULL;
    }
    const size_t bytes = (size_t)p->width * p->height * 4;
    VK(WaitForFences(h->device, 1, &h->copied, VK_TRUE, 1000000000)); // the last copy has left the staging memory
    const char *why = make_staging(h, bytes);
    if (!why) why = make_swapchain(h, p->width, p->height);
    if (why) return why;
    const bool swapped = (h->format == VK_FORMAT_B8G8R8A8_SRGB || h->format == VK_FORMAT_B8G8R8A8_UNORM) != (false);
    float mark[2];
    game_picture around;
    h->painted = head_picture_of(p->asked, &around) && paint_things(&around, p->rgba, p->width, p->height);
    if (head_mark(p->asked, mark)) aim_draw((uint8_t *[]){p->rgba}, 1, NULL, p->width, p->height, mark); // where the game aims
    if (swapped) {
        for (size_t i = 0; i < bytes; i += 4) {
            h->mapped[i] = p->rgba[i + 2];
            h->mapped[i + 1] = p->rgba[i + 1];
            h->mapped[i + 2] = p->rgba[i];
            h->mapped[i + 3] = p->rgba[i + 3];
        }
    } else {
        memcpy(h->mapped, p->rgba, bytes);
    }

    uint32_t index = 0;
    XR(AcquireSwapchainImage(h->swapchain, NULL, &index));
    const XrSwapchainImageWaitInfo wait = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, .timeout = 1000000000};
    const XrResult ready = h->xr.WaitSwapchainImage(h->swapchain, &wait);
    if (ready != XR_SUCCESS) return xr_failed("xrWaitSwapchainImage", ready); // the session ends; an unwaited image cannot be released
    const VkImage image = h->images[index].image;
    const VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK(BeginCommandBuffer(h->cmd, &begin));
    barrier(h, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    const VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                      .imageExtent = {p->width, p->height, 1}};
    h->vk.CmdCopyBufferToImage(h->cmd, h->staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    // OpenXR takes a released colour image in this layout.
    barrier(h, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VK(EndCommandBuffer(h->cmd));
    VK(ResetFences(h->device, 1, &h->copied));
    const VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &h->cmd};
    VK(QueueSubmit(h->queue, 1, &submit, h->copied));
    XR(ReleaseSwapchainImage(h->swapchain, NULL));
    h->has_image = true;
    return NULL;
}

static float clamped(pengvin_config_id_t id, float low, float high) {
    const float v = atomic_load(&s.left) ? low : (float)host->config.get_float(host->config.ctx, id);
    return v >= low && v <= high ? v : low;
}

void screen_size(float *width, float *distance) {
    *width = clamped(s.width, 0.5f, 10);
    *distance = clamped(s.distance, 0.5f, 10);
}

static head_place placed(const XrPosef *p) {
    return (head_place){{p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w}, {p->position.x, p->position.y, p->position.z}};
}

// For head look: the anchor is another, and when the room has moved no place from before is one.
static void count_placing(headset *h, bool moved) {
    h->placed.place = placed(&h->anchor);
    h->placed.number = ++s.placings;
    if (moved) h->placed.moved = s.placings;
    if (!h->placed.began) h->placed.began = s.placings;
}

static bool fields(headset *h, XrTime at, XrFovf fov[2]) {
    const XrViewLocateInfo locate = {.type = XR_TYPE_VIEW_LOCATE_INFO, .viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     .displayTime = at, .space = h->local};
    XrViewState state = {.type = XR_TYPE_VIEW_STATE};
    XrView view[2] = {{.type = XR_TYPE_VIEW}, {.type = XR_TYPE_VIEW}};
    uint32_t count = 0;
    if (!h->views || XR_FAILED(h->views(h->session, &locate, &state, 2, &count, view)) || !count) return false;
    fov[0] = view[0].fov, fov[1] = view[count > 1].fov;
    return true;
}

// Whether these are glasses, asked until it is known. Never behind WiVRn, whatever that says: it has headsets only.
static void look_for_glasses(headset *h, XrTime at) {
    if (h->measured || (h->service && strcmp(h->service, "WiVRn") == 0)) return;
    XrFovf fov[2];
    if (!fields(h, at, fov)) return;
    const float degree = 3.14159265f / 180;
    const float tall = fmaxf(fov[0].angleUp - fov[0].angleDown, fov[1].angleUp - fov[1].angleDown);
    const float across = fmaxf(fov[0].angleRight - fov[0].angleLeft, fov[1].angleRight - fov[1].angleLeft);
    if (!(tall > 0 && tall < 180 * degree && across > 0 && across < 180 * degree)) return;
    h->measured = true;
    if (tall >= GLASSES_UNDER * degree) return;
    h->fits = tanf(fminf(FILLS * fmaxf(tall, LEAST_SEEN * degree), 170 * degree) / 2);
    h->fit_across = tanf(FILLS_ACROSS * fmaxf(across, LEAST_SEEN * degree) / 2);
    say(PENGVIN_LOG_INFO, "screen: showing it on glasses that see %.1f by %.1f degrees: %.1f from top to bottom fit",
        (double)(across / degree), (double)(tall / degree), (double)(2 * atanf(h->fits) / degree));
}

// The player can turn it on and off at any time.
static void fit_or_not(headset *h) {
    if (atomic_load(&s.left)) return;
    const float fit = host->config.get_bool(host->config.ctx, s.fitted) ? h->fits : 0;
    if (fit == h->fit) return;
    h->fit = fit;
    h->anchored = false; // on glasses the screen is put where the eyes look, up and down too
}

// How wide the screen is: as set, or on glasses as much of that as they show.
static float fitted(const headset *h, float wide, float away) {
    if (!(h->fit > 0) || !h->height) return wide;
    return fminf(wide, 2 * fabsf(away) * fminf(h->fit * (float)h->width / (float)h->height, h->fit_across));
}

// Level and upright in front of where the head faced, whatever its tilt was. On glasses up or down as it faced: they show so little
// that a level screen is out of sight for a head held a little low.
static void place(headset *h, XrTime at) {
    bool moved = !h->anchored;
    if (atomic_exchange(&s.recentre, false)) h->anchored = false;
    if (h->moves_at && at >= h->moves_at) {
        h->anchored = false;
        h->moves_at = 0;
        moved = true;
    }
    if (h->anchored && h->positioned) return;
    const bool was_anchored = h->anchored, was_positioned = h->positioned;
    XrSpaceLocation head = {.type = XR_TYPE_SPACE_LOCATION};
    if (XR_FAILED(h->xr.LocateSpace(h->head, h->local, at, &head)) ||
        !(head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT))
        return;
    // Glasses that only turn have no position; a headset may find its own late, and then only that is taken.
    h->positioned = head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT;
    if (h->positioned) h->anchor.position = head.pose.position;
    if (!h->anchored) {
        const XrQuaternionf q = head.pose.orientation;
        const float yaw = (float)atan2(2 * (q.x * q.z + q.w * q.y), 1 - 2 * (q.x * q.x + q.y * q.y));
        h->anchor.orientation = (XrQuaternionf){0, sinf(yaw / 2), 0, cosf(yaw / 2)};
        if (h->fit > 0) {
            const float up = asinf(fmaxf(-1, fminf(1, 2 * (q.w * q.x - q.y * q.z)))), most = 1.0471976f; // 60 degrees
            const float half = fmaxf(-most, fminf(most, up)) / 2, sy = sinf(yaw / 2), cy = cosf(yaw / 2);
            h->anchor.orientation = (XrQuaternionf){cy * sinf(half), sy * cosf(half), -sy * sinf(half), cy * cosf(half)};
        }
        if (!h->positioned) h->anchor.position = (XrVector3f){0};
        h->anchored = true;
    }
    // Taken from no position to one, what was in the room before is not in its place either.
    if (!was_anchored || h->positioned != was_positioned) count_placing(h, moved || h->positioned != was_positioned);
}

// Where the head will be when a picture made now can be shown at the earliest: the runtime's own time for this frame. What
// the game and the copy add to that is not known until it is measured in the game.
static void watch_head(headset *h, XrTime at) {
    if ((!head_wanted() && !h->faced) || !h->anchored || !h->has_image) return;
    XrSpaceLocation head = {.type = XR_TYPE_SPACE_LOCATION};
    if (XR_FAILED(h->xr.LocateSpace(h->head, h->local, at, &head)) ||
        !(head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT))
        return;
    const XrVector3f p = head.pose.position;
    const bool at_known = h->positioned && head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT &&
                          fabsf(p.x) + fabsf(p.y) + fabsf(p.z) < 1000; // metres; false for what is no number
    head_place now = placed(&head.pose);
    if (!at_known) memcpy(now.at, h->faced ? h->facing.at : h->placed.place.at, sizeof now.at);
    if (!head_pose(&h->placed, &now, at_known)) return;
    h->facing = now;
    h->faced = true;
}

// With head look the picture is shown where the camera that drew it was looking: head.c has written that down.
static void follow_head(headset *h, XrCompositionLayerQuad *quad, float away) {
    head_picture(h->width, h->height);
    h->lens = 0;
    const bool wanted = head_wanted();
    if (h->switched_on && !wanted && h->follows)
        atomic_store(&s.recentre, true); // it goes back to its place without head look, and that is to be before the eyes
    h->switched_on = wanted;
    if (!h->faced) return;
    head_place eye;
    const float shape = (float)h->width / (float)h->height;
    h->follows = head_screen(s.shown, &h->placed, &h->facing, away, shape, &eye, &quad->size.width);
    if (!h->follows) {
        h->faced = wanted;
        return;
    }
    h->lens = head_around();
    if (h->lens > 0) { // the world around the viewer: at the angle it was drawn, and so far away that both eyes see one picture
        away = FAR_AWAY;
        quad->size.width = 2 * away * h->lens * shape;
    }
    float ahead[3];
    view_rotate(eye.turn, (const float[3]){0, 0, -away}, ahead);
    quad->size.height = quad->size.width / shape;
    quad->pose = (XrPosef){{eye.turn[0], eye.turn[1], eye.turn[2], eye.turn[3]},
                           {eye.at[0] + ahead[0], eye.at[1] + ahead[1], eye.at[2] + ahead[2]}};
}

// How far to a side the headset sees, so that a world around the viewer is drawn wide enough to fill it.
static void look_around(headset *h, XrTime at) {
    if (!head_around_wanted()) return;
    XrFovf fov[2];
    if (h->fit > 0) head_headset(0); // the glasses' own angle is no view to play with: the game keeps its own, shown smaller
    else if (fields(h, at, fov)) {
        float across = 0;
        for (int i = 0; i < 2; i++) across = fmaxf(across, fmaxf(tanf(fabsf(fov[i].angleLeft)), tanf(fabsf(fov[i].angleRight))));
        head_headset(across);
    }
}

static draw_ground ground(const headset *h) {
    return (draw_ground){h->get, h->instance, h->system, h->session, h->local, &h->hands, h->vk_instance, h->physical, h->device,
                         h->queue, h->pool, h->format};
}

static const char *frame(headset *h, picture *latest) {
    XrFrameState state = {.type = XR_TYPE_FRAME_STATE};
    XR(WaitFrame(h->session, NULL, &state));
    if (atomic_load(&s.left)) for (;;) pause(); // PengVIn never unloads the module, so this harms nobody
    XR(BeginFrame(h->session, NULL));
    atomic_store(&s.wanted, state.shouldRender);
    const char *why = NULL;
    if (state.shouldRender) {
        // Starts the chain when nothing ticks, and again when an answer was lost.
        if (atomic_load(&s.asked) == atomic_load(&s.answered) || now_ns() - atomic_load(&s.asked_at) >= LOST_NS) ask();
        look_for_glasses(h, state.predictedDisplayTime);
        fit_or_not(h);
        place(h, state.predictedDisplayTime);
        watch_head(h, state.predictedDisplayTime);
        look_around(h, state.predictedDisplayTime);
        if (take_picture(latest)) why = show(h, latest);
    }
    if (h->has_image || h->refused_width) h->empty_since = 0;
    if (h->empty_since && state.shouldRender && now_ns() - h->empty_since > EMPTY_NS) {
        say(PENGVIN_LOG_WARN, "screen: the headset is on, but no picture has come from PengVIn");
        h->empty_since = 0;
    }
    XrCompositionLayerQuad quad = {.type = XR_TYPE_COMPOSITION_LAYER_QUAD, .space = h->local};
    // Quads and never a projection layer: beside other layers, WiVRn cuts everything to the angles of the first of those.
    const XrCompositionLayerBaseHeader *layers[3] = {(const XrCompositionLayerBaseHeader *)&quad};
    const bool visible = !why && state.shouldRender && h->anchored && h->has_image;
    if (visible) {
        const float away = clamped(s.distance, 0.5f, 10) * 1, wide = fitted(h, clamped(s.width, 0.5f, 10), away);
        const XrQuaternionf q = h->anchor.orientation;
        quad.subImage.swapchain = h->swapchain;
        quad.subImage.imageRect.extent = (XrExtent2Di){(int32_t)h->width, (int32_t)h->height};
        quad.pose = h->anchor;
        quad.pose.position.x -= away * 2 * q.w * q.y;
        quad.pose.position.z -= away * (1 - 2 * q.y * q.y);
        if (h->fit > 0) { // it may be up or down
            float ahead[3];
            view_rotate((const float[4]){q.x, q.y, q.z, q.w}, (const float[3]){0, 0, -away}, ahead);
            quad.pose.position = (XrVector3f){h->anchor.position.x + ahead[0], h->anchor.position.y + ahead[1], h->anchor.position.z + ahead[2]};
        }
        head_fit(h->fit > 0 && h->width ? wide * (float)h->height / (float)h->width / (2 * fabsf(away)) : 0);
        quad.size = (XrExtent2Df){wide, wide * (float)h->height / (float)h->width};
        follow_head(h, &quad, away);
    }
    const bool around = visible && h->lens > 0;
    if (visible && around != h->around) {
        h->around = around;
        if (around) say(PENGVIN_LOG_INFO, "screen: the world is around you, %.0f degrees across",
                        (double)(2 * atanf(h->lens * (float)h->width / (float)h->height)) * 180 / 3.14159265);
        else say(PENGVIN_LOG_INFO, "screen: on the screen again");
    }
    const draw_ground g = ground(h);
    const XrCompositionLayerQuad *hands = visible && !h->painted ? draw_frame(&h->drawn, &g, state.predictedDisplayTime) : NULL;
    for (int eye = 0; hands && eye < 2; eye++) layers[1 + eye] = (const XrCompositionLayerBaseHeader *)&hands[eye];
    XrFrameEndInfo end = {.type = XR_TYPE_FRAME_END_INFO, .displayTime = state.predictedDisplayTime,
                          .environmentBlendMode = h->blend, .layerCount = visible + (hands ? 2 : 0), .layers = visible ? layers : NULL};
    XrResult ended = h->xr.EndFrame(h->session, &end);
    if (XR_FAILED(ended) && hands && draw_refused(h->drawn, ended)) {
        end.layerCount = 1; // the screen alone
        ended = h->xr.EndFrame(h->session, &end);
        if (ended == XR_ERROR_CALL_ORDER_INVALID) ended = XR_SUCCESS; // to this runtime the refused call ended the frame
    }
    if (XR_FAILED(ended)) return xr_failed("xrEndFrame", ended);
    controllers_frame(&h->hands, h->get, h->instance, h->session, h->head, h->local, state.predictedDisplayTime);
    return why;
}

static bool leaving(void) {
    return quitting() || (s.on && !host->config.get_bool(host->config.ctx, s.on));
}

static void send_sound(const headset *h, bool on) {
    char folder[4096];
    snprintf(folder, sizeof folder, "%.*s", (int)host->mod_dir.len, (const char *)host->mod_dir.data);
    runtime_sound(h->service, folder, on);
}

// Until the session ends. NULL: ended in order.
static const char *run_session(headset *h, picture *latest) {
    bool running = false, sounds = false;
    int64_t leave_by = 0;
    for (;;) {
        if (!leave_by && (leaving() || h->kind != wanted_kind())) {
            if (!running || XR_FAILED(h->xr.RequestExitSession(h->session))) return NULL;
            leave_by = now_ns() + (quitting() ? QUIT_SECONDS : EXIT_SECONDS) * 1000000000ll;
        }
        if (leave_by && now_ns() > leave_by) return "the runtime did not end the session in time";
        XrEventDataBuffer event = {.type = XR_TYPE_EVENT_DATA_BUFFER};
        XrResult polled;
        while ((polled = h->xr.PollEvent(h->instance, &event)) == XR_SUCCESS) {
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return "the runtime is going away";
            if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
                const XrEventDataReferenceSpaceChangePending *c = (const XrEventDataReferenceSpaceChangePending *)&event;
                if (c->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) h->moves_at = c->changeTime > 0 ? c->changeTime : 1;
            }
            if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                const XrSessionState state = ((const XrEventDataSessionStateChanged *)&event)->state;
                if (state == XR_SESSION_STATE_READY) {
                    const XrSessionBeginInfo begin = {.type = XR_TYPE_SESSION_BEGIN_INFO,
                                                      .primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
                    XR(BeginSession(h->session, &begin));
                    running = true;
                    h->empty_since = now_ns();
                    say(PENGVIN_LOG_INFO, "screen: the headset session began");
                } else if (state == XR_SESSION_STATE_STOPPING) {
                    atomic_store(&s.wanted, false);
                    running = false;
                    XR(EndSession(h->session));
                    say(PENGVIN_LOG_INFO, "screen: the headset session ended");
                } else if (state == XR_SESSION_STATE_EXITING) {
                    return NULL;
                } else if (state == XR_SESSION_STATE_LOSS_PENDING) {
                    return "the headset went away";
                }
            }
            event = (XrEventDataBuffer){.type = XR_TYPE_EVENT_DATA_BUFFER};
        }
        if (XR_FAILED(polled)) return xr_failed("xrPollEvent", polled);
        if (running && !quitting() && sounds != atomic_load(&s.sound_wanted)) send_sound(h, sounds = !sounds);
        if (running) {
            const char *why = frame(h, latest);
            if (why) return why;
        } else {
            nanosleep(&(struct timespec){.tv_nsec = 10000000}, NULL);
        }
    }
}

static void disconnect(headset *h) {
    atomic_store(&s.wanted, false);
    if (h->device && h->vk.DeviceWaitIdle) h->vk.DeviceWaitIdle(h->device);
    const draw_ground g = ground(h);
    draw_drop(&h->drawn, &g);
    if (h->session) h->xr.DestroySession(h->session); // its spaces and swapchain go with it
    if (h->device && h->vk.DestroyDevice) {
        h->vk.DestroyBuffer(h->device, h->staging, NULL);
        h->vk.FreeMemory(h->device, h->staging_memory, NULL);
        h->vk.DestroyFence(h->device, h->copied, NULL);
        h->vk.DestroyCommandPool(h->device, h->pool, NULL);
        h->vk.DestroyDevice(h->device, NULL);
    }
    if (h->vk_instance && h->vk.DestroyInstance) h->vk.DestroyInstance(h->vk_instance, NULL);
    if (h->instance) h->xr.DestroyInstance(h->instance);
}

static void *work(void *unused) {
    (void)unused;
    picture latest = {0};
    char said[128] = "";
    int64_t starts_until = 0; // a service was started and has this long to come up
    unsigned starts = 0;      // since the last connection
    for (;;) {
        bool other = false; // the player chose another headset: go to it at once
        if (!leaving()) {
            headset h = {0};
            bool starting = false;
            const bool patient = now_ns() < starts_until;
            const char *why = connect_runtime(&h, patient ? NULL : &starting);
            if (!why) why = make_device(&h);
            const bool connected = !why;
            if (starting) {
                starts_until = now_ns() + START_SECONDS * 1000000000ll;
                if (++starts == 1) toast(why, 6000);
                else why = "the headset service does not start; journalctl --user -u 'pengvin-vr-*' tells more";
            }
            if (connected) {
                said[0] = 0;
                starts = 0;
                starts_until = 0;
                say(PENGVIN_LOG_INFO, "screen: connected to %s through %s", h.limits.systemName, h.service);
                why = run_session(&h, &latest);
                other = h.kind != wanted_kind();
            }
            // The same reason every RETRY_SECONDS is said once.
            if (why && (connected || !patient) && strncmp(said, why, sizeof said - 1) != 0) {
                snprintf(said, sizeof said, "%s", why);
                say(connected ? PENGVIN_LOG_ERROR : starts == 1 && starting ? PENGVIN_LOG_INFO : PENGVIN_LOG_WARN, "screen: %s", why);
            }
            disconnect(&h);
        }
        if (other && !quitting()) continue;
        struct timespec until;
        clock_gettime(CLOCK_MONOTONIC, &until);
        until.tv_sec += now_ns() < starts_until ? 1 : wanted_kind() == RUNTIME_SYSTEM ? SYSTEM_SECONDS : RETRY_SECONDS;
        pthread_mutex_lock(&s.lock);
        if (!s.stop && !s.again) pthread_cond_clockwait(&s.wake, &s.lock, CLOCK_MONOTONIC, &until);
        s.again = false;
        const bool stop = s.stop;
        pthread_mutex_unlock(&s.lock);
        if (stop) break;
    }
    free(latest.rgba);
    return NULL;
}

// ---- Settings, start and stop

void screen_recentre(void) {
    atomic_store(&s.recentre, true);
    say(PENGVIN_LOG_INFO, "screen: recentred");
}

static void on_recentre(uintptr_t user, pengvin_action_id_t id) {
    (void)user, (void)id;
    screen_recentre();
}

static void on_switched(uintptr_t user, pengvin_config_id_t id, bool on) {
    (void)user, (void)id, (void)on;
    pthread_mutex_lock(&s.lock);
    s.again = true;
    pthread_cond_signal(&s.wake);
    pthread_mutex_unlock(&s.lock);
}

static void on_chosen(uintptr_t user, pengvin_config_id_t id, uint32_t kind) {
    (void)kind;
    on_switched(user, id, true);
}

bool screen_start(void) {
    const pengvin_config_api_t *c = &host->config;
    const pengvin_utf8_t kinds[RUNTIME_KINDS] = {
        [RUNTIME_ANY] = text("Automatic"), [RUNTIME_WIVRN] = text("Headset (WiVRn)"),
        [RUNTIME_GLASSES] = text("PenguinLens glasses"), [RUNTIME_SYSTEM] = text("The system's OpenXR"),
    };
    s.on = c->register_bool(c->ctx, text("headset"), text("Show in headset"),
                            text("Shows the game on a large screen in the headset or glasses, when one is connected."), true,
                            on_switched, 0);
    s.kind = c->register_choice(c->ctx, text("service"), text("Headset"),
                                text("Automatic uses the glasses when they are plugged in, or whatever is already running. "
                                     "Headset starts WiVRn, for as long as the game runs."), kinds,
                                RUNTIME_KINDS, RUNTIME_ANY, on_chosen, 0);
    s.sound = c->register_bool(c->ctx, text("headset_sound"), text("Sound in the headset"),
                               text("Plays the game's sound in the headset while it is connected (WiVRn). Off leaves it where the system has it."), true, NULL, 0);
    s.width = c->register_float(c->ctx, text("screen_width"), text("Screen width"), text("In metres."), 2.4, 0.5, 10, 0.1, NULL, 0);
    s.distance = c->register_float(c->ctx, text("screen_distance"), text("Screen distance"),
                                   text("In metres. Under 0.8 the drawn hands do not look right over it."), 2, 0.5, 10, 0.1,
                                   NULL, 0);
    s.fitted = c->register_bool(c->ctx, text("glasses_fit"), text("Shrink the picture to fit AR glasses"),
                                text("So that you see all of it, with its edges. Off: the picture is larger than the glasses show, and looking around "
                                     "with Head look feels quicker. VR headsets are not affected."), true, NULL, 0);
    if (!add_hotkey("recentre", "Recentre the screen", "Puts the screen in front of where you are looking. On a gamepad: L1, R1 and both stick clicks together. "
                    "On VR controllers: both grips and both stick clicks.", PENGVIN_VK_F9,
                    on_recentre))
        return false;
    host->gpu_ext.card_grab_set_notify(host->gpu_ext.ctx, on_grab, 0);
    if (pthread_create(&s.thread, NULL, work, NULL) == 0) return true;
    host->gpu_ext.card_grab_set_notify(host->gpu_ext.ctx, NULL, 0);
    return false;
}

void screen_stop(const struct timespec *until) {
    pthread_mutex_lock(&s.lock);
    s.stop = true;
    pthread_cond_signal(&s.wake);
    pthread_mutex_unlock(&s.lock);
    if (!until) return;
    struct timespec shortly;
    clock_gettime(CLOCK_MONOTONIC, &shortly);
    shortly.tv_nsec += 100000000;
    shortly.tv_sec += shortly.tv_nsec / 1000000000;
    shortly.tv_nsec %= 1000000000;
    const bool waiting = atomic_load(&s.waiting); // there is no session to end
    if (pthread_clockjoin_np(s.thread, NULL, CLOCK_MONOTONIC, waiting ? &shortly : until) != 0) {
        atomic_store(&s.wanted, false);
        atomic_store(&s.left, true);
        say(PENGVIN_LOG_WARN, "screen: the headset runtime did not answer; quitting without it");
    }
    host->gpu_ext.card_grab_set_notify(host->gpu_ext.ctx, NULL, 0);
}
