// @name   Firefly forest
// @desc   A misty forest at night, with moonlight between the trees and fireflies that come to your mouse.
// @mouse
// @lines  720
// @fps    20
// @param  glow   color #ffd75e     "Firefly colour"
// @param  mist   color #2f7d78     "Mist colour"
// @param  count  float 1.0 0.3 1.0 "How many"

float3 scene(float2 uv, float2 px)
{
    float aspect = iResolution.x / iResolution.y;
    float2 p = float2((uv.x - 0.5) * aspect, uv.y);
    float2 look = (iMouse.xy - 0.5) * iMouse.z * 0.03;

    // moon behind the trees
    float2 moon = float2(0.22, 0.74) - look * 0.3;
    float md = length(p - moon);
    float3 col = P_mist * (0.10 + 0.42 * exp(-md * 2.3)) + float3(0.55, 0.75, 0.75) * exp(-md * 7.0) * 0.45;
    col += float3(0.9, 1.0, 0.95) * smoothstep(0.050, 0.044, md) * 0.9;

    // tree rows, nearest first: stop as soon as something solid covers the pixel
    float3 wood = 0; float through = 1;
    [loop] for (int i = 5; i >= 0; i--)
    {
        float k = i / 5.0;
        float x = p.x + look.x * (1.0 + i * 1.6) + i * 7.31;
        float f = lerp(9.5, 1.7, k);
        float ground = 0.20 - 0.17 * k + 0.035 * noise2(float2(x * 2.2, i));
        // mist pooled in front of this row
        float fog = exp(-max(0.0, uv.y - ground) * 7.5);
        [branch] if (fog > 0.02)
        {
            float2 fq = float2(x * 1.3 + iTime * 0.02 * (1.0 + i), uv.y * 3.0 - iTime * 0.01);
            fog *= 0.35 + 0.65 * (0.6 * noise2(fq) + 0.38 * noise2(fq * 2.3 + 5.0));
        }
        wood += through * P_mist * fog * 0.20 * (1.0 - k);

        float cell = floor(x * f);
        float2 r = hash22(float2(cell, i * 3.0 + 1.0));
        float wob = (noise2(float2(uv.y * (3.0 + 2.0 * k), cell + i * 9.0)) - 0.5) * 0.10;
        float cx = (frac(x * f) - 0.5 - (r.x - 0.5) * 0.55 + wob + (r.y - 0.5) * 0.25 * (uv.y - 0.4));
        float w = lerp(0.085, 0.13, r.y) * (1.0 - 0.45 * uv.y) + 0.12 * (0.5 + r.y) * exp(-max(0.0, uv.y - ground) * lerp(48.0, 24.0, k));
        float soft = 2.2 * f / iResolution.y;
        float trunk = smoothstep(w + soft, w - soft, abs(cx)) * step(0.16, r.x), canopy = 0, grass = 0, bark = 0;
        [branch] if (uv.y > 0.52)
        {
            float2 lq = float2(x * f * 0.9, uv.y * 5.0 + i * 5.0);
            float leaf = 0.5 * noise2(lq) + 0.27 * noise2(lq * 2.03 + 17.1) + 0.2 * noise2(lq * 5.1 + 3.0);
            canopy = smoothstep(0.44, 0.52, leaf * 0.75 + (uv.y - lerp(0.74, 0.90, k)) * 1.9);
        }
        [branch] if (uv.y < 0.30) grass = 0.02 * k * noise2(float2(x * 70.0, i)) * (0.5 + noise2(float2(x * 9.0, i)));
        float land = smoothstep(0.004, -0.004, uv.y - ground - grass);
        float shape = saturate(max(max(trunk, canopy), land));
        [branch] if (shape > 0.0)
        {
            [branch] if (k < 1.0 && trunk > 0.0) bark = noise2(float2(cx * 55.0, uv.y * 9.0 + cell));
            float3 tone = lerp(P_mist * 0.30, float3(0.003, 0.008, 0.010), pow(k, 0.6));
            tone += P_mist * 0.20 * (1.0 - k) * exp(-md * 2.0);
            tone += float3(0.25, 0.42, 0.40) * trunk * smoothstep(0.1, 0.9, bark) * saturate((moon.x - p.x) * sign(-cx) + 0.1) * 0.10 * (1.0 - k);
            wood += through * tone * shape;
            through *= 1.0 - shape;
            if (through < 0.01) break;
        }
    }
    col = wood + col * through;
    // moonbeams
    float2 b = p - moon;
    float ang = atan2(b.x, -b.y);
    col += P_mist * 0.13 * pow(noise2(float2(ang * 9.0, iTime * 0.06)), 2.0) * exp(-md * 1.1) * step(0.0, -b.y + 0.3);

    // Fireflies, each in its own patch of air, so a pixel only looks at two of them. Near the mouse the air is drawn together.
    float3 light = 0;
    float2 m = p - float2((iMouse.x - 0.5) * aspect, iMouse.y);
    float2 air = p + m * 0.7 * exp(-dot(m, m) * 7.0) * step(0.5, iMouse.z);
    [unroll] for (int j = 0; j < 2; j++)
    {
        float size = j ? 0.235 : 0.150, near = j;
        float2 q = (air + look * (1.0 + 2.0 * j)) / size + j * 0.37, g = floor(q);
        float2 h = hash22(g + j * 31.0), h2 = hash22(g + 7.7 + j * 13.0);
        float height = (g.y + 0.5 - j * 0.37) * size;
        if (h2.y > P_count * 0.62 * smoothstep(0.78, 0.55, height) * step(0.0, height)) continue;
        float t = iTime * (0.16 + 0.16 * h.y) + h.x * 60.0;
        float2 c = 0.5 + 0.17 * float2(sin(t * 1.3) + 0.45 * sin(t * 3.1 + h.y * 9.0), sin(t * 1.9 + h2.x * 7.0) + 0.45 * cos(t * 3.7));
        float2 v = q - g;
        float d = length(v - c) * size, r = lerp(0.0026, 0.0070, near) * (0.7 + 0.6 * h2.x);
        float fade = smoothstep(0.0, 0.16, min(min(v.x, v.y), min(1.0 - v.x, 1.0 - v.y)));      // its glow ends before the next patch
        float blink = pow(0.5 + 0.5 * sin(iTime * (0.6 + h2.x) + h.x * 50.0), 2.0);
        light += P_glow * blink * fade * (smoothstep(r, r * 0.35, d) * (1.4 - near) + exp(-d / r * 0.55) * 0.55 + exp(-d * 30.0) * 0.12);
    }
    col += light;
    col *= 1.0 - 0.45 * dot(uv - 0.5, uv - 0.5) * 2.0;
    return pow(filmic(col * 1.5), 0.86);
}
