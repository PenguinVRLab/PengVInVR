// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Finds the OpenXR service that is running on this machine (WiVRn for a headset, the module's own Monado with the
// PenguinLens driver for the glasses) and loads that service's own client library. An OpenXR loader and the system's
// "active runtime" setting are not needed: SteamOS sets none, and the container PengVIn runs in there has no loader.
//
// Each library knows its service's socket under $XDG_RUNTIME_DIR; the two are listed together here.

#define _GNU_SOURCE
#include "runtime.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <openxr/openxr_loader_negotiation.h>

typedef struct {
    const char *name;
    uint32_t kind;       // the setting that asks for it
    const char *socket;  // under $XDG_RUNTIME_DIR
    const char *flatpak; // the app that holds the library, or NULL
    const char *library; // in the module's folder, the app's lib folder or a system one
} service;

// In the order they are tried. WiVRn is last: it answers its socket only once a headset is connected, and a game that
// asks before that waits in it, so whatever else is running must have had its turn.
static const service SERVICES[] = {
    {"PenguinLens", RUNTIME_GLASSES, "pengvin-vr/comp_ipc", NULL, "glasses/lib/libopenxr_monado.so"}, // glasses/build.sh
    {"Monado", RUNTIME_GLASSES, "monado_comp_ipc", NULL, "libopenxr_monado.so"},
    {"WiVRn", RUNTIME_WIVRN, "wivrn/comp_ipc", "io.github.wivrn.wivrn", "wivrn/libopenxr_wivrn.so"},
};
#define SERVICE_COUNT (sizeof SERVICES / sizeof *SERVICES)

// Whether a service listens on the socket. A crashed one leaves the file. Asked with the wrong kind of socket, so that
// the service never sees a connection: a live one is refused for its kind, a dead one for having nobody behind it.
static bool alive(const char *path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof address.sun_path) return false;
    strcpy(address.sun_path, path);
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    const bool live = connect(fd, (const struct sockaddr *)&address, sizeof address) != 0 && errno == EPROTOTYPE;
    close(fd);
    return live;
}

static void *load(const service *s, const char *module_folder) {
    char path[4096];
    if (strchr(s->library, '/') && !s->flatpak) { // the module's own
        snprintf(path, sizeof path, "%s/%s", module_folder, s->library);
        return dlopen(path, RTLD_NOW | RTLD_LOCAL);
    }
    const char *home = getenv("HOME");
    if (!home || !*home) {
        const struct passwd *user = getpwuid(getuid());
        home = user ? user->pw_dir : "";
    }
    if (s->flatpak) {
        char mine[2048];
        snprintf(mine, sizeof mine, "%s/.local/share/flatpak", home);
        // The last: the machine's own, seen from a container.
        const char *installs[] = {mine, "/var/lib/flatpak", "/run/host/var/lib/flatpak"};
        for (size_t i = 0; i < sizeof installs / sizeof *installs; i++) {
            snprintf(path, sizeof path, "%s/app/%s/current/active/files/lib/%s", installs[i], s->flatpak, s->library);
            void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
            if (library) return library;
        }
    }
    const char *folders[] = {"/usr/local/lib", "/usr/lib/x86_64-linux-gnu", "/usr/lib64", "/usr/lib"};
    for (size_t i = 0; i < sizeof folders / sizeof *folders; i++) {
        snprintf(path, sizeof path, "%s/%s", folders[i], s->library);
        void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (library) return library;
    }
    return NULL;
}

// What an OpenXR loader does to open a runtime.
static PFN_xrGetInstanceProcAddr open_service(const service *s, const char *module_folder) {
    void *library = load(s, module_folder);
    PFN_xrNegotiateLoaderRuntimeInterface negotiate = NULL;
    if (library) *(void **)&negotiate = dlsym(library, "xrNegotiateLoaderRuntimeInterface");
    if (!negotiate) return NULL;
    const XrNegotiateLoaderInfo us = {
        .structType = XR_LOADER_INTERFACE_STRUCT_LOADER_INFO,
        .structVersion = XR_LOADER_INFO_STRUCT_VERSION,
        .structSize = sizeof us,
        .minInterfaceVersion = 1,
        .maxInterfaceVersion = XR_CURRENT_LOADER_RUNTIME_VERSION,
        .minApiVersion = XR_MAKE_VERSION(1, 0, 0),
        .maxApiVersion = XR_MAKE_VERSION(1, 0x3ff, 0xfff),
    };
    XrNegotiateRuntimeRequest runtime = {
        .structType = XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST,
        .structVersion = XR_RUNTIME_INFO_STRUCT_VERSION,
        .structSize = sizeof runtime,
    };
    return XR_SUCCEEDED(negotiate(&us, &runtime)) ? runtime.getInstanceProcAddr : NULL;
}

static PFN_xrGetInstanceProcAddr open_loader(const char *module_folder) {
    char path[4200];
    snprintf(path, sizeof path, "%s/libopenxr_loader.so.1", module_folder);
    void *library = *module_folder ? dlopen(path, RTLD_NOW | RTLD_LOCAL) : NULL;
    if (!library) library = dlopen("libopenxr_loader.so.1", RTLD_NOW | RTLD_LOCAL);
    PFN_xrGetInstanceProcAddr get = NULL;
    if (library) *(void **)&get = dlsym(library, "xrGetInstanceProcAddr");
    return get;
}

