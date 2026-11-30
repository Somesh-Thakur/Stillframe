// @name   Fireflies
// @desc   Soft lights drifting through a dark forest. They gather near your mouse.
// @mouse
// @param  glow   color #ffd36b     "Light colour"
// @param  count  float 1.0 0.3 1.5 "How many"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2(uv.x * aspect, uv.y);
    float3 col = lerp(float3(0.01, 0.025, 0.02), float3(0.03, 0.06, 0.06), uv.y);

    // distant trees
    float trees = 0.18 + 0.12 * fbm(float2(p.x * 2.5, 3.0));
    col = lerp(col, float3(0.005, 0.012, 0.01), smoothstep(trees + 0.01, trees, uv.y));

    float2 m = float2(iMouse.x * aspect, iMouse.y);
    float pull = iMouse.z;
    [loop] for (int i = 0; i < 48; i++)
    {
        float fi = i;
        if (fi > 48.0 * P_count) break;
        float2 seed = float2(hash21(float2(fi, 1.7)), hash21(float2(fi, 9.1)));
        float t = iTime * (0.04 + seed.x * 0.05);
        float2 pos = float2(frac(seed.x + t * 0.3 + 0.1 * sin(t * 3.0 + fi)) * aspect,
                            0.15 + 0.75 * frac(seed.y + 0.08 * sin(t * 2.0 + fi * 1.3)));
        pos = lerp(pos, m + (seed - 0.5) * 0.25, pull * 0.35);
        float d = length(p - pos);
        float blink = 0.5 + 0.5 * sin(iTime * (1.0 + seed.y * 2.0) + fi * 7.0);
        col += P_glow * (0.00035 / (d * d + 0.00012)) * (0.25 + 0.75 * blink) * 0.55;
    }
    return col;
}
