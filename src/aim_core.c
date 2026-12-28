// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#include "aim_core.h"
#include "module.h"

#include <math.h>
#include <string.h>

#define RADIANS 0.017453292f
#define NEAR_DEG 1.0f       // so close, the stick rests
#define FULL_DEG 30.0f      // so far off, it is pushed all the way
#define LEAST 0.25f         // the least push, to be past the game's dead zone, which nobody has measured
#define OWN_DEAD 0.15f      // the player's own stick
#define OWN_RATE (120 * RADIANS) // a second, at all the way
#define BLEND 0.2f          // seconds for the game's pitch to leave the view or come back
#define BACK_SECONDS 1.5f   // then the view goes to the game's look instead
#define SLIDE (60 * RADIANS)
#define ALONG_RATE (400 * RADIANS) // no head turns faster for long: a gap that is there at once is closed at this
#define HOME_YAW (1.2f * RADIANS) // just outside where the stick rests
#define HOME_PITCH (3 * RADIANS)

float aim_wrap(float angle) {
    return isfinite(angle) ? remainderf(angle, 6.28318531f) : 0;
}

float aim_turn(const aim_state *s, float yaw) {
    return s->mode == AIM_OFF ? 0 : aim_wrap(s->view - yaw);
}

static float push(float error) {
    const float degrees = fabsf(error) / RADIANS;
    if (!(degrees >= NEAR_DEG)) return 0;
    return copysignf(LEAST + (1 - LEAST) * fminf(degrees / FULL_DEG, 1), error);
}

// The look goes where it was, and past the edge with the head. False: it is where the view is, and nobody has to hold it.
static bool go_along(aim_state *s, const aim_in *in, float dt) {
    const float edge = fmaxf(in->edge, 0), off = aim_wrap(s->view + in->head_yaw - s->body);
    const float past = off > edge ? off - edge : off < -edge ? off + edge : 0;
    s->body = aim_wrap(s->body + fmaxf(-ALONG_RATE * dt, fminf(ALONG_RATE * dt, past)));
    const float apart = aim_wrap(s->body - s->view);
    if (past != 0 || !(fabsf(apart) < HOME_YAW)) return true;
    if (fabsf(aim_wrap(in->yaw - s->body)) >= HOME_YAW || fabsf(in->pitch - s->rest) >= HOME_PITCH) return true; // the game is not there yet
    const float step = fminf(fabsf(apart), SLIDE * dt);
    s->view = aim_wrap(s->view + copysignf(step, apart));
    return fabsf(apart) - step >= 0.1f * RADIANS;
}

void aim_step(aim_state *s, const aim_in *in, aim_out *out) {
    const float dt = in->dt > 0 ? fminf(in->dt, 0.1f) : 0;
    *out = (aim_out){0};
    if (in->hand && s->mode != AIM_ON) {
        if (s->mode == AIM_OFF) s->view = in->yaw, s->rest = in->pitch;
        s->mode = AIM_ON;
    } else if (!in->hand && s->mode == AIM_ON) {
        s->mode = in->along ? AIM_ALONG : AIM_BACK;
        s->back_for = 0;
        // Back to ahead of the player, or as near to that as the edge lets it.
        s->body = s->view;
    } else if (in->along && s->mode == AIM_OFF && fabsf(in->head_yaw) > in->edge) {
        *s = (aim_state){.mode = AIM_ALONG, .view = in->yaw, .rest = in->pitch, .weight = s->weight, .body = in->yaw};
    } else if (!in->along && s->mode == AIM_ALONG) {
        s->mode = AIM_BACK;
        s->back_for = 0;
    }
    if (s->mode != AIM_OFF && fabsf(in->own) > OWN_DEAD) {
        const float by = in->own * OWN_RATE * dt;
        s->view = aim_wrap(s->view - by), s->body = aim_wrap(s->body - by); // the player's own turn is the body's at once
    }
    if (s->mode == AIM_ALONG) {
        if (!go_along(s, in, dt)) s->mode = AIM_OFF;
    }
    if (s->mode == AIM_BACK) {
        s->back_for += dt;
        const float away = aim_wrap(in->yaw - s->view);
        const bool home = fabsf(away) < HOME_YAW && fabsf(in->pitch - s->rest) < HOME_PITCH;
        if (home || s->back_for > BACK_SECONDS) { // the last of it, or all when the game does not come: the view goes to it, slowly
            const float step = fminf(fabsf(away), SLIDE * dt);
            s->view = aim_wrap(s->view + copysignf(step, away));
            if (fabsf(away) - step < 0.1f * RADIANS) s->mode = AIM_OFF;
        }
    }
    const float by = dt / BLEND;
    s->weight = s->mode == AIM_OFF ? fmaxf(s->weight - by, 0) : fminf(s->weight + by, 1);
    if (s->mode == AIM_OFF) return;

    const bool points = in->points;
    const float yaw = s->mode == AIM_ON ? s->view + in->head_yaw + (points ? in->hand_yaw : 0) : s->mode == AIM_ALONG ? s->body : s->view;
    const float pitch = s->mode != AIM_ON ? s->rest : points ? in->hand_pitch : in->head_pitch;
    const float side = aim_wrap(yaw - in->yaw), up = pitch - in->pitch;
    out->steers = true;
    out->x = -push(side); // a stick to the right turns to the right, which is down in yaw
    out->y = push(up);
    out->off = hypotf(side, up) / RADIANS;
    out->yaw = yaw, out->pitch = pitch;
}

