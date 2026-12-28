// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// The frame tap. On a hotkey it copies one frame's colour, depth and motion images, just before PengVIn's upscaler, into
// <mod data folder>/frame-<n>.pvvr.
//
// Threads: the hotkey callback arms a capture; the hook (PengVIn's recording thread) records the copy; the worker here
// waits for the card and writes the file, so neither of the others waits for either.
//
// The images' formats are not in the hook's frame record, so they are settings. With either unset nothing is recorded:
// a copy with the wrong texel size or aspect is invalid use of the driver.

#define _GNU_SOURCE
#include "frame_file.h"
#include "module.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

enum { IDLE, ARMED, RECORDING, RECORDED };

#define POLL_NS 2000000L
#define GIVE_UP_POLLS 5000 // 10 s at POLL_NS
#define NO_FRAME_SECONDS 2 // PengVIn calls the hook every frame, or never
#define PIECE (4u << 20)   // written at a time

typedef struct {
    PFN_vkCreateBuffer CreateBuffer;
    PFN_vkDestroyBuffer DestroyBuffer;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkMapMemory MapMemory;
    PFN_vkCreateEvent CreateEvent;
    PFN_vkDestroyEvent DestroyEvent;
    PFN_vkResetEvent ResetEvent;
    PFN_vkGetEventStatus GetEventStatus;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyImageToBuffer CmdCopyImageToBuffer;
    PFN_vkCmdSetEvent CmdSetEvent;
} device_fns;

static struct {
    pengvin_config_id_t colour_setting, depth_setting;
    uint64_t hook;

    atomic_int state;
    pthread_t worker;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    bool stop;
    atomic_bool left; // the game went on quitting without the worker

    // Written by the hook while RECORDING, read by the worker once RECORDED.
    device_fns vk;
    VkDevice device;
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize capacity;
    VkEvent done;
    const uint8_t *mapped;
    pvvr_header header;
    uint32_t saved;

    double armed_for; // the tick's own
} g = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};

static const struct {
    const char *name;
    VkFormat format;
    uint32_t bytes;  // a texel in the file
    uint32_t stored; // the most a texel takes in the image: a stencil is stored but not copied
    VkImageAspectFlags aspect;
} COLOURS[] = {
    {"Not set", VK_FORMAT_UNDEFINED, 0, 0, 0},
    {"RGBA16F", VK_FORMAT_R16G16B16A16_SFLOAT, 8, 8, VK_IMAGE_ASPECT_COLOR_BIT},
    {"R11G11B10F", VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4, 4, VK_IMAGE_ASPECT_COLOR_BIT},
    {"RGB9E5", VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, 4, 4, VK_IMAGE_ASPECT_COLOR_BIT},
}, DEPTHS[] = {
    {"Not set", VK_FORMAT_UNDEFINED, 0, 0, 0},
    {"R32F", VK_FORMAT_R32_SFLOAT, 4, 4, VK_IMAGE_ASPECT_COLOR_BIT},
    {"D32F", VK_FORMAT_D32_SFLOAT, 4, 4, VK_IMAGE_ASPECT_DEPTH_BIT},
    {"D32F S8", VK_FORMAT_D32_SFLOAT_S8_UINT, 4, 8, VK_IMAGE_ASPECT_DEPTH_BIT},
};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define MOTION_BYTES 4u // PengVIn takes motion vectors as R16G16F only

