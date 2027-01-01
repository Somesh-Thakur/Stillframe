using System.Diagnostics;
using System.Numerics;
using System.Runtime.InteropServices;
using Microsoft.Win32;
using Color = Windows.UI.Color;

namespace Stillframe;

public enum PointerStyle { Glass, Chrome, Pearl, Clay, Neon, Pixel, Solid, Dark }

/// Draws mouse pointers and hands them to Windows as ordinary .cur/.ani files. Windows shows them by
/// itself from then on, so they cost nothing. The player undoes it (--restore-pointers, --cleanup).
public static class Pointers
{
    const string Key = @"Control Panel\Cursors";
    const string Backup = @"Software\Stillframe\PointerBackup";   // same layout as RestoreBackup in Stillframe.cpp
    static readonly int[] Sizes = { 32, 48, 64, 96, 128 };        // Windows picks the one for your pointer size and scaling
    const int Frames = 20;

    /// Registry names. Keep in step with kPointerSpots in Stillframe.cpp, or a role isn't restored.
    public static readonly string[] Roles =
        { "Arrow", "Help", "AppStarting", "Wait", "Crosshair", "IBeam", "NWPen", "No", "SizeNS", "SizeWE", "SizeNWSE", "SizeNESW", "SizeAll", "UpArrow", "Hand" };

    static string Folder => Path.Combine(Store.Instance.DataDir, "pointers");

    [DllImport("user32.dll")] static extern bool SystemParametersInfoW(uint action, uint p, IntPtr v, uint flags);

    public static bool InUse
    {
        get { using var k = Registry.CurrentUser.OpenSubKey(Key); return (k?.GetValue("") as string)?.StartsWith("Stillframe") == true; }
    }

    public static void Apply(PointerStyle style, Color color)
    {
        // A new folder each time: Windows may still be reading the old files.
        var dir = Path.Combine(Folder, DateTime.Now.Ticks.ToString("x"));
        Directory.CreateDirectory(dir);
        var files = new Dictionary<string, string>();
        Parallel.ForEach(Roles, role =>
        {
            bool moving = role is "Wait" or "AppStarting";
            var file = Path.Combine(dir, role + (moving ? ".ani" : ".cur"));
            File.WriteAllBytes(file, moving ? Ani(role, style, color) : Cur(role, style, color, 0, Sizes));
            lock (files) files[role] = file;
        });
        Use(files, "Stillframe " + style);
        foreach (var old in Directory.GetDirectories(Folder)) if (old != dir) try { Directory.Delete(old, true); } catch (IOException) { }
    }

    /// Your own .cur or .ani for one role; the others stay as they are.
    public static void ApplyFile(string role, string path)
    {
        Directory.CreateDirectory(Folder);
        var copy = Path.Combine(Folder, role + "-" + DateTime.Now.Ticks.ToString("x") + Path.GetExtension(path).ToLowerInvariant());
        File.Copy(path, copy);
        Use(new() { [role] = copy }, "Stillframe custom");
    }

    public static void Restore() => Process.Start(new ProcessStartInfo(Store.Instance.PlayerExe, "--restore-pointers") { UseShellExecute = true })?.WaitForExit(5000);

    static void Use(Dictionary<string, string> files, string name)
    {
        using var k = Registry.CurrentUser.CreateSubKey(Key);
        if (!InUse)   // remember what you had, once
        {
            Registry.CurrentUser.DeleteSubKeyTree(Backup, false);
            using var b = Registry.CurrentUser.CreateSubKey(Backup);
            foreach (var n in Roles.Append("").Append("Scheme Source"))
                if (k.GetValue(n, null, RegistryValueOptions.DoNotExpandEnvironmentNames) is { } v) b.SetValue(n.Length == 0 ? "~default" : n, v, k.GetValueKind(n));
            b.SetValue("~saved", 1, RegistryValueKind.DWord);
        }
        foreach (var (role, file) in files) k.SetValue(role, file, RegistryValueKind.ExpandString);
        k.SetValue("", name);
        k.SetValue("Scheme Source", 0, RegistryValueKind.DWord);
        SystemParametersInfoW(0x57 /* SPI_SETCURSORS */, 0, IntPtr.Zero, 2 /* SPIF_SENDCHANGE */);
    }