static bool usb_says(const char *root, const char *device, const char *what, const char *id) {
    char path[4096], got[8] = "";
    snprintf(path, sizeof path, "%s/%s/%s", root, device, what);
    FILE *f = fopen(path, "re");
    if (!f) return false;
    const bool same = fgets(got, sizeof got, f) && strncmp(got, id, 4) == 0;
    fclose(f);
    return same;
}

// The RayNeo Air 3s, the glasses PenguinLens drives.
static bool glasses_plugged_in(void) {
    const char *root = getenv("PENGUIN_RAYNEO_SYSFS"); // as the driver itself looks
    if (!root || !*root) root = "/sys/bus/usb/devices";
    DIR *devices = opendir(root);
    if (!devices) return false;
    bool found = false;
    for (const struct dirent *d; !found && (d = readdir(devices));)
        found = usb_says(root, d->d_name, "idVendor", "1bbb") && usb_says(root, d->d_name, "idProduct", "af50");
    closedir(devices);
    return found;
}

// What the setting means here and now.
static uint32_t meant(uint32_t wanted) {
    const char *said = getenv("XR_RUNTIME_JSON");
    if (said && *said) return RUNTIME_SYSTEM; // whoever names a runtime there means that one
    return wanted == RUNTIME_ANY && glasses_plugged_in() ? RUNTIME_GLASSES : wanted;
}

static bool running(const service *s) {
    const char *folder = getenv("XDG_RUNTIME_DIR");
    char path[4096];
    if (folder && *folder) snprintf(path, sizeof path, "%s/%s", folder, s->socket);
    else snprintf(path, sizeof path, "/run/user/%u/%s", (unsigned)getuid(), s->socket);
    return alive(path);
}

PFN_xrGetInstanceProcAddr runtime_next(unsigned *at, uint32_t wanted, const char *module_folder, const char **name,
                                       const char **why) {
    wanted = meant(wanted);
    while (*at < SERVICE_COUNT) {
        const service *s = &SERVICES[(*at)++];
        if (wanted != RUNTIME_ANY && wanted != s->kind) continue;
        if (!running(s)) continue;
        *name = s->name;
        const PFN_xrGetInstanceProcAddr get = open_service(s, module_folder);
        if (get) return get;
        *why = "a headset service is running, but its OpenXR library could not be loaded";
    }
    if (*at > SERVICE_COUNT) return NULL;
    (*at)++;
    if (wanted != RUNTIME_SYSTEM) return NULL;
    *name = "the system's OpenXR runtime";
    return open_loader(module_folder);
}

// Runs a program of the desktop's. False: there is none of that name.
static bool run(char *const command[]) {
    // The game's own signal settings are not for it, nor its output for the game's.
    posix_spawnattr_t how;
    posix_spawn_file_actions_t files;
    sigset_t none, all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_init(&how);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    posix_spawnattr_setsigmask(&how, &none);
    posix_spawnattr_setsigdefault(&how, &all);
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDWR, 0);
    posix_spawn_file_actions_adddup2(&files, 0, 1);
    posix_spawn_file_actions_adddup2(&files, 0, 2);
    pid_t child;
    const int failed = posix_spawnp(&child, command[0], &files, &how, command, environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&how);
    if (failed) return false;
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
    return true;
}

// The game is cut off from the network and may be in a container; a service the desktop's own systemd starts is in
// neither. Its unit has one name, so a second one is refused while the first still runs.
static bool start_unit(const char *what, const char *module_folder) {
    char script[4200], game[16], unit[48];
    snprintf(script, sizeof script, "%s/start-headset.sh", module_folder);
    snprintf(game, sizeof game, "%d", (int)getpid());
    snprintf(unit, sizeof unit, "--unit=pengvin-vr-%s", what);
    return run((char *const[]){"systemd-run", "--user", "--collect", "--quiet", "--no-block", unit,
                               "/usr/bin/env", "bash", script, // systemd-run would look "bash" up in the container
                               (char *)what, game, NULL});
}

const char *runtime_start(uint32_t wanted, const char *module_folder, bool *starting) {
    *starting = false;
    wanted = meant(wanted);
    if (wanted != RUNTIME_WIVRN && wanted != RUNTIME_GLASSES) return "no headset service is running";
    for (size_t i = 0; i < SERVICE_COUNT; i++)
        if (SERVICES[i].kind == wanted && running(&SERVICES[i])) return "the headset service does not answer";
    if (wanted == RUNTIME_GLASSES && !glasses_plugged_in()) return "the glasses are not plugged in";

    const bool wivrn = wanted == RUNTIME_WIVRN;
    if (!start_unit(wivrn ? "wivrn" : "glasses", module_folder)) return "no headset service is running, and systemd-run, which would start it, is missing";
    *starting = true;
    return wivrn ? "starting WiVRn; connect the headset to this machine" : "starting the glasses";
}

void runtime_sound(const char *through, const char *module_folder, bool on) {
    for (size_t i = 0; i < SERVICE_COUNT; i++) // the glasses are a screen with speakers, which the system knows by itself
        if (strcmp(SERVICES[i].name, through) == 0 && SERVICES[i].kind != RUNTIME_WIVRN) return;
    if (on) start_unit("sound", module_folder);
    else run((char *const[]){"systemctl", "--user", "--quiet", "--no-block", "stop", "pengvin-vr-sound", NULL});
}
