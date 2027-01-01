// @name   Dusk ocean
// @desc   The last light of the day on a calm sea, with slow clouds and a glittering path to the sun.
// @lines  800
// @fps    20
// @param  sky    color #ff8a4c     "Sky colour"
// @param  sea    color #123a5c     "Sea colour"
// @param  waves  float 1.0 0.2 2.5 "Wave speed"
// @param  cloud  float 1.0 0.0 1.6 "Clouds"

static const float2 SUN = float2(0.28, 0.055);

float3 skyColor(float2 p, bool detail)
{
    float y = max(p.y, 0.0);
    float3 c = lerp(P_sky * float3(1.0, 0.78, 0.62), float3(0.42, 0.24, 0.42), smoothstep(0.0, 0.26, y));
    c = lerp(c, float3(0.07, 0.10, 0.26), smoothstep(0.14, 0.62, y));
    float d = length(p - SUN);
    c += P_sky * exp(-d * 4.5) * 0.55 + float3(1.0, 0.65, 0.35) * exp(-d * 15.0) * 0.7;
    if (detail)
    {
        // flat cloud layer seen in perspective, lit from below by the sun
        float2 q = float2(p.x, 0.32) / (y + 0.10) * float2(0.55, 1.3) + float2(iTime * 0.006, 0);
        float n = fbm(q + 0.6 * noise2(q * 1.7));
        float body = smoothstep(0.44, 0.78, n) * P_cloud;
        float edge = smoothstep(0.42, 0.52, n) * (1.0 - smoothstep(0.52, 0.72, n));
        float3 lit = lerp(float3(0.28, 0.14, 0.26), P_sky * 0.9, exp(-y * 4.0));
        c = lerp(c, lit, saturate(body) * 0.75 * smoothstep(0.0, 0.07, y));
        c += P_sky * edge * 0.5 * exp(-d * 2.2) * saturate(P_cloud);
    }
    return c + float3(6.0, 4.2, 2.4) * smoothstep(0.036, 0.033, d);
}

float swell(float2 q, float t)
{
    float h = 0.55 * noise2(q * float2(0.5, 0.9) + float2(t * 0.35, t * 0.5));
    h += 0.28 * noise2(q * float2(1.3, 2.1) + float2(-t * 0.5, t * 0.8));
    h += 0.14 * noise2(q * 3.9 + float2(t * 0.9, -t * 0.6));
    return h + 0.07 * noise2(q * 8.3 + float2(-t, t * 1.3));
}

float3 scene(float2 uv, float2 px)
{
    const float H = 0.44;
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - H);
    if (p.y >= 0) return pow(filmic(skyColor(p, true) * 0.95), 0.92);

    float d = -p.y, z = 0.55 / (d + 0.006), t = iTime * P_waves * 0.8;
    float2 q = float2(p.x * z, z) * 4.6;
    float e = 0.05 + z * 0.025;                       // wider steps far away: no shimmer on the horizon
    float h = swell(q, t);
    float2 n = float2(swell(q + float2(e, 0), t) - h, swell(q + float2(0, e), t) - h) / e;
    float calm = 1.0 / (1.0 + z * 0.14);
    n *= calm;
    float2 r = float2(p.x + n.x * 0.24, abs(d * 0.9 + n.y * 0.16) + 0.004);
    float fresnel = lerp(0.95, 0.22, saturate(d * 2.0)) * saturate(1.0 - n.y * 0.5);
    float3 mirror = min(skyColor(r, false), 3.0);
    float3 deep = P_sea * lerp(0.9, 0.35, saturate(d * 2.2)) + P_sky * 0.05 * saturate(h * 1.6 - 0.6);
    float3 col = lerp(deep, mirror * 0.85, fresnel);
    // broken sunlight on the wave tops
    float path = exp(-abs(p.x - SUN.x - n.x * 0.12) * (7.0 - d * 7.0));
    col += float3(1.0, 0.62, 0.32) * path * pow(saturate(0.5 + n.y * 0.9 + n.x * 0.35), 7.0) * 1.3 * (1.0 - 1.6 * d);
    col = lerp(col, skyColor(float2(p.x, 0.004), false) * 0.8, exp(-d * 55.0) * 0.65);   // haze on the horizon
    return pow(filmic(col * 0.95), 0.92);
}