    // ------------------------------------------------------------ shapes, on a 32 x 32 grid (y down), as distances in grid units
    static float Line(Vector2 p, float ax, float ay, float bx, float by, float r)
    {
        Vector2 a = new(ax, ay), ab = new Vector2(bx, by) - a;
        float t = Math.Clamp(Vector2.Dot(p - a, ab) / Math.Max(1e-6f, ab.LengthSquared()), 0, 1);
        return (p - a - ab * t).Length() - r;
    }

    static float Poly(Vector2 p, params float[] v)
    {
        float d = float.MaxValue; bool inside = false;
        for (int i = 0, j = v.Length - 2; i < v.Length; j = i, i += 2)
        {
            d = Math.Min(d, Line(p, v[j], v[j + 1], v[i], v[i + 1], 0));
            if (v[i + 1] > p.Y != v[j + 1] > p.Y && p.X < (v[j] - v[i]) * (p.Y - v[i + 1]) / (v[j + 1] - v[i + 1]) + v[i]) inside = !inside;
        }
        return inside ? -d : d;
    }

    static float Ring(Vector2 p, float cx, float cy, float radius, float half) => Math.Abs((p - new Vector2(cx, cy)).Length() - radius) - half;

    static Vector2 Turn(Vector2 p, float degrees)
    {
        var (s, c) = MathF.SinCos(degrees * MathF.PI / 180);
        p -= new Vector2(16);
        return new Vector2(c * p.X + s * p.Y, -s * p.X + c * p.Y) + new Vector2(16);
    }

    enum Form { Classic, Sharp, Round }
    static Form FormOf(PointerStyle s) => s switch
    {
        PointerStyle.Glass or PointerStyle.Clay or PointerStyle.Pearl => Form.Round,
        PointerStyle.Neon or PointerStyle.Chrome => Form.Sharp,
        _ => Form.Classic,
    };

    static float Arrow(Vector2 p, Form form) => form switch
    {
        Form.Round => Poly(p, 5.6f, 5.4f, 11.2f, 23.6f, 14.6f, 16.4f, 22f, 12.6f) - 2.1f,
        Form.Sharp => Poly(p, 4, 3.5f, 10.2f, 24.5f, 14f, 16f, 22.5f, 12.2f) - 0.7f,
        _ => Poly(p, 4, 3, 4, 22.5f, 8.8f, 18.2f, 12, 25.8f, 15.4f, 24.3f, 12.2f, 17, 18.6f, 17),
    };

    static float DoubleArrow(Vector2 p) => Math.Min(Line(p, 16, 9, 16, 23, 1.3f), Math.Min(Poly(p, 16, 4, 20.8f, 10, 11.2f, 10), Poly(p, 16, 28, 20.8f, 22, 11.2f, 22)));

    static float Hand(Vector2 p)
    {
        float d = Line(p, 12.5f, 5.5f, 12.5f, 18, 2.1f);
        d = Math.Min(d, Line(p, 16.6f, 13, 16.6f, 19, 2.1f));
        d = Math.Min(d, Line(p, 20.5f, 14, 20.5f, 19, 2f));
        d = Math.Min(d, Line(p, 24.1f, 15.3f, 24.1f, 20, 1.9f));
        d = Math.Min(d, Line(p, 7.2f, 16.2f, 11, 21.5f, 1.9f));
        return Math.Min(d, Poly(p, 12, 17, 24.4f, 17, 24.4f, 22, 22, 26.2f, 14, 26.2f, 10.6f, 21.5f) - 1.6f);
    }

