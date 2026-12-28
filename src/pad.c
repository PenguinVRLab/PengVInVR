// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// "Play with VR controllers": puts what the controllers press (play.c) into the pad the game reads. PengVIn lets a mod
// change a pad only while one is in a seat, so a pad is made with uinput while the controllers are awake. It stays quiet:
// it takes the seat, and brings the game's rumble to the hands. What is pressed goes in through on_gamepad, and through
// the made pad itself only while PengVIn does not ask, or its own phone reads the pads before any mod does.
// Off by default, and then no pad is made and none is changed.
//
// on_gamepad runs on PengVIn's input thread, about every 8 ms; the made pad has a thread of its own.

#define _GNU_SOURCE
#include "aim.h"
#include "module.h"
#include "play.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define MS 1000000ll
#define GONE_NS (3000 * MS)   // both controllers gone for this long: so is the pad
#define SILENT_NS (150 * MS)  // PengVIn asks no mod about the pads: a hotkey is being chosen, another mod has the input...
#define RETRY_NS (2000 * MS)
#define WAKE 0.35f            // PengVIn seats a pad once an axis has moved by 0.3 from where it rested
#define WAKE_HARD 0.7f        // for somebody between us and PengVIn who takes a little from it: Steam makes a pad of its own from ours
#define WAKE_NS (60 * MS)
#define WAKE_EVERY_NS (500 * MS)
#define WAKES 10              // so many: harder while no pad has a seat, no more while another has one. Twice as many: the player is told
#define EFFECTS 16

static struct {
    pengvin_config_id_t setting, ring;
    pthread_t thread;
    bool started, said;
    bool unseen; // the player was told that nobody takes the made pad
    unsigned wait; // ticks until the thread is tried again
    atomic_bool stop;
    _Atomic int64_t called, seated, met; // on_gamepad: last time, last time with a pad in a seat, last time our pad was in it
    _Atomic int64_t wakes_until;         // a push of the right stick up to `push` is ours, and not for the game
    _Atomic float push;
    atomic_bool on, left_handed;         // the settings. PengVIn holds them while it writes to the disk: on_gamepad does not wait for that
    pthread_mutex_t lock;                // controls, carries
    play controls;
    bool carries; // the made pad has what is pressed, and on_gamepad adds nothing
    bool phone;   // because PengVIn's phone is out
} s = {.lock = PTHREAD_MUTEX_INITIALIZER};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static bool look_at_settings(void) { // the game's thread and the made pad's: either may be held up
    const bool on = host->config.get_bool(host->config.ctx, s.setting);
    atomic_store(&s.left_handed, weapon_left_handed());
    play_with_ring(s.ring && host->config.get_bool(host->config.ctx, s.ring));
    if (atomic_exchange(&s.on, on) && !on) { // on again, everything has to be pressed anew
        pthread_mutex_lock(&s.lock);
        s.controls = (play){0};
        pthread_mutex_unlock(&s.lock);
    }
    return on;
}

static void pressed_now(pengvin_pad_t *pad) { // the lock is held
    play_view view;
    const bool known = controllers_held(&view);
    play_update(&s.controls, known ? &view : NULL, atomic_load(&s.left_handed), now_ns(), pad);
}

// ---- PengVIn's input thread

static float further(float a, float b) { return fabsf(b) > fabsf(a) ? b : a; }

// Our push, or what is left of it in a pad made from ours.
static bool is_wake(const pengvin_pad_t *p) {
    const float push = atomic_load(&s.push);
    return !p->buttons && p->left_trigger < 0.01f && p->right_trigger < 0.01f && fabsf(p->left_x) < 0.01f && fabsf(p->left_y) < 0.01f &&
           fabsf(p->right_y) < 0.01f && p->right_x > 0.001f && p->right_x < push + 0.02f;
}

