// @name   Night city
// @desc   A neon skyline across the water, with lit windows, drifting haze and passing lights.
// @mouse
// @lines  800
// @fps    15
// @param  neon   color #ff3f8e     "Neon"
// @param  neon2  color #27d3ff     "Second neon"
// @param  haze   float 1.0 0.2 1.8 "Haze"

// The rows of buildings, nearest first. `through` is how much of the sky still shows.
float3 rows(float2 p, float2 look, inout float through)
{
    float3 sum = 0;
    [loop] for (int i = 4; i >= 0; i--)
    {
        float k = i / 4.0;
        // haze in front of this row
        float fog = exp(-max(p.y, 0.0) * 8.5) * (0.45 + 0.55 * noise2(float2(p.x * 2.4 + iTime * 0.02 + i * 4.0, p.y * 5.0)));
        sum += through * lerp(P_neon, P_neon2, 0.5 + 0.5 * sin(p.x * 1.9 + i * 1.3)) * fog * 0.115 * (1.0 - k * 0.7) * P_haze;
        if (p.y > lerp(0.13, 0.05, k) + lerp(0.30, 0.20, k) * 1.25 + 0.14) continue;       // above the tallest mast
        float f = lerp(17.0, 5.6, k);
        float x = (p.x + look.x * 0.02 * (i + 1) + i * 3.17) * f;
        float id = floor(x);
        float2 h = hash22(float2(id, i * 5.0 + 2.0)), h2 = hash22(float2(id, i * 5.0 + 40.0));
        float fx = frac(x);
        float middle = exp(-pow(p.x * 1.1 + 0.1 * sin(i * 2.0), 2.0) * 1.6);
        float top = (lerp(0.13, 0.05, k) + lerp(0.30, 0.20, k) * h.x * h.x * (0.35 + 0.9 * middle) + 0.05 * h.y);
        float inset = h2.x > 0.55 ? step(0.16, fx) * step(fx, 0.84) * 0.03 : 0.0;             // stepped roofs
        float mast = (h2.y > 0.72 ? smoothstep(0.035, 0.0, abs(fx - 0.5)) * 0.055 : 0.0);
        float edge = step(0.03, fx) * step(fx, 0.97);
        float body = step(p.y, top * edge + inset);
        float any = max(body, step(p.y, top + inset + mast) * step(abs(fx - 0.5), 0.035));
        if (h2.y > 0.72) { float2 b = float2((fx - 0.5) / f, p.y - top - inset - mast); sum += through * float3(1.0, 0.12, 0.10) * exp(-length(b) * 190.0) * step(0.5, frac(iTime * 0.5 + h.x)) * 1.2; }
        if (any < 0.5) continue;
        float solid = lerp(0.55, 0.97, k);                                                     // far rows let the glowing sky through
        float3 wall = float3(0.010, 0.011, 0.030) * solid;
        // windows
        float2 cells = float2(lerp(6.0, 17.0, k), lerp(150.0, 92.0, k));
        float2 w = float2(fx * cells.x, p.y * cells.y), wi = floor(w), wf = frac(w);
        float2 wh = hash22(wi + float2(id * 31.0, i * 77.0));
        float floorLit = step(0.72, hash21(float2(wi.y, id + i * 9.0)));
        float lit = step(0.78 - 0.30 * floorLit * h2.y, wh.x);
        lit *= step(0.06, frac(wh.y * 7.0 + iTime * 0.004 * wh.x));                           // now and then one goes dark
        float pane = smoothstep(0.10, 0.24, wf.x) * smoothstep(0.90, 0.76, wf.x) * smoothstep(0.15, 0.32, wf.y) * smoothstep(0.90, 0.72, wf.y);
        float3 tint = wh.y < 0.62 ? float3(1.0, 0.72, 0.38) : wh.y < 0.86 ? float3(0.70, 0.85, 1.0) : lerp(P_neon, P_neon2, step(0.93, wh.y));
        wall += tint * lit * pane * lerp(0.35, 0.70, k) * (0.35 + 0.65 * frac(wh.y * 19.0));
        // neon strips on some corners and roofs
        float strip = h2.x < 0.24 ? exp(-abs(fx - 0.08) * 60.0) : 0.0;
        float roof = h2.y < 0.26 ? exp(-abs(p.y - top + 0.004) * 420.0) : 0.0;
        wall += (h.y < 0.5 ? P_neon : P_neon2) * (strip * 0.8 + roof) * lerp(0.35, 0.95, k);
        sum += through * wall;
        through *= 1.0 - solid;
        if (through < 0.01) break;
    }
    return sum;
}

float3 skyline(float2 p, float2 look)
{
    float through = 1;
    float3 city = rows(p, look, through);
    [branch] if (through < 0.01) return city;
    float3 col = lerp(lerp(P_neon, float3(0.35, 0.16, 0.45), 0.55) * 0.42, float3(0.012, 0.014, 0.050), smoothstep(-0.02, 0.48, p.y));
    col += P_neon2 * 0.10 * exp(-length((p - float2(0.45, 0.06)) * float2(0.9, 2.2)) * 2.4);
    float2 mp = p - float2(-0.52, 0.42) + look * 0.01;
    float md = length(mp);
    col += float3(0.9, 0.85, 1.0) * (smoothstep(0.046, 0.043, md) * (0.55 + 0.25 * noise2(mp * 40.0)) + 0.14 * exp(-md * 9.0));
    float2 g0 = floor(p * 80.0), h0 = hash22(g0);
    col += step(0.94, h0.y) * smoothstep(0.14, 0.0, length(frac(p * 80.0) - 0.5 - (h0 - 0.5) * 0.6)) * smoothstep(0.25, 0.5, p.y) * 0.5;

    col = city + col * through;
    // aircraft crossing
    [unroll] for (int j = 0; j < 4; j++)
    {
        float2 h = hash22(float2(j, 8.0));
        float way = h.x > 0.5 ? 1.0 : -1.0;
        float2 q = p - float2((frac(iTime * (0.010 + 0.012 * h.y) + h.x) * 2.6 - 1.3) * way, 0.17 + 0.20 * h.y);
        float tail = exp(-abs(q.y) * 700.0) * step(0.0, -q.x * way) * exp(-abs(q.x) * 40.0);
        col += (way > 0 ? float3(1.0, 0.30, 0.22) : float3(0.95, 0.95, 1.0)) * (exp(-length(q) * 330.0) + tail * 0.45);
    }
    return col;
}

float3 scene(float2 uv, float2 px)
{
    const float H = 0.27;
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - H);
    float2 look = (iMouse.xy - 0.5) * iMouse.z;
    float3 col;
    if (p.y >= 0) col = skyline(p, look);
    else
    {
        float d = -p.y, z = 1.0 / (d + 0.03);
        float n = noise2(float2(p.x * z * 0.55, z * 3.0 + iTime * 0.5)) + 0.5 * noise2(float2(p.x * z * 1.6, z * 7.0 - iTime * 0.8)) - 0.75;
        float2 q = float2(p.x + n * 0.055 * d * 3.0, d * 1.15 + n * d * 0.55);
        col = skyline(float2(q.x, max(q.y, 0.001)), look) * lerp(0.62, 0.26, saturate(d * 3.2));
        col += lerp(P_neon, P_neon2, 0.5) * 0.10 * exp(-d * 60.0);
        col += float3(0.004, 0.006, 0.016);
    }
    return pow(filmic(col * 1.55), 0.88);
}
