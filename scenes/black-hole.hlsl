// @name   Black hole
// @desc   Light bending around a black hole and its burning disc. Calculated ray by ray.
// @mouse
// @lines  640
// @fps    20
// @param  hot    color #ffb469     "Disc colour"
// @param  edge   color #ff4a1c     "Outer colour"
// @param  tilt   float 0.16 0.04 0.6 "Tilt"
// @param  speed  float 1.0 0.0 3.0 "Spin"

float3 farStars(float3 d)
{
    float2 s = float2(atan2(d.z, d.x) * 22.0, asin(clamp(d.y, -1.0, 1.0)) * 24.0);
    float3 c = 0;
    [unroll] for (int i = 0; i < 2; i++)
    {
        float2 q = s * (1.0 + i * 1.7) + i * 9.0, g = floor(q), h = hash22(g);
        float r = length(frac(q) - 0.5 - (h - 0.5) * 0.7);
        c += step(0.80, h.y) * smoothstep(0.11, 0.0, r) * (0.2 + h.x * h.x) * lerp(float3(0.7, 0.8, 1.0), float3(1.0, 0.85, 0.7), h.x);
    }
    float n = noise2(s * 0.11 + 5.0) * noise2(s * 0.27);
    return c + float3(0.10, 0.07, 0.16) * n * n * 1.5;
}

float4 disc(float3 h)
{
    float r = length(h.xz);
    float a = atan2(h.z, h.x), t = iTime * 0.5 * P_speed;
    float turn = a + t * 5.2 / pow(r, 1.5) * 2.0;                    // the inside spins faster
    // noise along the ring, without a seam where the angle wraps
    float2 dir = float2(cos(turn), sin(turn));
    float n = noise2(dir * 2.2 + float2(r * 2.6, 0)) * 0.55 + noise2(dir * 5.0 + float2(0, r * 7.0)) * 0.30 + noise2(float2(r * 16.0, dir.x * 1.5)) * 0.35;
    float body = smoothstep(2.9, 3.5, r) * smoothstep(9.2, 4.6, r);
    float heat = saturate((8.6 - r) / 5.6);
    float3 c = lerp(P_edge * 0.75, P_hot * 1.35, heat) + float3(1.0, 0.9, 0.75) * pow(heat, 5.0) * 1.1;
    float dens = body * smoothstep(0.25, 0.95, n + heat * 0.22);
    return float4(c * (0.35 + 2.6 * heat * heat) * (0.4 + n), saturate(dens * 1.15));
}

float3 scene(float2 uv, float2 px)
{
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - 0.5);
    float roll = -0.20;
    p = float2(p.x * cos(roll) - p.y * sin(roll), p.x * sin(roll) + p.y * cos(roll));
    float2 m = (iMouse.xy - 0.5) * iMouse.z;
    float pitch = P_tilt + m.y * 0.10, yaw = m.x * 0.25 + iTime * 0.004;
    const float D = 21.0;
    float3 ro = D * float3(sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch));
    float3 f = -normalize(ro), s = normalize(cross(float3(0, 1, 0), f)), u = cross(f, s);
    float3 v = normalize(f * 1.15 + s * p.x + u * p.y), x = ro;
    float3 hv = cross(x, v); float h2 = dot(hv, hv);
    float3 col = 0; float through = 1, glow = 0;
    bool fell = false;
    // far from the hole light travels straight: skip there first
    x += v * max(0.0, dot(-x, v) - 11.0);
    [loop] for (int i = 0; i < 46; i++)
    {
        float r2 = dot(x, x), r = sqrt(r2);
        if (r < 1.02) { fell = true; break; }
        if (r > 13.0 && dot(x, v) > 0) break;
        float dt = clamp(r * 0.155, 0.08, 1.3);
        v += -1.5 * h2 * x / (r2 * r2 * r) * dt;
        float3 nx = x + v * dt;
        if (x.y * nx.y < 0)
        {
            float3 hit = lerp(x, nx, x.y / (x.y - nx.y));
            float4 dc = disc(hit);
            // the side moving towards you is brighter and bluer
            float3 along = normalize(float3(-hit.z, 0, hit.x));
            float beam = 1.0 + 0.62 * dot(along, normalize(v));
            float3 shifted = dc.rgb * lerp(float3(1.0, 0.86, 0.72), float3(0.95, 1.0, 1.12), saturate(beam * 0.5)) * beam * beam;
            col += through * shifted * dc.a;
            through *= 1.0 - dc.a * 0.82;
        }
        glow += dt * exp(-abs(r - 1.6) * 3.2);
        x = nx;
    }
    if (!fell) col += through * farStars(normalize(v));
    col += P_hot * glow * 0.014;
    col += P_edge * 0.05 * exp(-length(p) * 3.4);
    return pow(filmic(col * 1.05), 0.88);
}