    /// Distance to the pointer's body, or to the thin details drawn on top of it (fingers).
    static float Shape(string role, Vector2 p, Form form, bool detail)
    {
        if (detail)
            return role != "Hand" ? 99 : Math.Min(Line(p, 14.55f, 15, 14.55f, 19, 0.3f), Math.Min(Line(p, 18.6f, 16, 18.6f, 19, 0.3f), Line(p, 22.3f, 17, 22.3f, 19.5f, 0.3f)));
        return role switch
        {
            "Hand" => Hand(p),
            "Arrow" or "AppStarting" => Arrow(p, form),
            "Help" => Math.Min(Arrow(p, form), Math.Min(Line(p, 25, 20.4f, 25, 20.4f, 1.3f),
                      Math.Min(Line(p, 25, 15.8f, 25, 16.2f, 1.1f), Math.Min(Line(p, 25, 15.4f, 27.6f, 12.4f, 1.1f),
                      Math.Max(Ring(p, 25, 10.6f, 3.2f, 1.1f), Math.Min(p.Y - 11.4f, 99)))))),
            "IBeam" => Math.Min(Line(p, 16, 7, 16, 25, 0.75f), Math.Min(Line(p, 13, 6, 19, 6, 0.75f), Line(p, 13, 26, 19, 26, 0.75f))),
            "Crosshair" => Math.Min(Math.Min(Line(p, 16, 5, 16, 13, 0.7f), Line(p, 16, 19, 16, 27, 0.7f)), Math.Min(Math.Min(Line(p, 5, 16, 13, 16, 0.7f), Line(p, 19, 16, 27, 16, 0.7f)), Line(p, 16, 16, 16, 16, 0.7f))),
            "No" => Math.Min(Ring(p, 16, 16, 9, 1.6f), Line(p, 9.8f, 9.8f, 22.2f, 22.2f, 1.5f)),
            "NWPen" => Math.Min(Poly(p, 4, 4, 11, 6.5f, 6.5f, 11), Poly(p, 11, 7.5f, 25.5f, 22, 22, 25.5f, 7.5f, 11) - 0.4f),
            "SizeNS" => DoubleArrow(p),
            "SizeWE" => DoubleArrow(Turn(p, 90)),
            "SizeNESW" => DoubleArrow(Turn(p, 45)),
            "SizeNWSE" => DoubleArrow(Turn(p, -45)),
            "SizeAll" => Math.Min(DoubleArrow(p), DoubleArrow(Turn(p, 90))),
            "UpArrow" => Math.Min(Line(p, 16, 9, 16, 26, 1.5f), Poly(p, 16, 4, 21.5f, 11, 10.5f, 11)),
            _ => 99,   // Wait: only the spinner
        };
    }

    static (float x, float y) HotSpot(string role, Form form) => role switch
    {
        "Arrow" or "AppStarting" or "Help" => form switch { Form.Round => (4, 3.8f), Form.Sharp => (3.6f, 3), _ => (4, 3) },
        "Hand" => (12.5f, 3.4f),
        "NWPen" => (4, 4),
        "UpArrow" => (16, 4),
        _ => (16, 16),
    };

    // ------------------------------------------------------------ painting
    static Vector4 V(Color c) => new(c.R / 255f, c.G / 255f, c.B / 255f, 1);
    static Vector4 Rgb(float r, float g, float b) => new(r, g, b, 1);