static bool load_device(const pengvin_pre_upscale_frame_t *f, device_fns *out) {
#define LOAD(name) \
    if (!(out->name = (PFN_vk##name)(void (*)(void))f->get_device_proc_addr(f->device, "vk" #name))) return false
    LOAD(CreateBuffer);
    LOAD(DestroyBuffer);
    LOAD(GetBufferMemoryRequirements);
    LOAD(GetImageMemoryRequirements);
    LOAD(AllocateMemory);
    LOAD(FreeMemory);
    LOAD(BindBufferMemory);
    LOAD(MapMemory);
    LOAD(CreateEvent);
    LOAD(DestroyEvent);
    LOAD(ResetEvent);
    LOAD(GetEventStatus);
    LOAD(CmdPipelineBarrier);
    LOAD(CmdCopyImageToBuffer);
    LOAD(CmdSetEvent);
#undef LOAD
    return true;
}

// The hook gives no instance, so the one instance-level call comes from the loader PengVIn itself uses.
static bool host_memory_type(VkPhysicalDevice physical, uint32_t allowed, uint32_t *out) {
    void *loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!loader) return false;
    PFN_vkGetPhysicalDeviceMemoryProperties get;
    *(void **)&get = dlsym(loader, "vkGetPhysicalDeviceMemoryProperties");
    if (!get) return false;
    VkPhysicalDeviceMemoryProperties have;
    get(physical, &have);
    const VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (int cached = 1; cached >= 0; cached--) {
        const VkMemoryPropertyFlags want = need | (cached ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0);
        for (uint32_t i = 0; i < have.memoryTypeCount; i++)
            if ((allowed >> i & 1) && (have.memoryTypes[i].propertyFlags & want) == want) {
                *out = i;
                return true;
            }
    }
    return false;
}

// Buffer and event are kept for the next capture: the command buffer that names them can still be pending when the
// event is set, so they may not be destroyed then. A larger frame gets new ones and the old ones are left alone.
static bool make_room(const pengvin_pre_upscale_frame_t *f, VkDeviceSize bytes) {
    const VkDevice device = (VkDevice)f->device;
    if (g.device == device && g.buffer && g.capacity >= bytes)
        return g.vk.ResetEvent(device, g.done) == VK_SUCCESS;

    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkEvent done = VK_NULL_HANDLE;
    void *mapped = NULL;
    const VkBufferCreateInfo buffer_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (g.vk.CreateBuffer(device, &buffer_info, NULL, &buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements needs;
    g.vk.GetBufferMemoryRequirements(device, buffer, &needs);
    VkMemoryAllocateInfo memory_info = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = needs.size};
    const VkEventCreateInfo event_info = {.sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    if (!host_memory_type((VkPhysicalDevice)f->physical_device, needs.memoryTypeBits, &memory_info.memoryTypeIndex) ||
        g.vk.AllocateMemory(device, &memory_info, NULL, &memory) != VK_SUCCESS ||
        g.vk.BindBufferMemory(device, buffer, memory, 0) != VK_SUCCESS ||
        g.vk.MapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS ||
        g.vk.CreateEvent(device, &event_info, NULL, &done) != VK_SUCCESS) {
        g.vk.DestroyBuffer(device, buffer, NULL);
        g.vk.FreeMemory(device, memory, NULL);
        return false;
    }
    g.device = device;
    g.buffer = buffer;
    g.memory = memory;
    g.capacity = bytes;
    g.done = done;
    g.mapped = mapped;
    return true;
}

// Catches a wrong format setting where the image's own size shows it.
static bool size_fits(VkDevice device, uint64_t image, uint64_t texels, uint32_t bytes, uint32_t stored) {
    VkMemoryRequirements needs;
    g.vk.GetImageMemoryRequirements(device, (VkImage)image, &needs);
    const uint64_t expected = texels * bytes;
    // Below 512 KiB, alignment alone can double an image. The Deck at half size, 640x400 at 4 bytes a texel, is above.
    return needs.size >= expected && (expected < (1u << 19) || needs.size < texels * stored * 2);
}

static void copy(VkCommandBuffer cmd, uint64_t image, VkImageAspectFlags aspect, VkDeviceSize at) {
    const VkBufferImageCopy region = {
        .bufferOffset = at,
        .imageSubresource = {.aspectMask = aspect, .layerCount = 1},
        .imageExtent = {g.header.width, g.header.height, 1},
    };
    g.vk.CmdCopyImageToBuffer(cmd, (VkImage)image, VK_IMAGE_LAYOUT_GENERAL, g.buffer, 1, &region);
}

static const char *record(const pengvin_pre_upscale_frame_t *f) {
    const uint32_t c = host->config.get_choice(host->config.ctx, g.colour_setting);
    const uint32_t d = host->config.get_choice(host->config.ctx, g.depth_setting);
    if (c == 0 || c >= COUNT(COLOURS) || d == 0 || d >= COUNT(DEPTHS)) return "set the colour and depth formats first";
    if (!f->color_image || !f->depth_image || !f->motion_image || !f->color_width || !f->color_height)
        return "the frame has no colour, depth or motion image";
    if (!load_device(f, &g.vk)) return "a Vulkan function is missing";

    const uint64_t texels = (uint64_t)f->color_width * f->color_height;
    const VkDevice device = (VkDevice)f->device;
    if (!size_fits(device, f->color_image, texels, COLOURS[c].bytes, COLOURS[c].stored)) return "the colour format setting does not fit the image";
    if (!size_fits(device, f->depth_image, texels, DEPTHS[d].bytes, DEPTHS[d].stored)) return "the depth format setting does not fit the image";
    if (!size_fits(device, f->motion_image, texels, MOTION_BYTES, MOTION_BYTES)) return "the motion image is not the size expected";

    const uint64_t colour_bytes = texels * COLOURS[c].bytes, depth_bytes = texels * DEPTHS[d].bytes;
    g.header = (pvvr_header){
        .magic = PVVR_MAGIC,
        .width = f->color_width,
        .height = f->color_height,
        .colour_format = COLOURS[c].format,
        .depth_format = DEPTHS[d].format,
        .motion_format = VK_FORMAT_R16G16_SFLOAT,
        .colour_bytes = colour_bytes,
        .depth_bytes = depth_bytes,
        .motion_bytes = texels * MOTION_BYTES,
    };
    if (!make_room(f, pvvr_payload(&g.header))) return "the graphics driver gave no room for the copy";

    const VkCommandBuffer cmd = (VkCommandBuffer)f->cmd;
    const VkMemoryBarrier before = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
    };
    g.vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &before, 0,
                                NULL, 0, NULL);
    copy(cmd, f->color_image, COLOURS[c].aspect, 0);
    copy(cmd, f->depth_image, DEPTHS[d].aspect,
         colour_bytes);
    copy(cmd, f->motion_image, VK_IMAGE_ASPECT_COLOR_BIT, colour_bytes + depth_bytes);
    // To the host for the worker; to every later command so the upscaler's writes wait for these reads.
    const VkMemoryBarrier after = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
    };
    g.vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &after, 0, NULL, 0,
                            NULL);
    g.vk.CmdSetEvent(cmd, g.done, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    return NULL;
}

static void on_pre_upscale(uintptr_t user, const pengvin_pre_upscale_frame_t *f) {
    (void)user;
    int armed = ARMED;
    if (!atomic_compare_exchange_strong(&g.state, &armed, RECORDING)) return;
    const char *why = !f || f->size < sizeof *f || !f->get_device_proc_addr ? "PengVIn's frame record is too short" : record(f);
    if (why) {
        say(PENGVIN_LOG_ERROR, "frame tap: not captured: %s", why);
        atomic_store(&g.state, IDLE);
        return;
    }
    pthread_mutex_lock(&g.lock);
    atomic_store(&g.state, RECORDED);
    pthread_cond_signal(&g.wake);
    pthread_mutex_unlock(&g.lock);
}

static bool write_all(FILE *file, const void *data, size_t bytes) {
    for (size_t at = 0, n; at < bytes; at += n) {
        if (atomic_load(&g.left)) return false; // the device may be going, and its memory with it
        n = bytes - at < PIECE ? bytes - at : PIECE;
        if (fwrite((const uint8_t *)data + at, 1, n, file) != n) return false;
    }
    return true;
}

static void save(void) {
    char path[4096], partial[4104];
    const pengvin_utf8_t dir = host->data_dir;
    do { // earlier runs' files stay
        const int n = snprintf(path, sizeof path, "%.*s/frame-%u.pvvr", (int)dir.len, (const char *)dir.data, g.saved);
        if (n < 0 || (size_t)n >= sizeof path) {
            say(PENGVIN_LOG_ERROR, "frame tap: the data folder's path is too long");
            return;
        }
    } while (access(path, F_OK) == 0 && ++g.saved);
    snprintf(partial, sizeof partial, "%s.part", path);
    FILE *file = fopen(partial, "wb");
    if (!file) {
        say(PENGVIN_LOG_ERROR, "frame tap: %s: %s", partial, strerror(errno));
        return;
    }
    const bool written = write_all(file, &g.header, sizeof g.header) && write_all(file, g.mapped, pvvr_payload(&g.header));
    const bool closed = fclose(file) == 0;
    if (!written || !closed || rename(partial, path) != 0) {
        say(PENGVIN_LOG_ERROR, "frame tap: could not write %s: %s", path, strerror(errno));
        unlink(partial);
        return;
    }
    g.saved++;
    say(PENGVIN_LOG_INFO, "frame tap: saved %s (%ux%u, VkFormat colour %u, depth %u)", path, g.header.width,
        g.header.height, g.header.colour_format, g.header.depth_format);
}

static bool quitting(void) {
    pthread_mutex_lock(&g.lock);
    const bool stop = g.stop;
    pthread_mutex_unlock(&g.lock);
    return stop;
}

// True once the card has made the copy. After a time-out or an error the event may still be set later, so the caller
// must not arm another capture on the same buffer.
static bool wait_for_card(void) {
    for (int i = 0; i < GIVE_UP_POLLS; i++) {
        const VkResult status = g.vk.GetEventStatus(g.device, g.done);
        if (quitting()) return false; // first: a driver that answers late must not start a file after the shutdown
        if (status == VK_EVENT_SET) return true;
        if (status != VK_EVENT_RESET) return false;
        nanosleep(&(struct timespec){.tv_nsec = POLL_NS}, NULL);
    }
    return false;
}

static void *work(void *unused) {
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&g.lock);
        while (!g.stop && atomic_load(&g.state) != RECORDED) pthread_cond_wait(&g.wake, &g.lock);
        const bool stop = g.stop;
        pthread_mutex_unlock(&g.lock);
        if (stop) return NULL;
        if (wait_for_card()) {
            save();
        } else {
            if (!quitting()) say(PENGVIN_LOG_ERROR, "frame tap: the card did not finish the copy");
            g.buffer = VK_NULL_HANDLE; // left to the device; the next capture makes its own
        }
        atomic_store(&g.state, IDLE);
    }
}