static uint32_t with_controllers(uint32_t slot, bool connected, pengvin_pad_t *pad) {
    static bool given; // one seat gets it: the game puts all of them together
    if (slot == 0) given = false;
    if (atomic_load(&s.stop) || !atomic_load(&s.on)) return 0;
    const int64_t now = now_ns(), before = atomic_exchange(&s.called, now);
    if (before) play_waited(now - before);
    if (!connected || !pad) return 0;
    atomic_store(&s.seated, now);
    if (now < atomic_load(&s.wakes_until) && is_wake(pad)) {
        pad->right_x = 0;
        atomic_store(&s.met, now);
    }
    if (given) return 0;
    given = true;
    pthread_mutex_lock(&s.lock);
    pengvin_pad_t mine = {0};
    if (s.carries && !s.phone) { // PengVIn asks again, and at once: a poll without it would be a let go
        play_switch(&s.controls, false, now);
        play_elsewhere(s.carries = false);
    }
    if (!s.carries) pressed_now(&mine);
    pthread_mutex_unlock(&s.lock);
    pad->buttons |= mine.buttons;
    pad->left_trigger = fmaxf(pad->left_trigger, mine.left_trigger);
    pad->right_trigger = fmaxf(pad->right_trigger, mine.right_trigger);
    pad->left_x = further(pad->left_x, mine.left_x);
    pad->left_y = further(pad->left_y, mine.left_y);
    pad->right_x = further(pad->right_x, mine.right_x);
    pad->right_y = further(pad->right_y, mine.right_y);
    return 0;
}

// On any gamepad, with VR controllers on or off. Once they are all down the game sees none of them until all are up.
static void recentre_combo(uint32_t slot, pengvin_pad_t *pad) {
    static bool held[4];
    if (slot >= 4) return;
    if ((pad->buttons & PLAY_RECENTRE) == PLAY_RECENTRE && !held[slot]) {
        held[slot] = true;
        screen_recentre();
    }
    if (!(pad->buttons & PLAY_RECENTRE)) held[slot] = false;
    if (held[slot]) pad->buttons &= ~PLAY_RECENTRE;
}

uint32_t pad_asked(uintptr_t user, uint32_t slot, bool connected, pengvin_pad_t *pad) {
    (void)user;
    const uint32_t answer = with_controllers(slot, connected, pad);
    if (connected && pad && !atomic_load(&s.stop)) recentre_combo(slot, pad);
    if (connected && pad) aim_pad(slot, pad); // last: while the hand aims, the right stick is its
    return answer;
}

// ---- The made pad, on its own thread

typedef struct {
    int fd; // -1: there is none
    int32_t sent[KEY_MAX + 1], axes[ABS_CNT];
    struct { bool there, plays; float strong, weak; int64_t length, ends; } effects[EFFECTS]; // ends 0: when it is stopped
    int64_t woken;
    unsigned wakes;
    bool deaf; // it does not say what the game wants to be felt
} made;

static const struct { uint32_t button; uint16_t key; } KEYS[] = { // X and Y are named after where they are, not what they say
    {PENGVIN_PAD_A, BTN_SOUTH}, {PENGVIN_PAD_B, BTN_EAST}, {PENGVIN_PAD_X, BTN_NORTH}, {PENGVIN_PAD_Y, BTN_WEST},
    {PENGVIN_PAD_LEFT_SHOULDER, BTN_TL}, {PENGVIN_PAD_RIGHT_SHOULDER, BTN_TR}, {PENGVIN_PAD_VIEW, BTN_SELECT}, {PENGVIN_PAD_MENU, BTN_START},
    {PENGVIN_PAD_LEFT_THUMB, BTN_THUMBL}, {PENGVIN_PAD_RIGHT_THUMB, BTN_THUMBR}, {PENGVIN_PAD_DPAD_UP, BTN_DPAD_UP},
    {PENGVIN_PAD_DPAD_DOWN, BTN_DPAD_DOWN}, {PENGVIN_PAD_DPAD_LEFT, BTN_DPAD_LEFT}, {PENGVIN_PAD_DPAD_RIGHT, BTN_DPAD_RIGHT}};

static void unmake(made *m) {
    controllers_rumble(0, 0);
    if (m->fd < 0) return;
    ioctl(m->fd, UI_DEV_DESTROY);
    close(m->fd); // the pad goes with it, whatever the call above said, and with the process, however that ends
    *m = (made){.fd = -1};
}

