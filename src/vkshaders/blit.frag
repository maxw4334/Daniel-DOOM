#version 450
#extension GL_GOOGLE_include_directive : require
// The hardware renderer's frame (RGBA, filtered to the window's size),
// encoded for the swapchain.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D frame;

#include "encode.glsl"

void main()
{
    color = EncodeAt(texture(frame, uv).rgb, uv);
}