static void on_hotkey(uintptr_t user, pengvin_action_id_t id) {
    (void)user;
    (void)id;
    if (!host->config.get_choice(host->config.ctx, g.colour_setting) ||
        !host->config.get_choice(host->config.ctx, g.depth_setting)) {
        say(PENGVIN_LOG_ERROR, "frame tap: the colour and depth formats are not set");
        toast("Set the colour and depth formats in this mod's settings first", 4000);
        return;
    }
    int idle = IDLE;
    const bool armed = atomic_compare_exchange_strong(&g.state, &idle, ARMED);
    toast(armed ? "Saving a frame" : "Still saving the last frame", 1500);
}

// PengVIn calls the hook only from its own FSR and DLSS upscaling: not with the game's, which is the default, nor XeSS.
void frame_tap_tick(double dt) {
    int armed = ARMED;
    if (atomic_load(&g.state) != ARMED) g.armed_for = 0;
    else if ((g.armed_for += dt) > NO_FRAME_SECONDS && atomic_compare_exchange_strong(&g.state, &armed, IDLE)) {
        const char *why = "No frame to save: choose AMD FSR or DLSS as PengVIn's upscaler";
        say(PENGVIN_LOG_WARN, "frame tap: %s", why);
        toast(why, 6000);
    }
}