// NULL, or what went wrong.
static const char *make(made *m) {
    *m = (made){.fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC)}; // no program we start may keep it
    if (m->fd < 0) return "/dev/uinput cannot be opened";
    bool ok = ioctl(m->fd, UI_SET_EVBIT, EV_KEY) >= 0 && ioctl(m->fd, UI_SET_EVBIT, EV_ABS) >= 0 && ioctl(m->fd, UI_SET_EVBIT, EV_FF) >= 0 &&
              ioctl(m->fd, UI_SET_FFBIT, FF_RUMBLE) >= 0;
    for (size_t i = 0; ok && i < sizeof KEYS / sizeof *KEYS; i++) ok = ioctl(m->fd, UI_SET_KEYBIT, KEYS[i].key) >= 0;
    static const uint16_t AXES[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ};
    for (int i = 0; ok && i < 6; i++) {
        struct uinput_abs_setup axis = {.code = AXES[i], .absinfo = {.minimum = i < 4 ? -32768 : 0, .maximum = i < 4 ? 32767 : 255}};
        ok = ioctl(m->fd, UI_ABS_SETUP, &axis) >= 0;
    }
    struct uinput_setup setup = {.id = {.bustype = BUS_VIRTUAL, .vendor = 0x5056, .product = 0x5652, .version = 1}, .ff_effects_max = EFFECTS};
    snprintf(setup.name, sizeof setup.name, "PengVInVR controllers");
    char phys[40]; // whose it is
    snprintf(phys, sizeof phys, "pengvin-vr/%d", (int)getpid());
    ok = ok && ioctl(m->fd, UI_SET_PHYS, phys) >= 0;
    if (ok && ioctl(m->fd, UI_DEV_SETUP, &setup) >= 0 && ioctl(m->fd, UI_DEV_CREATE) >= 0) return NULL;
    unmake(m);
    return "the system made no pad";
}

// Only what changed. False: the pad is of no use any more.
static bool send(made *m, const pengvin_pad_t *p) {
    struct input_event all[sizeof KEYS / sizeof *KEYS + 7] = {0};
    size_t n = 0;
    for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
        const int32_t is = (p->buttons & KEYS[i].button) != 0;
        if (is == m->sent[KEYS[i].key]) continue;
        m->sent[KEYS[i].key] = is;
        all[n++] = (struct input_event){.type = EV_KEY, .code = KEYS[i].key, .value = is};
    }
    const struct { uint16_t axis; float is; } axes[] = {
        {ABS_X, p->left_x * 32767}, {ABS_Y, p->left_y * -32767}, {ABS_RX, p->right_x * 32767}, {ABS_RY, p->right_y * -32767},
        {ABS_Z, p->left_trigger * 255}, {ABS_RZ, p->right_trigger * 255}};
    for (size_t i = 0; i < 6; i++) {
        const int32_t is = (int32_t)lroundf(axes[i].is);
        if (is == m->axes[axes[i].axis]) continue;
        m->axes[axes[i].axis] = is;
        all[n++] = (struct input_event){.type = EV_ABS, .code = axes[i].axis, .value = is};
    }
    if (!n) return true;
    all[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
    return write(m->fd, all, n * sizeof *all) == (ssize_t)(n * sizeof *all);
}

