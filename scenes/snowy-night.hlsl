// @name   Snowy night
// @desc   Snow falling on a quiet pine valley, with a light on in the cabin.
// @lines  680
// @fps    20
// @param  night  color #24477f     "Night colour"
// @param  lamp   color #ffb04d     "Window light"
// @param  snow   float 1.0 0.1 1.5 "Snowfall"
// @param  wind   float 0.4 0.0 2.0 "Wind"

// A pine in its own space: x around 0, y 0..1. Returns coverage; snow on the branches in `white`.
float pine(float2 q, float seed, float soft, out float white)
{
    float tiers = 7.0, y = q.y * tiers, f = frac(y), i = floor(y);
    float w = (1.0 - q.y) * 0.235 * (1.15 - 0.62 * f) + 0.008;
    w += (noise2(float2(q.y * 46.0, seed + sign(q.x) * 3.0)) - 0.5) * 0.045 * (1.0 - q.y);
    float droop = abs(q.x) * 0.35;
    float s = smoothstep(w + soft, w - soft, abs(q.x)) * step(0.0, q.y) * smoothstep(1.0, 0.985, q.y);
    white = s * smoothstep(0.35, 0.80, frac((q.y + droop * 0.16) * tiers) + 0.30 * (noise2(q * 60.0 + seed) - 0.5));
    return max(s, smoothstep(0.016 + soft, 0.016 - soft, abs(q.x)) * step(-0.12, q.y) * step(q.y, 0.05));
}

void over(inout float4 under, float3 c, float a) { under = lerp(under, float4(c, 1), a); }

