using System.Diagnostics;
using System.Numerics;
using System.Runtime.InteropServices;
using Microsoft.Win32;
using Color = Windows.UI.Color;

namespace Stillframe;

public enum PointerStyle { Solid, Neon, Gradient, Soft, Dark }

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

    static float Arrow(Vector2 p, bool modern) => modern
        ? Poly(p, 4, 3.5f, 10.2f, 24.5f, 14f, 16f, 22.5f, 12.2f) - 0.7f
        : Poly(p, 4, 3, 4, 22.5f, 8.8f, 18.2f, 12, 25.8f, 15.4f, 24.3f, 12.2f, 17, 18.6f, 17);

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
    static float Shape(string role, Vector2 p, bool modern, bool detail)
    {
        if (detail)
            return role != "Hand" ? 99 : Math.Min(Line(p, 14.55f, 15, 14.55f, 19, 0.3f), Math.Min(Line(p, 18.6f, 16, 18.6f, 19, 0.3f), Line(p, 22.3f, 17, 22.3f, 19.5f, 0.3f)));
        return role switch
        {
            "Hand" => Hand(p),
            "Arrow" or "AppStarting" => Arrow(p, modern),
            "Help" => Math.Min(Arrow(p, modern), Math.Min(Line(p, 25, 20.4f, 25, 20.4f, 1.3f),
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

    static (float x, float y) HotSpot(string role, bool modern) => role switch
    {
        "Arrow" or "AppStarting" or "Help" => modern ? (3.6f, 3) : (4, 3),
        "Hand" => (12.5f, 3.4f),
        "NWPen" => (4, 4),
        "UpArrow" => (16, 4),
        _ => (16, 16),
    };

    // ------------------------------------------------------------ painting
    static Vector4 V(Color c) => new(c.R / 255f, c.G / 255f, c.B / 255f, 1);
    static Vector4 Rgb(float r, float g, float b) => new(r, g, b, 1);

    /// One picture as straight-alpha BGRA, top row first.
    public static byte[] Render(string role, PointerStyle style, Color color, int size, int frame = 0)
    {
        Vector4 main = V(color), white = Rgb(1, 1, 1), ink = Rgb(0.07f, 0.07f, 0.1f);
        bool modern = style is PointerStyle.Neon or PointerStyle.Soft or PointerStyle.Gradient;
        var (fill, edge) = style switch
        {
            PointerStyle.Neon => (ink, Vector4.Lerp(main, white, 0.15f)),
            PointerStyle.Soft => (white, main),
            PointerStyle.Dark => (ink, white),
            _ => (main, white),
        };
        float unit = 32f / size;
        // Lines at least a pixel wide at every size; text and crosshair stay slim.
        float border = Math.Max(unit, role is "IBeam" or "Crosshair" ? 0.9f : style is PointerStyle.Neon or PointerStyle.Soft ? 1.35f : 1.1f);
        var (cx, cy, radius) = role == "Wait" ? (16f, 16f, 9f) : (24f, 23f, 4.6f);
        bool spins = role is "Wait" or "AppStarting";
        var px = new byte[size * size * 4];
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                var p = new Vector2((x + 0.5f) * unit, (y + 0.5f) * unit);
                float Cover(float d) => Math.Clamp(0.5f - d / unit, 0, 1);
                var c = Vector4.Zero;   // premultiplied
                void Over(Vector4 top, float a) { a *= top.W; c = new Vector4(top.X, top.Y, top.Z, 1) * a + c * (1 - a); }

                float body = Shape(role, p, modern, false);
                if (spins) body = Math.Min(body, 99);
                float ring = spins ? Ring(p, cx, cy, radius, radius * 0.17f) : 99, all = Math.Min(body, ring);

                float fade = Math.Clamp(Math.Min(Math.Min(p.X, p.Y), Math.Min(32 - p.X, 32 - p.Y)) / 2.5f, 0, 1);   // no cut-off glow at the picture's edge
                if (style == PointerStyle.Neon) Over(main, fade * 0.55f * MathF.Exp(-Math.Max(0, all - border) * 0.75f) * Cover(all - border - 5));
                else Over(Rgb(0, 0, 0), fade * 0.28f * Math.Clamp(1 - (Math.Min(Shape(role, p - new Vector2(0.6f, 1), modern, false), ring) - border) / 2.2f, 0, 1));

                if (body < 50)
                {
                    Over(edge, Cover(body - border));
                    var f = style == PointerStyle.Gradient ? Vector4.Lerp(Vector4.Lerp(main, white, 0.45f), Vector4.Lerp(main, Rgb(0.1f, 0, 0.25f), 0.45f), Math.Clamp((p.Y - 4) / 20, 0, 1)) : fill;
                    Over(f, Cover(body));
                    Over(edge, 0.8f * Cover(Shape(role, p, modern, true)));
                }
                if (spins)
                {
                    Over(ink, 0.55f * Cover(ring - border * 0.6f));
                    float a = MathF.Atan2(p.Y - cy, p.X - cx) / MathF.Tau - (float)frame / Frames;
                    a -= MathF.Floor(a);
                    Over(style == PointerStyle.Dark ? white : Vector4.Lerp(main, white, 0.2f), Cover(ring) * Math.Clamp(a * 1.25f, 0.08f, 1));   // a comet tail
                }
                int i = (y * size + x) * 4;
                if (c.W <= 0) continue;
                px[i] = (byte)(Math.Clamp(c.Z / c.W, 0, 1) * 255 + 0.5f); px[i + 1] = (byte)(Math.Clamp(c.Y / c.W, 0, 1) * 255 + 0.5f);
                px[i + 2] = (byte)(Math.Clamp(c.X / c.W, 0, 1) * 255 + 0.5f); px[i + 3] = (byte)(Math.Clamp(c.W, 0, 1) * 255 + 0.5f);
            }
        return px;
    }

    // ------------------------------------------------------------ file formats
    static byte[] Cur(string role, PointerStyle style, Color color, int frame, int[] sizes)
    {
        bool modern = style is PointerStyle.Neon or PointerStyle.Soft or PointerStyle.Gradient;
        var (hx, hy) = HotSpot(role, modern);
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
