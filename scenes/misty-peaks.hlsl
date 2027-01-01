// @name   Misty peaks
// @desc   Sunrise over endless ridges, with mist moving through the valleys. One of the lightest scenes.
// @lines  900
// @fps    12
// @param  sun    color #ff9a62     "Sunlight"
// @param  air    color #5b86cf     "Mist colour"
// @param  wind   float 1.0 0.0 3.0 "Wind"

float crest(float x, float s)
{
    float v = 0, a = 0.5;
    [unroll] for (int i = 0; i < 6; i++) { float n = noise2(float2(x, s + i * 7.0)); v += a * (i < 3 ? 1.0 - abs(2.0 * n - 1.0) : n); x = x * 2.05 + 3.1; a *= 0.46; }
    return v;
}

float3 scene(float2 uv, float2 px)
{
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y);
    const float2 S = float2(-0.30, 0.70);
    float sd = length(p - S);
    float3 col = lerp(P_sun * float3(1.0, 0.88, 0.78), P_air * float3(0.62, 0.74, 0.98), smoothstep(0.52, 1.05, uv.y));
    col += P_sun * (exp(-sd * 3.2) * 0.55 + exp(-sd * 11.0) * 0.5) + float3(1.0, 0.92, 0.75) * smoothstep(0.046, 0.041, sd) * 1.3;
    float2 cq = float2(p.x * 1.1 + iTime * 0.004 * P_wind, uv.y * 5.0);
    col = lerp(col, float3(1.0, 0.90, 0.82), 0.34 * smoothstep(0.48, 0.80, fbm(cq)) * smoothstep(0.62, 0.85, uv.y));

    float aa = 1.2 / iResolution.y, through = 1;
    float3 hills = 0;
    [loop] for (int i = 7; i >= 0; i--)
    {
        float k = i / 7.0, base = lerp(0.60, 0.02, pow(k, 0.88)), tall = lerp(0.13, 0.25, k);
        if (uv.y > base + tall * 0.55 + 0.06) continue;            // above everything this ridge can reach
        float x = p.x * lerp(2.3, 0.95, k) + i * 11.7 + iTime * 0.0012 * (i + 1) * P_wind;
        float y = base + tall * (crest(x, i * 3.0) - 0.42), bare = y;
        // trees on the nearest ridges
        if (i > 4) { float tx = x * lerp(70.0, 42.0, (i - 5) / 2.0); float2 th = hash22(float2(floor(tx), i)); y += (0.006 + 0.020 * th.x) * (i - 4) * 0.52 * saturate(1.0 - abs(frac(tx) - 0.5) * 2.4) * step(0.25, th.y); }
        float below = y - uv.y;
        if (below < -aa) continue;
        float3 rock = lerp(P_air * 0.62 + P_sun * 0.34, P_air * float3(0.055, 0.085, 0.120), pow(k, 0.62));
        rock += P_sun * 0.20 * exp(-below * 42.0) * exp(-abs(p.x - S.x) * 1.2) * (1.0 - k * 0.75);           // sunlit edge
        float2 fq = float2(p.x * 2.1 - iTime * 0.012 * P_wind * (1.0 + k) + i * 5.0, uv.y * 5.5 + i);
        float fog = 0.6 * noise2(fq) + 0.35 * noise2(fq * 2.3 + 9.0);
        float mist = smoothstep(0.0, lerp(0.10, 0.26, k), bare - uv.y) * (0.40 + 0.85 * fog) * (1.0 - k * 0.72);
        rock = lerp(rock, P_air * lerp(0.62, 0.80, k) + P_sun * (0.48 - 0.36 * k + 0.22 * exp(-abs(p.x - S.x) * 2.0)), saturate(mist) * 0.88);
        float a = smoothstep(-aa, aa, below);
        hills += through * rock * a;
        through *= 1.0 - a;
        if (through < 0.01) break;
    }
    col = hills + col * through;
    // a small flock far away
    [unroll] for (int b = 0; b < 6; b++)
    {
        float2 h = hash22(float2(b, 3.0));
        float2 q = p - float2(fmod(iTime * 0.012 + h.x * 0.22 + 0.9, 2.4) - 1.2, 0.80 + h.y * 0.06 + 0.008 * sin(iTime * 0.7 + b));
        float flap = 0.35 + 0.55 * sin(iTime * (5.0 + h.x * 2.0) + b * 2.0);
        float wing = abs(q.y - abs(q.x) * flap + q.x * q.x * 42.0 * flap);
        col = lerp(col, float3(0.10, 0.11, 0.16), smoothstep(0.0016, 0.0004, wing) * smoothstep(0.011, 0.008, abs(q.x)) * 0.8);
    }
    col += P_sun * 0.10 * exp(-sd * 1.6);
    return pow(filmic(col * 0.82), 0.95);
}