// The game's rumble. Whoever uploads one is held by the system until it is answered, for 30 seconds at the most.
static void answer(made *m, int64_t now) {
    struct input_event e;
    errno = EAGAIN;
    while (read(m->fd, &e, sizeof e) == (ssize_t)sizeof e) {
        if (e.type == EV_UINPUT && e.code == UI_FF_UPLOAD) {
            struct uinput_ff_upload up = {.request_id = (uint32_t)e.value};
            if (ioctl(m->fd, UI_BEGIN_FF_UPLOAD, &up) < 0) continue;
            const struct ff_effect *f = &up.effect;
            const bool fits = f->type == FF_RUMBLE && f->id >= 0 && f->id < EFFECTS;
            if (fits) {
                m->effects[f->id].there = true; // one that plays goes on with its new strength
                m->effects[f->id].strong = (float)f->u.rumble.strong_magnitude / 65535;
                m->effects[f->id].weak = (float)f->u.rumble.weak_magnitude / 65535;
                m->effects[f->id].length = f->replay.length * MS;
                m->effects[f->id].ends = f->replay.length ? now + f->replay.length * MS : 0;
            }
            up.retval = fits ? 0 : -EINVAL;
            ioctl(m->fd, UI_END_FF_UPLOAD, &up);
        } else if (e.type == EV_UINPUT && e.code == UI_FF_ERASE) {
            struct uinput_ff_erase gone = {.request_id = (uint32_t)e.value};
            if (ioctl(m->fd, UI_BEGIN_FF_ERASE, &gone) < 0) continue;
            if (gone.effect_id < EFFECTS) memset(&m->effects[gone.effect_id], 0, sizeof m->effects[0]);
            gone.retval = 0;
            ioctl(m->fd, UI_END_FF_ERASE, &gone);
        } else if (e.type == EV_FF && e.code < EFFECTS) {
            m->effects[e.code].plays = e.value > 0;
            m->effects[e.code].ends = m->effects[e.code].length ? now + m->effects[e.code].length : 0;
        }
    }
    if (errno != EAGAIN && errno != EINTR && !m->deaf && !atomic_load(&s.stop)) {
        m->deaf = true;
        say(PENGVIN_LOG_WARN, "pad: %s; the game's rumble is not felt", strerror(errno));
    }
    float strong = 0, weak = 0;
    for (int i = 0; i < EFFECTS; i++) {
        if (m->effects[i].ends && now >= m->effects[i].ends) m->effects[i].plays = false;
        if (!m->effects[i].there || !m->effects[i].plays) continue;
        strong = fmaxf(strong, m->effects[i].strong);
        weak = fmaxf(weak, m->effects[i].weak);
    }
    controllers_rumble(strong, weak); // the strong motor is the left one
}

// PengVIn's own phone reads the pads before a mod changes them.
static bool phone_holds(void) {
    pengvin_phone_state_t state = {.size = sizeof state};
    if (host->size < offsetof(pengvin_host_api_t, phone) + sizeof host->phone || !host->phone.state) return false;
    return host->phone.state(host->phone.ctx, &state) && ((state.flags & PENGVIN_PHONE_STATE_FREE) || state.open);
}

// What the made pad says now: nothing, a push to be noticed, or everything.
static bool tell(made *m, int64_t now) {
    const bool focused = host->input.window_focused();
    const bool phone = focused && phone_holds();
    pengvin_pad_t out = {0};
    pthread_mutex_lock(&s.lock);
    const bool carries = (focused && (now - atomic_load(&s.called) > SILENT_NS || phone)); // it may have been called since
    s.phone = phone;
    if (carries != s.carries) play_switch(&s.controls, carries, now);
    play_elsewhere(carries);
    s.carries = carries;
    if (carries) pressed_now(&out);
    pthread_mutex_unlock(&s.lock);
    if (carries && !focused) out = (pengvin_pad_t){0};

    const bool ours = atomic_load(&s.met) != 0, any = now - atomic_load(&s.seated) < 300 * MS;
    if (any && ours) m->wakes = 0;
    if (!carries && focused && (!any || (!ours && m->wakes < WAKES))) {
        if (now - m->woken > WAKE_EVERY_NS) m->woken = now, m->wakes++;
        // It is also known as ours for a while after: PengVIn may read the pad later, and one made from ours later still.
        if (now - m->woken < WAKE_NS) {
            out.right_x = m->wakes > WAKES ? WAKE_HARD : WAKE;
            atomic_store(&s.push, out.right_x);
            atomic_store(&s.wakes_until, now + 150 * MS);
        }
        if (m->wakes > 2 * WAKES && !s.unseen) {
            s.unseen = true;
            say(PENGVIN_LOG_WARN, "pad: PengVIn has given it no seat; the VR controllers play only while another gamepad is connected");
            toast("VR controllers: PengVIn does not see their gamepad. Connect any gamepad to play with them.", 10000);
        }
    }
    return send(m, &out);
}

