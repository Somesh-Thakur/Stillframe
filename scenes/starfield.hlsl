// @name   Warp
// @desc   Flying through stars. Steer with your mouse.
// @mouse
// @param  speed  float 1.0 0.1 3.0 "Speed"
// @param  tint   color #9fc4ff     "Star colour"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 centre = iMouse.z > 0.5 ? lerp(float2(0.5, 0.5), iMouse.xy, 0.35) : float2(0.5, 0.5);
    float2 p = (uv - centre) * float2(aspect, 1.0);
    float3 col = float3(0.0, 0.0, 0.015);
    float t = iTime * 0.12 * P_speed;

    [unroll] for (int layer = 0; layer < 4; layer++)
    {
        float depth = frac(t + layer * 0.25);
        float scale = lerp(14.0, 0.6, depth);
        float fade = smoothstep(0.0, 0.25, depth) * smoothstep(1.0, 0.85, depth);
        float2 q = p * scale + layer * 17.3;
        float2 id = floor(q);
        float2 f = frac(q) - 0.5;
        float h = hash21(id);
        float2 off = float2(hash21(id + 3.1), hash21(id + 7.7)) - 0.5;
        float d = length(f - off * 0.6);
        float star = (0.012 / d) * smoothstep(0.5, 0.1, d) * step(0.55, h) * fade;
        float3 c = lerp(P_tint, float3(1.0, 0.85, 0.7), hash21(id + 1.3));
        col += c * star * 0.6;
    }
    col += float3(0.05, 0.04, 0.12) * (1.0 - length(p) * 0.8);
    return col;
}
