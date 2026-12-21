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
    float black;        // nits at the palette's black (lifts the shadows)
    float hud;          // the status bar's brightness (1 = as the game)
    float hud_top;      // where the status bar starts (0..1 down; >1 none)
    int calib;          // HDR calibration page, 0 none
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

// Nits to the swapchain's encoding (HDR modes; SDR takes paper white as 1)
vec4 EncodeNits(vec3 nits)
{
    if (params.mode == 1)
    {
        const mat3 to2020 = mat3(0.6274, 0.0691, 0.0164,
                                 0.3293, 0.9195, 0.0880,
                                 0.0433, 0.0114, 0.8956);
        return vec4(PQ(to2020 * nits), 1.0);
    }
    if (params.mode == 2)
    {
        return vec4(nits / 80.0, 1.0);
    }
    return vec4(clamp(nits / params.paper_white, 0.0, 1.0), 1.0);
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

    // the black level lifts the shadows; white stays at paper white
    vec3 nits = min(mix(vec3(params.black), vec3(params.paper_white), lin),
                    vec3(params.peak));
    if (params.mode == 1)
    {
        const mat3 to2020 = mat3(0.6274, 0.0691, 0.0164,
                                 0.3293, 0.9195, 0.0880,
                                 0.0433, 0.0114, 0.8956);
        return vec4(PQ(to2020 * nits), 1.0);
    }
    return vec4(nits / 80.0, 1.0);
}

// The game's colour at a place on the screen: the status bar at its own
// brightness, and the HDR calibration pages' patterns behind the text.
vec4 EncodeAt(vec3 c, vec2 uv)
{
    if (params.calib != 0 && dot(c, vec3(1.0)) < 0.02)
    {
        // the pattern, where the game drew black
        if (params.calib == 1)
        {
            // black level: eight squares a step apart above black
            if (uv.y > 0.35 && uv.y < 0.65 && uv.x > 0.1 && uv.x < 0.9)
            {
                float k = floor((uv.x - 0.1) / 0.1);
                float f = fract((uv.x - 0.1) / 0.1);
                if (f > 0.15 && f < 0.85)
                {
                    return Encode(vec3((k + 1.0) / 255.0 * 2.0));
                }
            }
            return Encode(vec3(0.0));
        }
        if (params.calib == 2)
        {
            // paper white: a grey ramp and a white square
            if (uv.y > 0.3 && uv.y < 0.45 && uv.x > 0.08 && uv.x < 0.92)
            {
                return Encode(vec3((uv.x - 0.08) / 0.84));
            }
            if (uv.y > 0.5 && uv.y < 0.75 && uv.x > 0.4 && uv.x < 0.6)
            {
                return Encode(vec3(1.0));
            }
            return Encode(vec3(0.0));
        }
        if (params.calib == 3)
        {
            // peak: a square at the peak setting inside one at the
            // most the signal holds; raise the peak until the inner
            // square disappears
            if (uv.y > 0.3 && uv.y < 0.8 && uv.x > 0.3 && uv.x < 0.7)
            {
                bool inner = uv.y > 0.45 && uv.y < 0.65 && uv.x > 0.42 && uv.x < 0.58;
                return EncodeNits(vec3(inner ? params.peak : 10000.0));
            }
            return EncodeNits(vec3(0.0));
        }
        if (params.calib == 4)
        {
            // saturation: Doom-like colours at full and half strength
            if (uv.y > 0.3 && uv.y < 0.8 && uv.x > 0.1 && uv.x < 0.9)
            {
                const vec3 bars[6] = vec3[6](vec3(0.9, 0.1, 0.1), vec3(0.1, 0.7, 0.1),
                    vec3(0.2, 0.3, 0.9), vec3(0.9, 0.8, 0.2), vec3(0.6, 0.35, 0.15),
                    vec3(0.7, 0.2, 0.7));
                int i = int(clamp(floor((uv.x - 0.1) / 0.8 * 6.0), 0.0, 5.0));
                return Encode(bars[i] * (uv.y < 0.55 ? 1.0 : 0.5));
            }
            return Encode(vec3(0.0));
        }
        if (params.calib == 5)
        {
            // HUD: the status bar's grey under the game's
            if (uv.y > 0.3 && uv.y < 0.5 && uv.x > 0.25 && uv.x < 0.75)
            {
                return Encode(vec3(0.6));
            }
            if (uv.y > 0.55 && uv.y < 0.75 && uv.x > 0.25 && uv.x < 0.75)
            {
                return Encode(vec3(0.6) * params.hud);
            }
            return Encode(vec3(0.0));
        }
    }
    if (uv.y >= params.hud_top && params.calib == 0)
    {
        return Encode(c * params.hud);
    }
    return Encode(c);
}
