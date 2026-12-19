// Shared by present.frag and blit.frag: encode a colour in the palette's
// gamma for the swapchain: SDR as is, HDR10 (PQ, BT.2020) or scRGB
// (linear, BT.709).
layout(push_constant) uniform Params
{
    int mode;           // 0 SDR, 1 HDR10 PQ, 2 scRGB, 3 SDR to an sRGB format
    float paper_white;  // nits for the palette's white
    float peak;         // brightest nits the display shows
    float gamma;        // the palette's encoding (2.2)
    float saturation;   // 1 = as is
} params;

vec3 PQ(vec3 nits)
{
    const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    vec3 y = pow(clamp(nits / 10000.0, 0.0, 1.0), vec3(m1));
    return pow((c1 + c2 * y) / (1.0 + c3 * y), vec3(m2));
}

// Saturation in linear light, around the colour's own luminance (BT.709).
vec3 Saturate(vec3 lin)
{
    float y = dot(lin, vec3(0.2126, 0.7152, 0.0722));
    return max(mix(vec3(y), lin, params.saturation), vec3(0.0));
}

vec4 Encode(vec3 c)
{
    // Doom's palette was made for CRTs: a plain 2.2 power curve, not the
    // sRGB curve Windows uses for SDR in HDR (which greys out the
    // darkest colours).  Black stays exactly black.
    vec3 lin = pow(max(c, vec3(0.0)), vec3(params.gamma));

    if (params.saturation != 1.0)
    {
        lin = Saturate(lin);
        c = pow(lin, vec3(1.0 / params.gamma));
    }
    if (params.mode == 0)
    {
        return vec4(c, 1.0);
    }

    if (params.mode == 3)
    {
        // The swapchain re-encodes with the sRGB curve; undo it so the
        // display gets the palette's values.
        return vec4(mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)),
                        step(0.04045, c)), 1.0);
    }

    vec3 nits = min(lin * params.paper_white, vec3(params.peak));
    if (params.mode == 1)
    {
        const mat3 to2020 = mat3(0.6274, 0.0691, 0.0164,
                                 0.3293, 0.9195, 0.0880,
                                 0.0433, 0.0114, 0.8956);
        return vec4(PQ(to2020 * nits), 1.0);
    }
    return vec4(nits / 80.0, 1.0);
}
