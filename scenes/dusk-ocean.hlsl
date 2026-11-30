// @name   Dusk ocean
// @desc   Layered waves rolling under a rising moon.
// @param  sky    color #ff9a6b     "Sky colour"
// @param  sea    color #1b2a52     "Sea colour"
// @param  waves  float 1.0 0.2 2.5 "Wave speed"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float3 col = lerp(P_sky, float3(0.16, 0.10, 0.30), saturate(uv.y * 1.4 - 0.2));

    // moon
    float2 mp = float2((uv.x - 0.72) * aspect, uv.y - 0.72);
    float md = length(mp);
    col = lerp(col, float3(1.0, 0.95, 0.85), smoothstep(0.065, 0.06, md));
    col += float3(1.0, 0.8, 0.6) * exp(-md * 7.0) * 0.25;

    // wave layers, far to near
    [unroll] for (int i = 0; i < 6; i++)
    {
        float fi = i;
        float h = 0.48 - fi * 0.07;
        float x = uv.x * aspect * (1.5 + fi * 0.7);
        float t = iTime * 0.25 * P_waves * (0.6 + fi * 0.25);
        float w = h + 0.015 * (sin(x * 3.0 + t) + 0.6 * sin(x * 7.3 - t * 1.3) + 0.3 * noise2(float2(x * 4.0, t)));
        float3 layer = lerp(P_sea * 1.6, P_sea * 0.35, fi / 5.0);
        float shine = exp(-abs(uv.x - 0.72) * 9.0) * 0.25 * (1.0 - fi / 6.0);
        if (uv.y < w) col = layer + float3(1.0, 0.85, 0.7) * shine * smoothstep(w - 0.02, w, uv.y);
    }
    return col;
}
