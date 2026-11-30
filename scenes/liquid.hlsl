// @name   Liquid
// @desc   Slow, calm colour flowing like ink in water.
// @param  a      color #3a1c71     "Colour 1"
// @param  b      color #d76d77     "Colour 2"
// @param  c      color #ffaf7b     "Colour 3"
// @param  flow   float 1.0 0.1 3.0 "Flow"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2(uv.x * aspect, uv.y) * 1.6;
    float t = iTime * 0.04 * P_flow;
    float2 q = float2(fbm(p + t), fbm(p + float2(5.2, 1.3) - t));
    float2 r = float2(fbm(p + 3.0 * q + float2(1.7, 9.2) + t * 1.5), fbm(p + 3.0 * q + float2(8.3, 2.8) - t));
    float v = fbm(p + 3.5 * r);
    float3 col = lerp(P_a, P_b, saturate(v * 1.6));
    col = lerp(col, P_c, saturate(length(r) * 0.9 - 0.2));
    col *= 0.75 + 0.35 * v;
    return col;
}
