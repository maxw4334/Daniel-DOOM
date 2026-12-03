#version 450
// Draws the game's 8-bit buffer through the palette, then encodes it for
// the swapchain: SDR as is, HDR10 (PQ, BT.2020) or scRGB (linear, BT.709).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform sampler2D screen;
layout(set = 0, binding = 1) uniform sampler2D palette;
layout(push_constant) uniform Params
{
    int mode;           // 0 SDR, 1 HDR10 PQ, 2 scRGB, 3 SDR to an sRGB format
    float paper_white;  // nits for the palette's white
    float peak;         // brightest nits the display shows
    float gamma;        // the palette's encoding (2.2)
} params;

vec3 PQ(vec3 nits)
{
    const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    vec3 y = pow(clamp(nits / 10000.0, 0.0, 1.0), vec3(m1));
    return pow((c1 + c2 * y) / (1.0 + c3 * y), vec3(m2));
}

void main()
{
    ivec2 size = textureSize(screen, 0);
    ivec2 t = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
    int index = int(texelFetch(screen, t, 0).r * 255.0 + 0.5);
    vec3 c = texelFetch(palette, ivec2(index, 0), 0).rgb;

    if (params.mode == 0)
    {
        color = vec4(c, 1.0);
        return;
    }

    // Doom's palette was made for CRTs: a plain 2.2 power curve, not the
    // sRGB curve Windows uses for SDR in HDR (which greys out the
    // darkest colours).  Index 0 stays exactly black.
    vec3 lin = pow(c, vec3(params.gamma));

    if (params.mode == 3)
    {
        // The swapchain re-encodes with the sRGB curve; undo it so the
        // display gets the palette's values.
        color = vec4(mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)),
                         step(0.04045, c)), 1.0);
        return;
    }

    vec3 nits = min(lin * params.paper_white, vec3(params.peak));
    if (params.mode == 1)
    {
        const mat3 to2020 = mat3(0.6274, 0.0691, 0.0164,
                                 0.3293, 0.9195, 0.0880,
                                 0.0433, 0.0114, 0.8956);
        color = vec4(PQ(to2020 * nits), 1.0);
    }
    else
    {
        color = vec4(nits / 80.0, 1.0);
    }
}
