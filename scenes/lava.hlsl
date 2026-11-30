// @name   Lava lamp
// @desc   Warm blobs rising, merging and splitting. Hypnotic and very light.
// @param  hot    color #ff6a3d     "Blob colour"
// @param  back   color #2a0a3a     "Background"
// @param  speed  float 1.0 0.2 2.5 "Speed"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2(uv.x * aspect, uv.y);
    float t = iTime * 0.15 * P_speed;
    float field = 0;
    [unroll] for (int i = 0; i < 9; i++)
    {
        float fi = i;
        float2 c = float2((0.15 + 0.7 * hash21(float2(fi, 2.0))) * aspect,
                          0.5 + 0.45 * sin(t * (0.6 + hash21(float2(fi, 5.0))) + fi * 1.7));
        c.x += 0.05 * sin(t * 1.3 + fi);
        float r = 0.045 + 0.035 * hash21(float2(fi, 8.0));
        float2 d = p - c;
        field += r * r / dot(d, d);
    }
    float blob = smoothstep(0.95, 1.02, field);
    float rim = smoothstep(0.6, 1.0, field) - blob;
    float3 col = lerp(P_back, P_back * 1.6 + 0.02, uv.y);
    col = lerp(col, P_hot * (0.8 + 0.4 * uv.y), blob);
    col += P_hot * rim * 0.6;
    return col;
}
