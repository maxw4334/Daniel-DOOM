#version 450
#extension GL_GOOGLE_include_directive : require
// The touch controls, encoded for the swapchain like the game (blended
// over it with their alpha).
layout(location = 0) in vec4 c;
layout(location = 0) out vec4 color;

#include "encode.glsl"

void main()
{
    color = vec4(Encode(c.rgb).rgb, c.a);
}