float3 scene(float2 uv, float2 px)
{
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y);
    float aa = 1.3 / iResolution.y, through = 1;
    float3 rows = 0;
    [loop] for (int i = 4; i >= 0; i--)
    {
        float k = i / 4.0;
        float ground = lerp(0.335, 0.055, k) + lerp(0.05, 0.07, k) * (noise2(float2(p.x * lerp(2.2, 1.1, k) + i * 5.0, i)) - 0.5) * 2.0;
        float tall = lerp(0.085, 0.50, pow(k, 1.25));
        if (uv.y > ground + tall * 1.18 && (i != 2 || abs(p.x + 0.34) > 0.30 || uv.y > 0.62)) continue;             // above every tree of this row
        float4 L = 0;                                                    // this row: colour and how much it covers
        float f = lerp(13.0, 2.5, pow(k, 0.8));
        float3 tree = lerp(P_night * 0.42, float3(0.008, 0.016, 0.034), pow(k, 0.55));
        float3 frost = lerp(P_night * 0.95 + 0.05, float3(0.34, 0.46, 0.68) * 0.62, k);
        [branch] if (uv.y > ground - 0.02 - 0.13 * tall * 1.18 && uv.y < ground + tall * 1.18)
        [unroll] for (int j = 0; j < 2; j++)
        {
            float x = p.x * f + i * 3.7 + j * 0.5;
            float id = floor(x); float2 h = hash22(float2(id, i * 2.0 + j * 50.0));
            float gap = i == 3 ? step(0.34, abs((id + 0.5 - i * 3.7 - j * 0.5) / f + 0.34)) : i == 4 ? step(0.44, abs((id + 0.5 - i * 3.7 - j * 0.5) / f)) : 1.0;     // room for the cabin and the view
            float sway = 0.006 * sin(iTime * (0.6 + 0.4 * h.x) * (0.5 + P_wind) + id) * P_wind;
            float t = tall * (0.62 + 0.55 * h.x);
            float2 q = float2((frac(x) - 0.5 - (h.y - 0.5) * 0.4) / f / t, (uv.y - ground + 0.02) / t);
            q.x += sway * q.y * q.y * 6.0;
            [branch] if (abs(q.x) > 0.34 || q.y > 1.02 || q.y < -0.13 || h.y < 0.22 || gap < 0.5) continue;      // not on this tree
            float white, c = pine(q, h.x * 90.0 + i, aa / t, white);
            over(L, lerp(tree, frost, white * 0.72), c);
        }
        // snow on the ground, bluish in the shade
        float lump = 0;
        [branch] if (uv.y < ground + aa) lump = noise2(float2(p.x * 7.0 + i * 3.0, uv.y * 24.0));
        float3 drift = lerp(P_night * 0.80 + 0.03, float3(0.42, 0.55, 0.80) * 0.60, k * 0.6) * (0.72 + 0.30 * lump + 0.55 * exp(-(ground - uv.y) * 32.0));
        over(L, drift, smoothstep(aa, -aa, uv.y - ground));
        L.rgb += P_night * 0.16 * exp(-abs(uv.y - ground) * 16.0) * (1.0 - k);

        if (i == 2)
        {
            // cabin between the rows, its light on the snow
            float2 c = (p - float2(-0.34, 0.205)) / 0.105;
            float flick = 0.94 + 0.06 * noise2(float2(iTime * 3.0, 1.0));
            L.rgb += P_lamp * flick * (0.42 * exp(-length((c - float2(0.1, 0.1)) * float2(0.62, 0.95)) * 1.25));
            float wall = step(abs(c.x), 0.78) * step(-0.10, c.y) * step(c.y, 0.62);
            float logs = 0.75 + 0.25 * smoothstep(0.0, 0.35, abs(frac(c.y * 8.0) - 0.5));
            over(L, float3(0.060, 0.036, 0.030) * logs, wall);
            float roofY = 1.28 - abs(c.x) * 0.72;
            float roof = step(0.52 - abs(c.x) * 0.02, c.y) * step(c.y, roofY) * step(abs(c.x), 1.0);
            over(L, lerp(float3(0.045, 0.035, 0.05), float3(0.55, 0.66, 0.90) * 0.85, smoothstep(roofY - 0.24, roofY - 0.17, c.y)), roof);
            float chim = step(abs(c.x - 0.45), 0.075) * step(0.8, c.y) * step(c.y, 1.36);
            over(L, float3(0.05, 0.04, 0.05), chim);
            [unroll] for (int w = 0; w < 2; w++)
            {
                float2 q = float2(c.x + (w ? -0.36 : 0.40), c.y - 0.27);
                float pane = step(abs(q.x), 0.165) * step(abs(q.y), 0.145);
                float bars = step(0.016, abs(q.x)) * step(0.016, abs(q.y));
                over(L, lerp(P_lamp * 0.45, P_lamp * 1.9, bars * (0.72 + 0.28 * smoothstep(0.2, -0.1, q.y))) * flick, pane);
            }
            float door = step(abs(c.x + 0.02), 0.11) * step(-0.10, c.y) * step(c.y, 0.38);
            over(L, float3(0.035, 0.020, 0.018), door);
            // smoke
            float2 s = c - float2(0.45, 1.36);
            s.x -= (0.10 + 0.25 * P_wind) * s.y * s.y * 0.35 + 0.16 * (noise2(float2(s.y * 1.6 - iTime * 0.45, 2.0)) - 0.5) * s.y;
            float puff = smoothstep(0.10 + s.y * 0.14, 0.0, abs(s.x)) * smoothstep(0.0, 0.2, s.y) * smoothstep(3.4, 0.6, s.y) * (0.5 + 0.5 * noise2(float2(s.x * 6.0, s.y * 3.0 - iTime * 0.8)));
            over(L, P_night * 0.8 + 0.12, saturate(puff) * 0.45);
        }
        rows += through * L.rgb;
        through *= 1.0 - L.a;
        if (through < 0.01) break;
    }
    float3 col = 0;
    [branch] if (through >= 0.01)
    {
        const float2 M = float2(0.46, 0.80);
        float md = length(p - M);
        col = lerp(P_night * 1.25, P_night * 0.22, smoothstep(0.25, 1.0, uv.y));
        col += float3(0.55, 0.68, 0.95) * (0.34 * exp(-md * 4.2) + 0.9 * smoothstep(0.044, 0.040, md));
        float2 g = floor(p * 75.0), h0 = hash22(g);
        col += step(0.92, h0.y) * smoothstep(0.13, 0.0, length(frac(p * 75.0) - 0.5 - (h0 - 0.5) * 0.6)) * smoothstep(0.55, 0.85, uv.y) * 0.6;
        col = lerp(col, P_night * 0.9 + 0.03, 0.35 * smoothstep(0.45, 0.75, (0.6 * noise2(float2(p.x * 1.3 + iTime * 0.006, uv.y * 3.4)) + 0.36 * noise2(float2(p.x * 2.9 + 7.0 + iTime * 0.01, uv.y * 7.4)))) * smoothstep(0.35, 0.7, uv.y));
    
        // far mountain
        float mt = 0.42 + 0.24 * (fbm(float2(p.x * 1.15 + 3.0, 2.0)) - 0.35) + 0.02 * noise2(float2(p.x * 22.0, 1.0));
        float face = 0;
        [branch] if (uv.y < mt + aa) face = noise2(float2(p.x * 13.0 + uv.y * 17.0, uv.y * 15.0 - p.x * 6.0));
        col = lerp(col, lerp(P_night * 0.62, float3(0.50, 0.63, 0.88) * 0.62, smoothstep(0.42, 0.62, face) * smoothstep(mt - 0.22, mt, uv.y)), smoothstep(aa, -aa, uv.y - mt) * 0.80);
    }
    col = rows + col * through;
    // snow: far flakes small and slow, near ones large and blurred
    float fall = 0;
    [unroll] for (int s = 0; s < 5; s++)
    {
        float scale = 30.0 - s * 5.6;
        float2 q = p * scale;
        q.y += iTime * (1.0 + s * 0.42);
        q.x += iTime * P_wind * (0.35 + 0.12 * s) + 0.5 * sin(iTime * 0.5 + q.y * 0.35 + s);
        float2 c = floor(q), h = hash22(c + s * 23.0);
        float r = 0.05 + 0.08 * h.x, d = length(frac(q) - 0.5 - (h - 0.5) * (0.65 - 0.06 * s)), blur = 0.03 + 0.030 * s;
        fall += step(1.0 - (s > 3 ? 0.10 : 0.20) * P_snow, h.y) * smoothstep(r + blur, r - blur * 0.5, d) * lerp(0.42, 0.62, h.x) * (s > 3 ? 0.5 : 1.0);
    }
    col += float3(0.78, 0.86, 1.0) * fall * 0.75;
    return pow(filmic(col * 0.85), 0.90);
}