void frame_tap_stop(const struct timespec *until) {
    if (!until) host->world.unregister_pre_upscale(host->world.ctx, g.hook);
    pthread_mutex_lock(&g.lock);
    g.stop = true;
    pthread_cond_signal(&g.wake);
    pthread_mutex_unlock(&g.lock);
    if (!until) return;
    // A stalled disk or driver may hold it: then it is left behind.
    if (pthread_clockjoin_np(g.worker, NULL, CLOCK_MONOTONIC, until) != 0) atomic_store(&g.left, true);
    // The buffer and event stay: the device may already be going, and it frees them.
}

static pengvin_config_id_t choice(const char *key, const char *label, const char *help, const pengvin_utf8_t *names,
                                  size_t count) {
    const pengvin_config_api_t *config = &host->config;
    return config->register_choice(config->ctx, text(key), text(label), text(help), names, count, 0, NULL, 0);
}

bool frame_tap_start(void) {
    pengvin_utf8_t colours[COUNT(COLOURS)], depths[COUNT(DEPTHS)];
    for (size_t i = 0; i < COUNT(COLOURS); i++) colours[i] = text(COLOURS[i].name);
    for (size_t i = 0; i < COUNT(DEPTHS); i++) depths[i] = text(DEPTHS[i].name);
    g.colour_setting = choice("colour_format", "Colour format", "The game's colour image before upscaling. A wrong choice can crash the game when a frame is saved.", colours, COUNT(COLOURS));
    g.depth_setting = choice("depth_format", "Depth format", "The game's depth image. A wrong choice can crash the game when a frame is saved.", depths, COUNT(DEPTHS));
    if (!add_hotkey("save_frame", "Save a frame",
                    "Saves the next frame's colour, depth and motion images to the mod's data folder.", PENGVIN_VK_F8, on_hotkey))
        return false;

    if (pthread_create(&g.worker, NULL, work, NULL) != 0) return false;
    g.hook = host->world.register_pre_upscale(host->world.ctx, on_pre_upscale, 0);
    if (g.hook) return true;
    say(PENGVIN_LOG_ERROR, "frame tap: PengVIn refused the pre-upscale hook");
    const struct timespec until = soon();
    frame_tap_stop(NULL);
    frame_tap_stop(&until);
    return false;
}