    static Vector4 Mix(Vector4 a, Vector4 b, float t) => Vector4.Lerp(a, b, t);
    static float Step(float a, float b, float x) { x = Math.Clamp((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x); }
    static Vector4 Over(Vector4 under, Vector4 top, float a) => new Vector4(top.X, top.Y, top.Z, 1) * a + under * (1 - a);   // premultiplied

    /// One picture as straight-alpha BGRA, top row first.
    public static byte[] Render(string role, PointerStyle style, Color color, int size, int frame = 0)
    {
        // Worked out at several times the size and averaged down, so edges and highlights stay clean.
        int ss = style == PointerStyle.Pixel ? 1 : Math.Max(2, 144 / size), n = size * ss;
        float unit = 32f / n;
        var form = FormOf(style);
        bool spins = role is "Wait" or "AppStarting", solidStyle = style is PointerStyle.Glass or PointerStyle.Chrome or PointerStyle.Pearl or PointerStyle.Clay;
        var (cx, cy, radius) = role == "Wait" ? (16f, 16f, 9f) : (24f, 23f, 4.6f);
        float fat = style == PointerStyle.Pixel && role is "IBeam" or "Crosshair" ? 0.6f : !solidStyle ? 0 : role is "IBeam" or "Crosshair" ? 0.55f : role == "Wait" ? 0.5f : 0;   // thin lines need some body to catch light

        float Body(Vector2 p) => Shape(role, p, form, false) - fat;
        float Spinner(Vector2 p) => spins ? Ring(p, cx, cy, radius, radius * 0.17f) - fat : 99;
        float Tail(Vector2 p)   // a comet tail, brightest at the head
        {
            float a = MathF.Atan2(p.Y - cy, p.X - cx) / MathF.Tau - (float)frame / Frames;
            return Math.Clamp((a - MathF.Floor(a)) * 1.25f, 0.08f, 1);
        }

        var px = new Vector4[n * n];
        float[]? height = solidStyle ? Relief(n, unit, p => Math.Min(Body(p), Spinner(p)), p => Shape(role, p, form, true)) : null;
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
            {
                var p = new Vector2((x + 0.5f) * unit, (y + 0.5f) * unit);
                if (style == PointerStyle.Pixel) p = new Vector2(MathF.Floor(p.X / 2) * 2 + 1, MathF.Floor(p.Y / 2) * 2 + 1);   // 16 x 16 blocks
                float body = Body(p), ring = Spinner(p), tail = spins && ring < body ? Tail(p) : 1;
                float fade = Math.Clamp(Math.Min(Math.Min(p.X, p.Y), Math.Min(32 - p.X, 32 - p.Y)) / 2.5f, 0, 1);   // no cut-off glow at the picture's edge
                float shadow = Math.Min(Body(p - new Vector2(0.7f, 1.2f)), Spinner(p - new Vector2(0.7f, 1.2f)));
                if (height != null)
                {
                    float gx = height[y * n + Math.Min(x + 1, n - 1)] - height[y * n + Math.Max(x - 1, 0)], gy = height[Math.Min(y + 1, n - 1) * n + x] - height[Math.Max(y - 1, 0) * n + x];
                    px[y * n + x] = Material(style, V(color), p, Math.Min(body, ring), shadow, Vector3.Normalize(new Vector3(-gx, -gy, 2 * unit)), unit, fade, tail);
                }
                else px[y * n + x] = Flat(role, style, V(color), p, body, ring, shadow, Shape(role, p, form, true), unit * ss, fade, tail);
            }

        var bytes = new byte[size * size * 4];
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                var c = Vector4.Zero;
                for (int j = 0; j < ss; j++) for (int i = 0; i < ss; i++) c += px[(y * ss + j) * n + x * ss + i];
                c /= ss * ss;
                if (c.W <= 0.002f) continue;
                int at = (y * size + x) * 4;
                byte B(float v) => (byte)(Math.Clamp(v, 0, 1) * 255 + 0.5f);
                bytes[at] = B(c.Z / c.W); bytes[at + 1] = B(c.Y / c.W); bytes[at + 2] = B(c.X / c.W); bytes[at + 3] = B(c.W);
            }
        return bytes;
    }

