#version 450
#extension GL_GOOGLE_include_directive : require
// Draws the game's 8-bit buffer through the palette, then encodes it for
// the swapchain.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D screen;
layout(set = 0, binding = 1) uniform sampler2D palette;

#include "encode.glsl"

void main()
{
    ivec2 size = textureSize(screen, 0);
    ivec2 t = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
    int index = int(texelFetch(screen, t, 0).r * 255.0 + 0.5);
    color = EncodeAt(texelFetch(palette, ivec2(index, 0), 0).rgb, uv);
}
