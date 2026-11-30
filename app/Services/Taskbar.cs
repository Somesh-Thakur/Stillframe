using System.Runtime.InteropServices;
using System.Text;

namespace Stillframe;

/// The taskbar engine's settings (%LOCALAPPDATA%\Ledge\Ledge.ini) and a way to tell it to reload.
public sealed class TaskbarSettings
{
    public static string Dir => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Ledge");
    public static string IniPath => Path.Combine(Dir, "Ledge.ini");
    public static string NoticePath => Path.Combine(Dir, "notice.txt");

    public string Transparency { get; set; } = "clear";   // clear, tinted, blur, acrylic, opaque
    public string Position { get; set; } = "bottom";      // top, bottom, left, right
    public string TintColor { get; set; } = "#0F172A";
    public int TintAlpha { get; set; } = 60;               // 0-255
    public bool CompactTray { get; set; }
    public string HubPlacement { get; set; } = "opposite"; // opposite, beside_clock
    public bool ClockShowDay { get; set; } = true;

    public static TaskbarSettings Load()
    {
        var t = new TaskbarSettings();
        if (!File.Exists(IniPath)) return t;
        foreach (var raw in File.ReadAllLines(IniPath))
        {
            var line = raw.Trim();
            if (line.Length == 0 || line[0] == '#') continue;
            int eq = line.IndexOf('=');
            if (eq < 0) continue;
            var k = line[..eq].Trim().ToLowerInvariant();
            var v = line[(eq + 1)..].Trim();
            switch (k)
            {
                case "transparency": t.Transparency = v.ToLowerInvariant(); break;
                case "position": t.Position = v.ToLowerInvariant(); break;
                case "tintcolor": t.TintColor = v; break;
                case "tintalpha": if (int.TryParse(v, out var a)) t.TintAlpha = Math.Clamp(a, 0, 255); break;
                case "compact_tray": t.CompactTray = v.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                case "hub_placement": t.HubPlacement = v.ToLowerInvariant(); break;
                case "clock_show_day": t.ClockShowDay = v.Equals("true", StringComparison.OrdinalIgnoreCase); break;
            }
        }
        return t;
    }

    public void Save()
    {
        Directory.CreateDirectory(Dir);
        var sb = new StringBuilder();
        sb.AppendLine("# Taskbar settings, managed by Stillframe");
        sb.AppendLine($"transparency = {Transparency}");
        sb.AppendLine($"position = {Position}");
        sb.AppendLine($"tintcolor = {TintColor}");
        sb.AppendLine($"tintalpha = {TintAlpha}");
        sb.AppendLine($"compact_tray = {(CompactTray ? "true" : "false")}");
        sb.AppendLine($"hub_placement = {HubPlacement}");
        sb.AppendLine($"clock_show_day = {(ClockShowDay ? "true" : "false")}");
        sb.AppendLine("startwithwindows = false");
        File.WriteAllText(IniPath, sb.ToString(), new UTF8Encoding(true));
        Reload();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string? title);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern uint RegisterWindowMessageW(string name);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);

    public static bool EngineRunning => FindWindowW("LedgeMainWnd_v9", null) != IntPtr.Zero;

    public static void Reload()
    {
        var h = FindWindowW("LedgeMainWnd_v9", null);
        if (h != IntPtr.Zero) PostMessageW(h, RegisterWindowMessageW("Ledge.Reload"), IntPtr.Zero, IntPtr.Zero);
    }

    // Icons left (Windows 10 style) or centred: a Windows setting the engine applies on reload.
    public static bool IconsLeft
    {
        get
        {
            using var k = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced");
            return k?.GetValue("TaskbarAl") is int v && v == 0;
        }
        set
        {
            using var k = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced");
            k.SetValue("TaskbarAl", value ? 0 : 1, Microsoft.Win32.RegistryValueKind.DWord);
        }
    }

    public static string? ReadNotice()
    {
        try { return File.Exists(NoticePath) ? File.ReadAllText(NoticePath).Trim() : null; } catch { return null; }
    }
    public static void ClearNotice() { try { File.Delete(NoticePath); } catch { } }
}