    /// The pointer as a rounded solid: a height for every point, softened so ridges roll instead of crease.
    static float[] Relief(int n, float unit, Func<Vector2, float> shape, Func<Vector2, float> grooves)
    {
        const float round = 4.2f;
        var h = new float[n * n];
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
            {
                var p = new Vector2((x + 0.5f) * unit, (y + 0.5f) * unit);
                float t = 1 - Math.Clamp(-shape(p) / round, 0, 1), g = Math.Max(0, grooves(p));
                h[y * n + x] = Math.Max(0, round * 0.8f * MathF.Sqrt(1 - t * t) - 0.9f * MathF.Exp(-g * g * 3));
            }
        int r = Math.Max(1, (int)(0.55f / unit));
        for (int pass = 0; pass < 4; pass++)   // box blur, twice each way
        {
            var o = new float[n * n];
            bool across = pass % 2 == 0;
            for (int a = 0; a < n; a++)
            {
                float At(int b) { b = Math.Clamp(b, 0, n - 1); return across ? h[a * n + b] : h[b * n + a]; }
                float sum = 0;
                for (int b = -r; b <= r; b++) sum += At(b);
                for (int b = 0; b < n; b++) { o[across ? a * n + b : b * n + a] = sum / (2 * r + 1); sum += At(b + r + 1) - At(b - r); }
            }
            h = o;
        }
        return h;
    }

    static Vector4 Material(PointerStyle style, Vector4 main, Vector2 p, float d, float shadow, Vector3 normal, float unit, float fade, float tail)
    {
        Vector4 white = Rgb(1, 1, 1), ink = Rgb(0.05f, 0.06f, 0.1f), deep = Mix(main, ink, 0.6f);
        float Cover(float e) => Math.Clamp(0.5f - e / unit, 0, 1);
        float inside = Cover(d), lean = 1 - normal.Z, toLight = -(normal.X + normal.Y) * 0.7071f;   // light comes from the top left
        var c = Vector4.Zero;
        bool glass = style == PointerStyle.Glass;
        // Glass lets light through, so its shadow is tinted and lighter
        c = Over(c, glass ? deep : ink, tail * fade * (glass ? 0.30f : 0.34f) * MathF.Pow(1 - Step(-0.5f, 3.2f, shadow), 1.5f) * (glass ? 1 - 0.75f * inside : 1));
        float shine = Vector3.Dot(normal, Vector3.Normalize(new Vector3(-0.42f, -0.55f, 0.72f)));
        switch (style)
        {
            case PointerStyle.Glass:
            {
                var g = Vector4.Zero;
                g = Over(g, Mix(main, white, 0.45f), 0.24f);                                     // clear middle with a hint of colour
                g = Over(g, Mix(main, ink, 0.45f), 0.80f * Step(0.05f, 0.55f, lean));             // thick glass at the edges is darker
                g = Over(g, Mix(main, white, 0.35f), 0.90f * Step(0.30f, 0.62f, -toLight));       // light that went through lands on the far side
                g = Over(g, white, 0.80f * Step(0.58f, 0.80f, -toLight));
                g = Over(g, white, 0.55f * Step(0.22f, 0.60f, toLight) * Step(-0.2f, -1.6f, d));  // sky on the near side
                g = Over(g, white, 0.97f * Step(0.950f, 0.975f, shine));                          // a window reflected
                float band = (p.X + p.Y) * 0.7071f;                                               // and its frame, a soft streak across the face
                g = Over(g, white, 0.34f * Step(0.5f, 0.15f, lean) * (Cover(MathF.Abs(band - 15.2f) - 1.1f) + 0.7f * Cover(MathF.Abs(band - 17.9f) - 0.45f)));
                g = Over(g, white, 0.90f * Cover(MathF.Abs(d + 0.42f) - 0.24f));                  // bright rim
                c = Over(c, deep, 0.75f * Cover(d - 0.38f) * (1 - inside) * tail);                // hairline, so it shows on white
                c = g * inside * tail + c * (1 - g.W * inside * tail);
                return c;
            }
            case PointerStyle.Chrome:
            {
                // What a mirror sees: bright sky down to a dark horizon, then ground
                float look = -2 * normal.Z * normal.Y + 0.25f * normal.X + (p.Y - 14) * 0.012f;
                Vector4 sky = Mix(Rgb(0.98f, 0.99f, 1), Mix(Rgb(0.55f, 0.62f, 0.72f), main, 0.45f), Step(0.95f, 0.02f, look));
                Vector4 ground = Mix(Rgb(0.07f, 0.08f, 0.11f), Mix(Rgb(0.86f, 0.88f, 0.92f), main, 0.3f), Step(0.0f, 0.85f, -look));
                var m = Mix(ground, sky, Step(-0.05f, 0.05f, look));
                m = Mix(m, white, Step(0.94f, 0.985f, shine));
                c = Over(c, ink, 0.85f * Cover(d - 0.45f) * tail);
                return Over(c, m, inside * tail);
            }
            case PointerStyle.Pearl:
            {
                float t = 0.55f * normal.X - 0.45f * normal.Y + p.Y * 0.022f + p.X * 0.012f + main.X * 0.5f - main.Z * 0.3f;
                float Band(float o) => 0.74f + 0.26f * MathF.Cos(MathF.Tau * (t + o));
                var m = Mix(Rgb(Band(0), Band(0.33f), Band(0.67f)), main, 0.12f);
                m = Mix(m, Mix(m, ink, 0.35f), Step(0.3f, 0.95f, lean) * Step(0.2f, -0.8f, toLight));
                m = Mix(m, white, 0.9f * Step(0.93f, 0.99f, shine));
                c = Over(c, Rgb(0.35f, 0.3f, 0.5f), 0.8f * Cover(d - 0.4f) * tail);
                return Over(c, Mix(m, white, 0.6f * Cover(MathF.Abs(d + 0.35f) - 0.2f)), inside * tail);
            }
            default:   // Clay: soft, matte, like a toy
            {
                float light = 0.5f + 0.5f * toLight / MathF.Max(0.35f, 1);
                var m = Mix(Mix(main, ink, 0.3f), Mix(main, white, 0.4f), Step(0.08f, 0.85f, light));
                m = Mix(m, white, 0.5f * Step(0.82f, 1f, shine));
                c = Over(c, Mix(main, ink, 0.55f), 0.7f * Cover(d - 0.3f) * tail);
                return Over(c, m, inside * tail);
            }
        }
    }

