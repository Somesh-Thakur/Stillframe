// @name   Aurora
// @desc   Northern lights over a still night sky. They breathe with your music.
// @audio
// @param  glow   float 1.0 0.3 2.0 "Glow"
// @param  tint   color #5cf2b8     "Aurora colour"
// @param  stars  float 1.0 0.0 2.0 "Stars"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2(uv.x * aspect, uv.y);

    // sky
    float3 col = lerp(float3(0.01, 0.015, 0.04), float3(0.03, 0.06, 0.12), uv.y);

    // stars
    float2 g = floor(px / 3.0);
    float s = hash21(g);
    float tw = 0.6 + 0.4 * sin(iTime * 2.0 + s * 40.0);
    col += step(0.9975, s) * tw * P_stars * smoothstep(0.2, 0.6, uv.y);

    // ribbons
    float pulse = 1.0 + iBass * 0.8;
    [unroll] for (int i = 0; i < 3; i++)
    {
        float fi = i;
        float t = iTime * (0.05 + fi * 0.02);
        float n = fbm(float2(p.x * (1.2 + fi * 0.4) + t * 3.0, fi * 4.0 + t));
        float y = 0.55 + fi * 0.08 + (n - 0.5) * 0.35;
        float d = uv.y - y;
        float band = exp(-abs(d) * (18.0 - fi * 4.0)) * smoothstep(-0.02, 0.25, d + 0.1);
        float curtain = 0.5 + 0.5 * sin(p.x * 30.0 + n * 12.0 + iTime);
        float3 c = lerp(P_tint, float3(0.55, 0.3, 0.95), fi * 0.35 + d * 2.0);
        col += c * band * (0.45 + 0.55 * curtain) * 0.95 * P_glow * pulse;
    }

    // horizon haze
    col += float3(0.05, 0.12, 0.12) * exp(-uv.y * 10.0) * P_glow;
    return col;
}