static void *work(void *unused) {
    (void)unused;
    made m = {.fd = -1};
    int64_t awake = 0, retry = 0;
    bool was_on = false, told = false, met = false;
    while (!atomic_load(&s.stop)) {
        const bool on = look_at_settings();
        const int64_t now = now_ns();
        controllers_play(on);
        if (on != was_on) say(PENGVIN_LOG_INFO, "pad: playing with the VR controllers is %s", on ? "on" : "off");
        was_on = on;
        play_view view;
        if (on && controllers_held(&view) && (view.hand[0].awake || view.hand[1].awake)) awake = now;
        if (!on) awake = retry = 0;
        const bool want = (awake && (now - awake < GONE_NS));
        if (want && m.fd < 0 && now >= retry) {
            const char *why = make(&m);
            if (atomic_load(&s.stop)) break; // left behind in a call: PengVIn's functions are not ours any more
            atomic_store(&s.met, 0);
            met = false;
            if (!why) say(PENGVIN_LOG_INFO, "pad: made one for the VR controllers");
            else retry = now + RETRY_NS;
            if (why && !told) {
                say(PENGVIN_LOG_WARN, "pad: %s: %s. The VR controllers play only while another gamepad is connected", why, strerror(errno));
                toast("VR controllers: no gamepad could be made (/dev/uinput). Connect any gamepad to play with them.", 10000);
            }
            told = told || why;
        }
        if (!want && m.fd >= 0) {
            unmake(&m);
            if (atomic_load(&s.stop)) break;
            say(PENGVIN_LOG_INFO, "pad: taken away: %s", on ? "the VR controllers are gone" : "the setting is off");
        }
        if (m.fd >= 0) {
            answer(&m, now);
            if (atomic_load(&s.stop)) break;
            const bool told_it = tell(&m, now);
            if (atomic_load(&s.stop)) break;
            if (!told_it) {
                say(PENGVIN_LOG_WARN, "pad: %s; a new one is made", strerror(errno));
                unmake(&m);
                retry = now + 1000 * MS;
            }
            if (!met && atomic_load(&s.met)) say(PENGVIN_LOG_INFO, "pad: PengVIn has given it a seat");
            met = atomic_load(&s.met) != 0;
        }
        struct pollfd wait = {.fd = m.fd, .events = POLLIN}; // a call for rumble wakes it at once
        poll(&wait, 1, m.fd >= 0 ? 4 : on ? 20 : 100);
    }
    unmake(&m);
    controllers_play(false);
    return NULL;
}

// ---- The game's thread

void pad_tick(void) {
    if (!s.setting || !look_at_settings() || s.started || (s.wait > 0 && s.wait--)) return; // looked at here too: that thread may hang in a call
    const int failed = pthread_create(&s.thread, NULL, work, NULL);
    s.started = !failed;
    s.wait = 300;
    if (failed && !s.said) say(PENGVIN_LOG_WARN, "pad: no thread for it: %s", strerror(failed));
    s.said = s.said || failed;
}

void pad_start(void) {
    const pengvin_config_api_t *c = &host->config;
    s.setting = c->register_bool(c->ctx, text("vr_gamepad"), text("Play with VR controllers"),
                                 text("The headset's two controllers are the gamepad. The triggers are L2 and R2, the left grip L1. The right grip is R1 in "
                                      "menus and vehicles, and nothing on foot. A and B together are Start, X and Y together Select. The left "
                                      "controller's Menu button makes the left stick the D-pad, until it is pressed again. A connected gamepad keeps working."),
                                 false, NULL, 0);
    s.ring = c->register_bool(c->ctx, text("vr_ring"), text("Weapon wheel on the right stick"),
                              text("With the VR controllers: hold the right stick's click to open the weapon wheel. Point with the stick, then press A to take "
                                   "the weapon; a click or the trigger does it too. With the reload by hand the left grip then grabs: magazines, the slide, and things to pick up. Off: the left grip opens "
                                   "the wheel."), true, NULL, 0);
    if (!s.setting) say(PENGVIN_LOG_WARN, "pad: PengVIn took no setting; the VR controllers cannot play");
}

void pad_stop(const struct timespec *until) {
    atomic_store(&s.stop, true); // on_gamepad adds nothing from here on
    if (!until || !s.started) return;
    if (pthread_clockjoin_np(s.thread, NULL, CLOCK_MONOTONIC, until) != 0) say(PENGVIN_LOG_WARN, "pad: its thread does not end; it is left");
}