#define ASTRAY_DEG 3.0f
#define ASTRAY_SECONDS 0.5f
#define STEEP (50 * RADIANS) // the game may stop its look somewhere beyond this

void aim_sent(aim_follow *f, float yaw, float pitch) {
    const unsigned at = f->count++ % AIM_PLACES;
    f->yaw[at] = yaw, f->pitch[at] = pitch;
}

bool aim_follows(aim_follow *f, float dt, float yaw, float pitch) {
    if (f->count < AIM_PLACES) return true;
    float least = INFINITY;
    unsigned late = 0;
    bool steep = false;
    for (unsigned back = 1; back <= AIM_PLACES; back++) { // the newest first
        const unsigned at = (f->count - back) % AIM_PLACES;
        const float off = fmaxf(fabsf(aim_wrap(f->yaw[at] - yaw)), fabsf(f->pitch[at] - pitch));
        if (off < least - 0.1f * RADIANS) least = off, late = back;
        steep |= fabsf(f->pitch[at]) > STEEP;
    }
    if (least < ASTRAY_DEG * RADIANS) f->astray = 0, f->behind += ((float)late - f->behind) * 0.05f;
    else if (!steep) f->astray += dt > 0 ? fminf(dt, 0.1f) : 0;
    return f->astray < ASTRAY_SECONDS;
}

bool aim_points(const float barrel[3], float tan_v, float shape, bool was, float at[2]) {
    at[0] = at[1] = 0;
    if (!(tan_v > 0 && shape > 0 && barrel[2] < -0.05f)) return false; // at the side or behind
    const float x = barrel[0] / -barrel[2] / (tan_v * shape), y = barrel[1] / -barrel[2] / tan_v;
    const float limit = was ? AIM_LOST : AIM_FOUND;
    if (!(fabsf(x) <= limit && fabsf(y) <= limit)) return false;
    at[0] = fmaxf(-1, fminf(1, x)), at[1] = fmaxf(-1, fminf(1, y));
    return true;
}

void aim_place(const float camera[], const float way[3], float tan_v, float shape, float at[2]) {
    float part[3];
    for (int k = 0; k < 3; k++) part[k] = camera[4 * k] * way[0] + camera[4 * k + 1] * way[1] + camera[4 * k + 2] * way[2];
    const float ahead = fmaxf(part[1], 0.05f);
    const float x = part[0] / ahead / (tan_v * shape), y = part[2] / ahead / tan_v;
    at[0] = x >= -1 && x <= 1 ? x : x > 0 ? 1 : x < 0 ? -1 : 0;
    at[1] = y >= -1 && y <= 1 ? y : y > 0 ? 1 : y < 0 ? -1 : 0;
}

#define MIDDLE 8  // the middle that is moved: this part of the height, square
#define LARGEST 384

static void dot(uint8_t *picture, int width, int height, int cx, int cy) {
    const int r = height / 270 > 2 ? height / 270 : 2;
    for (int y = -r - 2; y <= r + 2; y++)
        for (int x = -r - 2; x <= r + 2; x++) {
            const int far = x * x + y * y, px = cx + x, py = cy + y;
            if (px < 0 || py < 0 || px >= width || py >= height || far > (r + 2) * (r + 2)) continue;
            uint8_t *to = picture + ((size_t)py * (size_t)width + (size_t)px) * 4;
            to[0] = to[1] = to[2] = far <= r * r ? 255 : 0; // white with a dark rim, to be seen on either
        }
}

void aim_draw(uint8_t *const picture[], int pictures, uint8_t *interface, uint32_t width, uint32_t height, const float at[2]) {
    static uint8_t middle[LARGEST * LARGEST * 4]; // one thread draws
    const int w = (int)width, h = (int)height;
    int side = h / MIDDLE < LARGEST ? h / MIDDLE : LARGEST;
    if (side > w) side = w;
    const int left = (w - side) / 2, top = (h - side) / 2;
    const int cx = (int)lroundf((at[0] + 1) / 2 * (float)(w - 1)), cy = (int)lroundf((1 - at[1]) / 2 * (float)(h - 1));
    if (interface)
        for (int y = 0; y < side; y++) {
            uint8_t *from = interface + ((size_t)(top + y) * width + (size_t)left) * 4;
            memcpy(middle + (size_t)y * (size_t)side * 4, from, (size_t)side * 4);
            memset(from, 0, (size_t)side * 4);
        }
    for (int i = 0; i < pictures; i++) {
        if (interface)
            for (int y = 0; y < side; y++) {
                const int py = cy - side / 2 + y;
                if (py < 0 || py >= h) continue;
                for (int x = 0; x < side; x++) {
                    const int px = cx - side / 2 + x;
                    const uint8_t *from = middle + ((size_t)y * (size_t)side + (size_t)x) * 4;
                    if (px < 0 || px >= w || !from[3]) continue;
                    uint8_t *to = picture[i] + ((size_t)py * width + (size_t)px) * 4;
                    for (int k = 0; k < 3; k++) { // as PengVIn lays it on: what is under it shows by what alpha leaves
                        const unsigned v = from[k] + (to[k] * (255u - from[3]) + 127) / 255;
                        to[k] = v > 255 ? 255 : (uint8_t)v;
                    }
                }
            }
        dot(picture[i], w, h, cx, cy);
    }
}
