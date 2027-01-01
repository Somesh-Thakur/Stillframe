// @name   Lava lamp
// @desc   Glossy wax rising, merging and splitting in warm light. Hypnotic and very light.
// @lines  800
// @fps    24
// @param  hot    color #ff4a12     "Wax colour"
// @param  cool   color #ff1f78     "Second colour"
// @param  back   color #1d0b33     "Background"
// @param  speed  float 1.0 0.2 2.5 "Speed"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.5);
    float t = iTime * 0.13 * P_speed;
    float f = 0; float2 g = 0;
    [unroll] for (int i = 0; i < 15; i++)
    {
        float2 h = hash22(float2(i, 2.0)), k = hash22(float2(i, 9.0));
        float2 c = float2((frac(i * 0.618 + 0.3) - 0.5) * aspect * 0.98 + 0.08 * sin(t * 1.1 + i), 0.44 * sin(t * (0.5 + 0.5 * h.y) + i * 2.4));
        float r = 0.055 + 0.085 * k.y * k.y;
        float2 d = p - c;
        d.y *= 1.0 - 0.22 * cos(t * 2.0 + i * 1.7);
        float q = 1.9 * exp(-dot(d, d) / (r * r) * 0.62);        // smooth everywhere, so merging blobs leave no seams
        f += q; g -= 1.24 * q * d / (r * r);
    }
    // pools at the bottom and the top
    float w1 = 0.018 * sin(p.x * 5.0 + t * 3.0) + 0.012 * sin(p.x * 11.0 - t * 4.0);
    float a = 0.0045 / pow(max(0.02, p.y + 0.56 + w1), 2.0), b = 0.0030 / pow(max(0.02, 0.56 - p.y + w1), 2.0);
    f += a + b; g.y += -2.0 * a / max(0.02, p.y + 0.56 + w1) + 2.0 * b / max(0.02, 0.56 - p.y + w1);

    float heat = saturate(0.55 - p.y * 0.9);
    float3 wax = lerp(P_cool, P_hot, heat);
    // background: liquid lit from below
    float3 col = P_back * (0.55 + 1.2 * exp(-(p.y + 0.5) * 2.4)) + P_hot * 0.20 * exp(-(p.y + 0.5) * 3.6);
    col += wax * 0.42 * smoothstep(0.15, 1.0, f) * smoothstep(0.1, 1.0, f);   // glow around the wax

    // turn the field into a rounded surface
    float s = saturate(1.0 - 1.0 / max(f, 1.0001));       // 0 at the edge, 1 deep inside
    float height = sqrt(saturate(1.0 - pow(1.0 - s, 2.0)));
    float3 n = normalize(float3(-g * 0.11, 0.35 + height));
    float3 L = normalize(float3(-0.45, 0.65, 0.62));
    float diff = saturate(dot(n, L));
    float under = saturate(-n.y * 0.7 + 0.3);
    float3 body = wax * (0.34 + 0.60 * diff) + P_hot * under * 0.55 + float3(1.0, 0.75, 0.35) * pow(under, 3.0) * 0.35 * heat;
    body += pow(saturate(dot(reflect(float3(0, 0, -1), n), L)), 60.0) * 0.6;
    body += wax * pow(1.0 - saturate(n.z), 3.0) * 0.5;
    float aa = fwidth(f) + 0.002;
    col = lerp(col, body, smoothstep(1.0 - aa, 1.0 + aa, f));
    col *= 1.0 - 0.55 * pow(abs(uv.x - 0.5) * 2.0, 3.0);
    return pow(filmic(col * 1.15), 0.9);
}
