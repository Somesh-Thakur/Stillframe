// @name   Deep space
// @desc   Drifting through a glowing nebula. Your mouse shifts the view.
// @mouse
// @lines  800
// @fps    12
// @param  gas    color #e0467c     "Nebula colour"
// @param  gas2   color #2f7bff     "Second colour"
// @param  dens   float 1.0 0.2 1.6 "Nebula"
// @param  speed  float 1.0 0.0 3.0 "Drift"

float3 starLayer(float2 p, float scale, float rare, float bright)
{
    float2 g = floor(p * scale), f = frac(p * scale) - 0.5;
    float2 h = hash22(g + scale);
    float2 d = f - (h - 0.5) * 0.6;
    float r = length(d), m = frac(h.x * 91.7);
    float on = step(rare, h.y);
    float core = smoothstep(0.10 + 0.05 * m, 0.0, r);
    float spikes = m > 0.82 ? exp(-abs(d.x) * 60.0) * exp(-abs(d.y) * 9.0) + exp(-abs(d.y) * 60.0) * exp(-abs(d.x) * 9.0) : 0.0;
    float tw = 0.8 + 0.2 * sin(iTime * (1.0 + 2.0 * m) + h.x * 70.0);
    float3 tint = lerp(float3(1.0, 0.72, 0.5), float3(0.6, 0.78, 1.0), frac(h.y * 37.0));
    return on * bright * tw * lerp(tint, 1.0, 0.4) * (core * (0.3 + m * m * 1.5) + spikes * 0.55 * smoothstep(0.5, 0.25, max(abs(f.x), abs(f.y))) + exp(-r * 14.0) * 0.10 * m);
}

float3 scene(float2 uv, float2 px)
{
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - 0.5);
    float t = iTime * 0.006 * P_speed;
    float2 look = (iMouse.xy - 0.5) * iMouse.z;
    float2 s = p + float2(t, t * 0.35);

    // gas: noise bent by noise, with dark dust in front
    float2 q = (s + look * 0.05) * 1.7 + 3.0;
    float2 w = float2(fbm(q + iTime * 0.004), fbm(q + float2(5.2, 1.3)));
    float n = fbm(q + 2.4 * w);
    float2 w2 = float2(n, w.x);
    float dust = fbm(q * 1.9 + w2 * 2.2 + 8.0);
    float body = smoothstep(0.30, 0.80, n) * smoothstep(1.35, 0.1, length(p - float2(0.15, 0.02)) * 1.15);
    float3 gas = lerp(P_gas2, P_gas, smoothstep(0.36, 0.66, w.x + (w.y - 0.5) * 0.5));
    float3 col = float3(0.006, 0.008, 0.020) + P_gas2 * 0.035 * w.y;
    col += gas * body * (0.25 + 0.85 * pow(saturate(n * 1.25), 3.0)) * P_dens;
    col += lerp(P_gas, float3(1.0, 0.82, 0.6), 0.65) * pow(saturate(body * n * 1.55), 3.5) * 0.55 * P_dens;   // hot core
    float dark = smoothstep(0.50, 0.72, dust) * saturate(body * 2.0 + 0.25);
    col *= 1.0 - 0.82 * dark;

    float veil = 1.0 - 0.75 * dark;
    col += starLayer(s + look * 0.02, 60.0, 0.80, 0.55) * veil;
    col += starLayer(s * 1.02 + look * 0.05, 24.0, 0.86, 0.9) * veil;
    col += starLayer(s * 1.06 + look * 0.10, 8.0, 0.88, 1.4);
    return pow(filmic(col * 1.15), 0.85);
}
