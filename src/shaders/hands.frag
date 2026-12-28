// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
// Light from above, some from the player's eyes, and a pale edge, so that a dark glove can be told from a dark room. Writes
// linear light, already multiplied by its alpha; the image's format encodes it.
#version 450
layout(push_constant) uniform P { mat4 eye_from_room; vec4 eye_alpha; vec4 glow_gain; } p;
layout(location = 0) in vec3 room;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 colour;
layout(location = 0) out vec4 pixel;
void main() {
    const vec3 to_eye = normalize(p.eye_alpha.xyz - room);
    vec3 n = normalize(normal);
    if (dot(n, to_eye) < 0) n = -n;
    const float facing = dot(n, to_eye), glow = p.glow_gain.x;
    const float light = 0.22 + 0.50 * max(dot(n, vec3(0.30, 0.87, 0.39)), 0) + 0.38 * facing;
    const float edge = 0.30 * pow(1 - facing, 3);
    const vec3 c = colour * p.glow_gain.y * mix(light, 1, glow) + (1 - glow) * edge * vec3(0.55, 0.75, 1.0);
    pixel = vec4(clamp(c, 0, 1), 1) * p.eye_alpha.w;
}