    static Vector4 Flat(string role, PointerStyle style, Vector4 main, Vector2 p, float body, float ring, float shadow, float detail, float unit, float fade, float tail)
    {
        Vector4 white = Rgb(1, 1, 1), ink = Rgb(0.07f, 0.07f, 0.1f), c = Vector4.Zero;
        float Cover(float d) => style == PointerStyle.Pixel ? (d < 0 ? 1 : 0) : Math.Clamp(0.5f - d / unit, 0, 1);
        float all = Math.Min(body, ring);
        if (style == PointerStyle.Neon)   // a bent glass tube: glow on both sides, white-hot middle
        {
            bool thin = role is "IBeam" or "Crosshair" || ring < body;
            float tube = thin ? Math.Abs(all + 0.3f) : Math.Abs(all + 0.2f);
            c = Over(c, ink, 0.28f * Cover(all - (thin ? 1.2f : 0.9f)) * tail);
            c = Over(c, main, fade * 0.75f * MathF.Exp(-Math.Max(0, tube - 0.7f) * 0.85f) * (all < 0 ? 0.75f : 1) * Cover(tube - 6) * tail);
            c = Over(c, main, Cover(tube - 0.95f) * tail);
            c = Over(c, main, 0.8f * Cover(detail) * (body < 0 ? 1 : 0));
            return Over(c, Mix(main, white, 0.85f), Cover(tube - 0.42f) * tail);
        }
        bool pixel = style == PointerStyle.Pixel;
        var (fill, edge) = style == PointerStyle.Dark ? (ink, white) : (main, pixel ? ink : white);
        // Lines at least a pixel wide at every size; text and crosshair stay slim.
        float border = pixel ? 2 : Math.Max(unit, role is "IBeam" or "Crosshair" ? 0.9f : 1.1f);
        if (!pixel) c = Over(c, Rgb(0, 0, 0), fade * 0.28f * Math.Clamp(1 - (shadow - border) / 2.2f, 0, 1) * tail);
        if (body < 50)
        {
            c = Over(c, edge, Cover(body - border));
            c = Over(c, pixel && body > -2 && p.X < 7 ? Mix(main, white, 0.6f) : fill, Cover(body));
            c = Over(c, edge, 0.8f * Cover(detail));
        }
        if (ring < 50)
        {
            c = Over(c, ink, 0.55f * Cover(ring - (pixel ? 0 : border * 0.6f)));
            c = Over(c, style == PointerStyle.Dark ? white : Mix(main, white, 0.2f), Cover(ring) * tail);
        }
        return c;
    }

