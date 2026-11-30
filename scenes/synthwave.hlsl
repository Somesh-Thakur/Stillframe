// @name   Synthwave
// @desc   A neon sun over an endless grid. The beat drives the glow.
// @audio
// @param  sun    color #ff5f8f     "Sun colour"
// @param  grid   color #6f5cff     "Grid colour"
// @param  speed  float 1.0 0.0 3.0 "Grid speed"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.42);
    float3 col = lerp(float3(0.06, 0.01, 0.12), float3(0.20, 0.03, 0.22), saturate(uv.y * 1.5 - 0.4));

    // sun
    float2 sp = p - float2(0.0, 0.17);
    float r = length(sp);
    float sunR = 0.22 + iBass * 0.015;
    float stripes = step(0.0, sin((sp.y + iTime * 0.02) * 90.0) + 0.6 + sp.y * 7.0);
    float sun = smoothstep(sunR, sunR - 0.004, r) * (sp.y > -0.02 ? 1.0 : stripes);
    float3 sunCol = lerp(P_sun, float3(1.0, 0.85, 0.35), saturate(sp.y * 3.0 + 0.5));
    col = lerp(col, sunCol, sun);
    col += P_sun * exp(-r * 6.0) * (0.35 + iBass * 0.6);

    // mountains
    float m = 0.02 + 0.06 * fbm(float2(p.x * 3.0, 1.0)) - abs(p.x) * 0.02;
    if (p.y < m && p.y > 0.0) col = lerp(float3(0.05, 0.0, 0.08), col, 0.15);

    // grid
    if (p.y < 0.0)
    {
        float z = 0.25 / (-p.y + 0.002);
        float2 gp = float2(p.x * z, z + iTime * P_speed * 2.0);
        float2 gl = abs(frac(gp) - 0.5) / fwidth(gp);
        float gridLine = 1.0 - saturate(min(gl.x, gl.y));
        float fade = saturate(1.0 - z / 40.0);
        col = float3(0.03, 0.0, 0.06) + P_grid * gridLine * fade * (1.2 + iLevel);
        col += P_sun * 0.25 * exp(p.y * 25.0);
    }
    return col;
}
