// @name   Synthwave
// @desc   Driving into a neon sunset that never ends. The beat lights up the road.
// @audio
// @lines  900
// @param  sun    color #ff3d81     "Sun colour"
// @param  grid   color #39c6ff     "Grid colour"
// @param  speed  float 1.0 0.0 3.0 "Speed"

float ridge(float x, float seed)
{
    float g = floor(x), f = frac(x);
    float a = hash21(float2(g, seed)), b = hash21(float2(g + 1.0, seed));
    return lerp(a, b, f);                                // straight slopes: low-poly mountains
}

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    const float H = 0.40;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - H);
    float aa = 1.3 / iResolution.y;
    const float2 C = float2(0.0, 0.185);
    float R = 0.225 * (1.0 + iBass * 0.03);
    float3 col;

    if (p.y >= 0)
    {
        float3 top = float3(0.020, 0.008, 0.075);
        col = lerp(P_sun * float3(0.85, 0.50, 0.75), float3(0.17, 0.035, 0.30), smoothstep(0.0, 0.20, p.y));
        col = lerp(col, top, smoothstep(0.12, 0.60, p.y));
        // stars
        float2 g = floor(p * 70.0), h = hash22(g);
        float2 sd = frac(p * 70.0) - 0.5 - (h - 0.5) * 0.7;
        col += step(0.90, h.y) * smoothstep(0.13, 0.0, length(sd)) * smoothstep(0.15, 0.45, p.y) * (0.5 + 0.5 * sin(iTime * (1.0 + h.x * 3.0) + h.x * 50.0));

        // sun, cut by stripes that sink slowly
        float2 s = p - C;
        float r = length(s), y = (s.y + R) / (2.0 * R);     // 0 bottom, 1 top
        float3 sunC = lerp(P_sun * 1.15, float3(1.0, 0.80, 0.28), smoothstep(0.15, 0.95, y)) * 1.5;
        float band = frac(y * 9.0 - iTime * 0.05 * P_speed), gap = saturate(0.62 - y) * 0.95;
        float faa = 9.0 / (2.0 * R) * aa;
        float cut = y < 0.62 ? smoothstep(gap - faa, gap + faa, band) * smoothstep(1.0, 1.0 - faa, band) : 1.0;
        col += P_sun * exp(-max(0.0, r - R) * 6.5) * (0.42 + 0.45 * iBass);
        col = lerp(col, sunC, smoothstep(aa, -aa, r - R) * cut);

        // two ranges of low-poly mountains with lit edges
        [unroll] for (int i = 0; i < 2; i++)
        {
            float x = p.x * (i ? 5.0 : 8.0) + i * 13.0 + 40.0;
            float valley = smoothstep(0.10, 0.95, abs(p.x));
            float m = (0.55 * ridge(x, i + 1.0) + 0.45 * ridge(x * 2.0, i + 5.0)) * lerp(0.035, i ? 0.20 : 0.24, valley) * (i ? 0.72 : 1.0);
            float e = p.y - m;
            float face = ridge(x * 2.0 + 0.5, i + 9.0);
            float3 rock = lerp(float3(0.055, 0.012, 0.13), float3(0.16, 0.035, 0.26), face * smoothstep(m - 0.16, m, p.y)) * (i ? 0.45 : 1.0);
            float2 tri = float2(x * 2.0, p.y * 26.0);
            float wire = min(abs(frac(tri.x + tri.y * 0.5) - 0.5), abs(frac(tri.x - tri.y * 0.5) - 0.5));
            rock += P_grid * smoothstep(0.045, 0.0, wire) * (i ? 0.16 : 0.09);
            col = lerp(col, rock, smoothstep(aa, -aa, e));
            col += lerp(P_sun, P_grid, i * 0.7) * exp(-abs(e) * 420.0) * 0.75;
        }
        col += P_sun * exp(-p.y * 28.0) * 0.42;
    }
    else
    {
        float d = -p.y, z = 0.16 / (d + 0.0012);
        float2 g = float2(p.x * z * 2.2, z * 2.2 + iTime * P_speed * 1.6);
        // the sky's light on a polished floor
        col = float3(0.018, 0.004, 0.055) + P_sun * 0.42 * exp(-d * 11.0);
        float ripple = 0.5 + 0.5 * sin(d * 300.0 / (1.0 + d * 9.0));
        col += P_sun * exp(-abs(p.x) * (6.0 - 5.0 * d)) * exp(-d * 4.2) * (0.30 + 0.28 * ripple);
        // grid lines: sharp core and a wide glow, both fading with distance
        float2 w = float2(z * 2.2, z * z * 2.2 / 0.16) * (1.0 / iResolution.y);
        float2 l = abs(frac(g) - 0.5); l = 0.5 - l;
        float2 core = smoothstep(w * 1.6 + 0.012, w * 0.3, l) * saturate(0.30 / max(w, 1e-4));
        float2 glow = exp(-l * 13.0) * saturate(0.10 / max(w, 1e-4));
        float beat = 1.0 + iLevel * 0.9;
        float fade = exp(-z * 0.13);
        col += P_grid * (max(core.x, core.y) * 1.15 + (glow.x + glow.y) * 0.24) * fade * beat;
        col += lerp(P_sun, 1.0, 0.25) * exp(-d * 130.0) * 0.75;
    }
    float2 v = uv - 0.5;
    return pow(filmic(col * (1.15 - 0.9 * dot(v, v))), 0.92);
}
