// @name   Pulse ring
// @desc   A ring of light that dances to whatever is playing on your PC.
// @audio
// @lines  720
// @fps    24
// @param  inner  color #35e0ff     "Inner colour"
// @param  outer  color #b04cff     "Outer colour"
// @param  size   float 1.0 0.5 1.6 "Size"

float band(float m) { int i = (int)floor(m); return lerp(audio(i), audio(i + 1), smoothstep(0.0, 1.0, frac(m))); }

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5) / P_size;
    float r = length(p), a = atan2(p.x, p.y) / PI;              // 0 at the top, mirrored left and right
    const float N = 64.0, R = 0.215;

    // slow coloured haze behind, pushed by the bass
    float2 hq = p * 1.6 + float2(iTime * 0.02, -iTime * 0.015);
    float haze = 0.6 * noise2(hq) + 0.36 * noise2(hq * 2.1 + 9.0);
    float3 col = float3(0.010, 0.010, 0.026) + lerp(P_inner, P_outer, saturate(haze * 1.6 - 0.3)) * haze * haze * 0.20 * exp(-r * 1.1) * (0.8 + iBass);

    // rounded bars around the circle
    float cell = (floor(abs(a) * N) + 0.5) / N;
    float v = band(cell * 15.0);
    float ang = (abs(a) - cell) * PI;
    float2 q = float2(sin(ang) * r, cos(ang) * r - R);
    float len = 0.006 + v * 0.17, w = R * PI / N * 0.30;
    float d = length(float2(q.x, q.y - clamp(q.y, 0.0, len))) - w;
    float aa = 1.2 / iResolution.y / P_size;
    float3 c = lerp(P_inner, P_outer, saturate((r - R) / 0.17));
    col += c * smoothstep(aa, -aa, d) * 1.25;
    // the same bars, short and faint, pointing inwards
    float2 k = float2(q.x, q.y + 0.014);
    float d2 = length(float2(k.x, k.y - clamp(k.y, -len * 0.38, 0.0))) - w * 0.8;
    col += P_inner * smoothstep(aa, -aa, d2) * 0.30;

    // soft bloom that follows the music, and a thin bright rim
    float smoothV = band(abs(a) * 15.0);
    float edge = R + smoothV * 0.17;
    col += c * exp(-max(0.0, r - edge) * 11.0) * smoothstep(R - 0.03, R + 0.02, r) * (0.18 + 0.35 * smoothV);
    col += P_inner * exp(-abs(r - (R - 0.008)) * 260.0) * 0.8;
    col += P_inner * exp(-abs(r - R) * 16.0) * (0.10 + 0.30 * iBass);
    // inside: a dark lens with a glow from below
    float in1 = smoothstep(R - 0.010, R - 0.016, r);
    col = lerp(col, col * 0.35 + lerp(P_outer, P_inner, uv.y) * 0.07 * (1.0 + iBass * 2.0) * smoothstep(0.0, R, r), in1 * 0.8);

    // sparks thrown outwards
    [unroll] for (int i = 0; i < 3; i++)
    {
        float t = iTime * (0.05 + 0.02 * i) + i * 0.33, life = frac(t);
        float2 g = float2(a * 46.0 + i * 7.0, 0);
        float2 h = hash22(float2(floor(g.x), floor(t) + i * 31.0));
        float rr = R + 0.02 + life * (0.18 + 0.45 * h.x);
        float2 s = float2((frac(g.x) - 0.5) / 46.0 * PI * r, r - rr);
        col += c * step(0.62, h.y) * exp(-length(s) * 420.0) * (1.0 - life) * (0.5 + iLevel * 2.0);
    }
    return pow(filmic(col * 1.25), 0.9);
}