    // ------------------------------------------------------------ file formats
    static byte[] Cur(string role, PointerStyle style, Color color, int frame, int[] sizes)
    {
        var (hx, hy) = HotSpot(role, FormOf(style));
        var ms = new MemoryStream();
        using var w = new BinaryWriter(ms);
        w.Write((short)0); w.Write((short)2); w.Write((short)sizes.Length);
        int at = 6 + 16 * sizes.Length;
        foreach (var n in sizes)
        {
            int bytes = 40 + n * n * 4 + (n + 31) / 32 * 4 * n;
            w.Write((byte)n); w.Write((byte)n); w.Write((short)0);
            w.Write((short)(hx * n / 32)); w.Write((short)(hy * n / 32));
            w.Write(bytes); w.Write(at);
            at += bytes;
        }
        foreach (var n in sizes)
        {
            var px = Render(role, style, color, n, frame);
            w.Write(40); w.Write(n); w.Write(n * 2); w.Write((short)1); w.Write((short)32);   // BITMAPINFOHEADER: colour + mask
            for (int i = 0; i < 6; i++) w.Write(0);
            for (int y = n - 1; y >= 0; y--) w.Write(px, y * n * 4, n * 4);
            var row = new byte[(n + 31) / 32 * 4];
            for (int y = n - 1; y >= 0; y--)
            {
                Array.Clear(row);
                for (int x = 0; x < n; x++) if (px[(y * n + x) * 4 + 3] == 0) row[x / 8] |= (byte)(0x80 >> (x % 8));
                w.Write(row);
            }
        }
        return ms.ToArray();
    }

    static byte[] Ani(string role, PointerStyle style, Color color)
    {
        var frames = new byte[Frames][];
        Parallel.For(0, Frames, i => frames[i] = Cur(role, style, color, i, Sizes[..4]));
        var ms = new MemoryStream();
        using var w = new BinaryWriter(ms);
        void Tag(string s) => w.Write(System.Text.Encoding.ASCII.GetBytes(s));
        int list = 4 + frames.Sum(f => 8 + f.Length + f.Length % 2);
        Tag("RIFF"); w.Write(4 + 8 + 36 + 8 + list); Tag("ACON");
        Tag("anih"); w.Write(36); w.Write(36); w.Write(Frames); w.Write(Frames);
        for (int i = 0; i < 4; i++) w.Write(0);
        w.Write(3);   // each frame for 3/60 s
        w.Write(1);   // frames are icons
        Tag("LIST"); w.Write(list); Tag("fram");
        foreach (var f in frames) { Tag("icon"); w.Write(f.Length); w.Write(f); if (f.Length % 2 == 1) w.Write((byte)0); }
        return ms.ToArray();
    }
}
