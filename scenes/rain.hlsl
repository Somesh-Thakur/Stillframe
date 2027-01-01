// @name   Rainy window
// @desc   City lights through a wet window at night. Drops gather, run and leave trails.
// @lines  720
// @fps    20
// @param  warm   color #ffae57     "Warm lights"
// @param  cold   color #4fa8ff     "Cold lights"
// @param  rain   float 1.0 0.2 1.6 "Rain"

// Out-of-focus lights. soft: 0 = crisp discs seen through a drop, 1 = through fogged glass
float3 city(float2 p, float soft)
{
    float3 c = lerp(float3(0.030, 0.026, 0.050), float3(0.010, 0.016, 0.036), saturate(p.y + 0.55));
    c += P_warm * 0.11 * exp(-abs(p.y + 0.30) * 5.0);
    [unroll] for (int i = 0; i < 3; i++)
    {
        float f = 3.2 + i * 1.9;
        float2 q = p * f + float2(i * 4.7 + iTime * 0.012 * (i - 1), i * 2.3);
        float2 g = floor(q), h = hash22(g + i * 19.0);
        float2 d = frac(q) - 0.5 - (h - 0.5) * 0.15;
        float r = 0.14 + 0.14 * frac(h.x * 13.0), w = 0.02 + 0.10 * soft;
        float disc = smoothstep(r + w, r - w, length(d));
        disc *= 0.75 + 0.35 * smoothstep(r - 0.10, r, length(d));          // brighter rim, like a real lens
        float band = smoothstep(0.52, 0.10, abs(p.y + 0.20));              // the lights sit along the street
        float on = step(0.40, h.y) * band;
        float flick = 0.85 + 0.15 * sin(iTime * (0.4 + h.x) + h.y * 40.0);
        float3 tint = h.x < 0.50 ? P_warm : h.x < 0.74 ? P_cold : h.x < 0.88 ? float3(1.0, 0.22, 0.24) : float3(0.95, 0.92, 0.85);
        c += tint * disc * on * flick * (0.50 - i * 0.09);
    }
    return c;
}

// xy = how the water bends the view, z = how much water is here
float3 drops(float2 p, float scale, float seed)
{
    float2 q = p * float2(scale, scale * 0.28);
    float col = floor(q.x);
    float2 hc = hash22(float2(col, seed));
    float fall = iTime * (0.035 + 0.045 * hc.y) * (0.6 + 0.4 * P_rain);
    q.y += hc.x * 10.0 + fall;
    float row = floor(q.y);
    float2 h = hash22(float2(col, row) + seed);
    if (h.x > 0.62 * P_rain) return 0;
    float2 f = frac(q) - 0.5;
    f.x -= (h.y - 0.5) * 0.55 + 0.05 * sin(p.y * 26.0 + h.y * 30.0);
    // it sticks, then lets go
    float t = frac(iTime * (0.05 + 0.07 * h.y) + h.x * 7.0);
    float y = 0.34 - 0.68 * smoothstep(0.35, 1.0, t) ;
    float2 d = float2(f.x, (f.y - y) / 0.28);
    d.y *= d.y > 0 ? 0.70 : 1.05;                                          // rounder below, pulled out above
    float r = 0.16 + 0.10 * frac(h.y * 9.0), l = length(d);
    float drop = smoothstep(r, r * 0.55, l);
    // trail of small beads above the drop
    float2 b = float2(f.x, (frac(q.y * 9.0) - 0.5) / 9.0 / 0.28);
    float above = smoothstep(0.0, 0.06, f.y - y) * smoothstep(0.36, 0.20, f.y);
    float bead = smoothstep(0.07, 0.02, length(b) * (0.8 + hash21(float2(floor(q.y * 9.0), col)) * 0.9)) * above;
    float wipe = smoothstep(0.13, 0.04, abs(f.x)) * above * 0.55;
    return float3(d * drop + b * bead * 2.0, max(max(drop, bead), wipe));
}

float3 beads(float2 p)
{
    float2 q = p * 34.0, g = floor(q), h = hash22(g);
    float2 f = frac(q) - 0.5 - (h - 0.5) * 0.6;
    float t = frac(iTime * 0.03 + h.x * 5.0);
    float r = (0.10 + 0.20 * h.y * h.y) * smoothstep(0.0, 0.15, t) * smoothstep(1.0, 0.8, t);
    float s = smoothstep(r, r * 0.5, length(f)) * step(0.45, h.x);
    return float3(f * s, s);
}

float3 scene(float2 uv, float2 px)
{
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - 0.5);
    float3 a = drops(p, 7.0, 1.0), b = drops(p * 1.03 + 0.37, 12.0, 5.0), c = beads(p);
    float water = saturate(a.z + b.z + c.z);
    float2 bend = a.xy * 2.1 + b.xy * 1.5 + c.xy * 1.1;
    float3 col = city(p - bend, 1.0 - water);
    float fog = 0.65 * noise2(p * 2.2 + 4.0) + 0.3 * noise2(p * 5.3);
    col = lerp(col * (0.80 + 0.25 * fog) + float3(0.016, 0.022, 0.036) * fog, col * 1.25, water);
    col += float3(0.75, 0.85, 1.0) * 0.16 * smoothstep(0.05, 0.30, (bend.y - bend.x) * water);      // light from above left
    col *= 1.0 - 0.45 * smoothstep(0.05, 0.32, length(bend)) * water;                               // dark rim
    col *= 1.0 - 0.9 * dot(uv - 0.5, uv - 0.5);
    return pow(filmic(col * 1.5), 0.88);
}
