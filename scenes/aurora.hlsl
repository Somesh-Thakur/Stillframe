// @name   Aurora
// @desc   Curtains of northern light over snowy peaks, mirrored in a still lake. They breathe with your music.
// @audio
// @lines  720
// @fps    15
// @param  glow   float 1.0 0.3 2.0 "Glow"
// @param  tint   color #3df2a0     "Aurora colour"
// @param  top    color #8a4dff     "Upper colour"
// @param  stars  float 1.0 0.0 2.0 "Stars"

float3 stars(float2 p)
{
    float2 g = floor(p * 90.0), f = frac(p * 90.0) - 0.5;
    float2 h = hash22(g);
    float d = length(f - (h - 0.5) * 0.7);
    float size = frac(h.x * 57.0);
    float on = step(0.86, h.y);
    return on * smoothstep(0.16, 0.0, d) * (0.25 + size * size) * (0.75 + 0.25 * sin(iTime * (1.0 + h.x * 3.0) + h.y * 90.0)) * lerp(float3(0.7, 0.8, 1.0), float3(1.0, 0.9, 0.8), h.x);
}

// Look up through stacked sheets of light: each step is a little higher.
float3 curtains(float2 p, float jitter)
{
    float3 dir = normalize(float3(p.x * 0.9, p.y + 0.16, 1.0));
    float3 sum = 0;
    float t = iTime * 0.035;
    float2 a = dir.xz / dir.y, b = a * 1.75;
    float bendA = 1.3 * noise2(a * 0.55 + t) + 0.25 * noise2(a * 2.1 - t * 2.0), bendB = 1.3 * noise2(b * 0.55 + t) + 0.25 * noise2(b * 2.1 - t * 2.0);
    float rays = 0.55 + 0.45 * noise2(float2((a.x * 1.3 + bendA) * 16.0, t * 6.0));
    [unroll] for (int i = 0; i < 14; i++)
    {
        float k = (i + jitter) / 14.0;
        float2 q = lerp(a, b, k);
        q.x += lerp(bendA, bendB, k);
        float fold = 1.0 - abs(2.0 * noise2(float2(q.x * 2.3 + t, q.y * 0.35 + 7.0)) - 1.0);
        sum += lerp(P_tint, P_top, smoothstep(0.15, 0.85, k)) * pow(fold, 10.0) * exp(-k * 2.6) * smoothstep(0.0, 0.08, k);
    }
    sum *= rays * 22.0 / 14.0;
    return sum * 0.17 * smoothstep(0.0, 0.22, p.y);
}

float3 sky(float2 p, float jitter)
{
    float3 c = lerp(float3(0.016, 0.050, 0.075), float3(0.003, 0.006, 0.022), saturate(p.y * 1.7));
    c += stars(p) * P_stars * smoothstep(0.03, 0.3, p.y);
    c += curtains(p, jitter) * P_glow * (1.0 + iBass * 0.9);
    return c + P_tint * 0.05 * P_glow * exp(-p.y * 7.0);
}

float peak(float x, float seed, float sharp)
{
    float v = 0, a = 0.5;
    [unroll] for (int i = 0; i < 6; i++) { v += a * (1.0 - abs(2.0 * noise2(float2(x, seed)) - 1.0)); x = x * 2.1 + 5.3; seed += 3.7; a *= sharp; }
    return v;
}

float3 scene(float2 uv, float2 px)
{
    const float H = 0.30;
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - H);
    bool water = p.y < 0;
    float depth = max(0.0, -p.y);
    if (water)
    {
        float z = 1.0 / (depth + 0.02);
        p.x += (noise2(float2(p.x * z * 0.9, z * 1.6 + iTime * 0.35)) - 0.5) * depth * 0.10;
        p.y = depth * (1.0 + 0.25 * (noise2(float2(p.x * 9.0, z * 2.4 - iTime * 0.5)) - 0.5));
    }
    float3 col = sky(p, hash21(px));

    // two mountain ranges, lit by the sky behind and the lights above
    [branch] if (p.y < 0.24)
    {
        float far = 0.035 + 0.12 * peak(p.x * 1.3 + 2.0, 1.0, 0.45) - 0.02;
        float near = -0.075 + 0.17 * peak(p.x * 0.9 + 9.0, 4.0, 0.5) + 0.05 * abs(p.x);
        float snow = noise2(float2(p.x * 34.0 + p.y * 60.0, p.y * 46.0 - p.x * 14.0));
        float3 farC = lerp(float3(0.012, 0.030, 0.045), float3(0.05, 0.11, 0.13), smoothstep(0.35, 0.8, snow) * smoothstep(far - 0.09, far, p.y)) + P_tint * 0.016 * P_glow;
        float aa = 1.2 / iResolution.y;
        col = lerp(col, farC, smoothstep(aa, -aa, p.y - far));
        col = lerp(col, float3(0.004, 0.010, 0.017), smoothstep(aa, -aa, p.y - near));
    }
    if (water)
    {
        col *= lerp(0.75, 0.35, saturate(depth * 3.0));
        col += P_tint * 0.02 * exp(-depth * 30.0);
    }
    else col += float3(0.01, 0.03, 0.035) * exp(-p.y * 30.0);
    return pow(filmic(col * 1.5), 0.75);
}
