// @name   Pulse ring
// @desc   A glowing ring that dances to whatever is playing on your PC.
// @audio
// @param  inner  color #47e6ff     "Inner colour"
// @param  outer  color #b45cff     "Outer colour"
// @param  size   float 1.0 0.5 1.6 "Size"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5) / P_size;
    float r = length(p);
    float a = atan2(p.y, p.x) / (2.0 * PI) + 0.5;           // 0..1 around the ring

    // mirror the 16 bands around the circle, smooth between neighbours
    float m = abs(frac(a * 2.0) * 2.0 - 1.0) * 15.0;
    int i0 = (int)floor(m);
    float v = lerp(audio(i0), audio(i0 + 1), frac(m));

    float base = 0.22;
    float edge = base + 0.02 + v * 0.16;
    float ring = smoothstep(0.006, 0.0, abs(r - edge));
    float bars = smoothstep(edge, base, r) * step(base, r) * (0.5 + 0.5 * step(0.5, frac(a * 128.0)));
    float3 c = lerp(P_inner, P_outer, saturate((r - base) / 0.2));

    float3 col = float3(0.01, 0.01, 0.025);
    col += c * bars * 0.9;
    col += c * ring * 1.5;
    col += c * exp(-abs(r - edge) * 18.0) * (0.25 + iLevel);
    col += P_inner * exp(-r * 9.0) * iBass * 0.8;           // core flashes on the bass
    return col;
}
