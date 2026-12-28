// Copyright 2026, Patrick Carey
// SPDX-License-Identifier: GPL-3.0-or-later
#version 450
layout(push_constant) uniform P { mat4 eye_from_room; vec4 eye_alpha; vec4 glow_gain; } p;
layout(location = 0) in vec3 at;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 colour;
invariant gl_Position; // what is see-through is drawn twice, and the second time must meet the first
layout(location = 0) out vec3 room;
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_colour;
void main() {
    gl_Position = p.eye_from_room * vec4(at, 1);
    room = at;
    out_normal = normal;
    out_colour = colour;
}
