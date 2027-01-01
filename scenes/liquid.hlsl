// @name   Silk
// @desc   Slow folds of liquid silk. Move your mouse to stir them.
// @mouse
// @lines  800
// @fps    24
// @param  a      color #1b1464     "Shadow colour"
// @param  b      color #e0457b     "Main colour"
// @param  c      color #ffb36b     "Light colour"
// @param  speed  float 1.0 0.1 3.0 "Speed"

float fold(float2 p, float t, out float2 q)
{
    q = p;
    [unroll] for (int i = 1; i < 6; i++)
    {
        q.x += 0.62 / i * sin(i * 1.35 * q.y + t * (0.9 + 0.13 * i) + i * 1.9);
        q.y += 0.55 / i * cos(i * 1.55 * q.x - t * (0.7 + 0.17 * i) + i * 0.7);
    }
    return 0.5 + 0.25 * sin(q.x * 1.9 + q.y) + 0.25 * sin(q.y * 2.3 - q.x * 0.6);
}

float3 scene(float2 uv, float2 px)
{
    float2 p = float2((uv.x - 0.5) * iResolution.x / iResolution.y, uv.y - 0.5) * 2.1;
    float2 m = float2((iMouse.x - 0.5) * iResolution.x / iResolution.y, iMouse.y - 0.5) * 2.1;
    float2 d = p - m;
    p += d * 0.28 * exp(-dot(d, d) * 2.2) * iMouse.z;
    float t = iTime * 0.10 * P_speed;
    float2 q, q1, q2;
    const float e = 0.008;
    float h = fold(p, t, q), hx = fold(p + float2(e, 0), t, q1), hy = fold(p + float2(0, e), t, q2);
    float3 n = normalize(float3(-(hx - h) / e, -(hy - h) / e, 1.35));
    float3 L = normalize(float3(-0.5, 0.75, 0.75));
    float diff = saturate(dot(n, L));
    float mixv = 0.5 + 0.5 * sin(q.x * 0.8 - q.y * 0.5 + 1.0);
    float3 base = lerp(P_a, P_b, smoothstep(0.12, 0.72, h * 0.75 + mixv * 0.3));
    base = lerp(base, P_c, smoothstep(0.60, 1.05, h * 0.72 + mixv * 0.42));
    float3 col = base * (0.22 + 0.95 * diff);
    float3 r = reflect(float3(0, 0, -1), n);
    col += lerp(P_c, float3(1, 1, 1), 0.45) * pow(saturate(dot(r, L)), 24.0) * 0.42;     // sheen
    col += P_b * pow(1.0 - n.z, 2.5) * 0.45;                                               // light through the edges
    col *= 0.72 + 0.28 * smoothstep(0.0, 0.5, h);
    return pow(filmic(col * 1.2), 0.92);
}
