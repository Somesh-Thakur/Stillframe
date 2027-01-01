using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Stillframe;

// ---------------------------------------------------------------------------
// Tiny INI reader/writer. The app owns Stillframe.ini; the player reads it.
// ---------------------------------------------------------------------------
public sealed class IniSection
{
    public string Name { get; set; } = "";
    public Dictionary<string, string> Values { get; } = new(StringComparer.OrdinalIgnoreCase);
    public string Get(string key, string def = "") => Values.TryGetValue(key, out var v) ? v : def;
}

public static class Ini
{
    public static List<IniSection> Read(string path)
    {
        var list = new List<IniSection> { new() };
        if (!File.Exists(path)) return list;
        foreach (var raw in ReadAllLinesShared(path))
        {
            var line = raw.Trim();
            if (line.Length == 0 || line[0] == '#' || line[0] == ';') continue;
            if (line[0] == '[' && line[^1] == ']') { list.Add(new IniSection { Name = line[1..^1].Trim() }); continue; }
            int eq = line.IndexOf('=');
            if (eq > 0) list[^1].Values[line[..eq].Trim()] = line[(eq + 1)..].Trim();
        }
        return list;
    }

    static IEnumerable<string> ReadAllLinesShared(string path)
    {
        // The player may be writing at the same moment; retry briefly instead of failing.
        for (int i = 0; ; i++)
        {
            try
            {
                using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                using var sr = new StreamReader(fs, Encoding.UTF8, true);
                var lines = new List<string>();
                string? l;
                while ((l = sr.ReadLine()) != null) lines.Add(l);
                return lines;
            }
            catch (IOException) when (i < 5) { Thread.Sleep(30); }
        }
    }

    public static void Write(string path, IEnumerable<IniSection> sections, string header)
    {
        var sb = new StringBuilder();
        sb.AppendLine(header);
        foreach (var s in sections)
        {
            if (s.Values.Count == 0 && string.IsNullOrEmpty(s.Name)) continue;
            sb.AppendLine();
            if (!string.IsNullOrEmpty(s.Name)) sb.AppendLine($"[{s.Name}]");
            foreach (var kv in s.Values) sb.AppendLine($"{kv.Key} = {kv.Value.ReplaceLineEndings(" ")}");   // a line break would start a new setting
        }
        var tmp = path + ".tmp";
        File.WriteAllText(tmp, sb.ToString(), new UTF8Encoding(true));
        File.Move(tmp, path, true);   // atomic replace: the player never sees half a file
    }
}

public abstract class Observable : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;
    protected bool Set<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return false;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
        return true;
    }
    protected void Raise(string name) => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}

// ---------------------------------------------------------------------------
// Models
// ---------------------------------------------------------------------------
public enum WallKind { Video, Image, Gif, Scene, Web }

public sealed class Wallpaper : Observable
{
    public string Id { get; init; } = "";
    public string Path { get; set; } = "";
    public WallKind Kind { get; set; }
    public long Added { get; set; }
    public int PixelWidth { get; set; }
    public int PixelHeight { get; set; }
    public double DurationSeconds { get; set; }
    public Dictionary<string, string> Params { get; } = new(StringComparer.OrdinalIgnoreCase);   // scene settings
    public string Credit { get; set; } = "";       // e.g. "Video by Jane Doe on Pexels"
    public string CreditUrl { get; set; } = "";
    public string Original { get; set; } = "";     // the full-size video, while Path is its optimized copy
    SceneMeta? _meta;
    public SceneMeta? Meta => Kind == WallKind.Scene ? (_meta ??= SceneMeta.Load(Path)) : null;

    string _title = "";
    public string Title { get => _title; set => Set(ref _title, value); }
    bool _favorite;
    public bool Favorite { get => _favorite; set { if (Set(ref _favorite, value)) Raise(nameof(FavoriteGlyph)); } }
    bool _fill = true;
    public bool Fill { get => _fill; set => Set(ref _fill, value); }
    double _speed = 1, _volume = 0.5, _brightness = 1, _saturation = 1;
    public double Speed { get => _speed; set => Set(ref _speed, value); }
    public double Volume { get => _volume; set => Set(ref _volume, value); }
    public double Brightness { get => _brightness; set => Set(ref _brightness, value); }
    public double Saturation { get => _saturation; set => Set(ref _saturation, value); }

    ImageSource? _thumb;
    public ImageSource? Thumbnail { get => _thumb; set => Set(ref _thumb, value); }

    // Measured by the player while this wallpaper played (null = not measured yet)
    double? _cpu, _gpu;
    public double? Cpu { get => _cpu; set { if (Set(ref _cpu, value)) RaiseCost(); } }
    public double? Gpu { get => _gpu; set { if (Set(ref _gpu, value)) RaiseCost(); } }

    string _usedOn = "";
    public string UsedOn { get => _usedOn; set { if (Set(ref _usedOn, value)) Raise(nameof(UsedOnVisible)); } }
    public Microsoft.UI.Xaml.Visibility UsedOnVisible => string.IsNullOrEmpty(UsedOn) ? Microsoft.UI.Xaml.Visibility.Collapsed : Microsoft.UI.Xaml.Visibility.Visible;

    public string KindText => Kind switch
    {
        WallKind.Image => "Image",
        WallKind.Gif => "GIF",
        WallKind.Web => "Web page",
        WallKind.Scene => Meta is { Audio: true } ? "Scene · reacts to music" : Meta is { Mouse: true } ? "Scene · follows your mouse" : "Scene",
        _ => "Video",
    };
    public string FavoriteGlyph => Favorite ? "" : "";
    public bool Missing => Kind == WallKind.Web ? !(Path.StartsWith("http", StringComparison.OrdinalIgnoreCase) || File.Exists(Path)) : !File.Exists(Path);

    public string Details
    {
        get
        {
            var parts = new List<string> { KindText };
            if (PixelWidth > 0) parts.Add($"{PixelWidth} × {PixelHeight}");
            if (DurationSeconds > 0) parts.Add(TimeSpan.FromSeconds(DurationSeconds).ToString(DurationSeconds >= 3600 ? @"h\:mm\:ss" : @"m\:ss"));
            if (Missing) parts.Add("File missing");
            return string.Join("  ·  ", parts);
        }
    }

    // Cost rating shown on tiles and in the details pane
    public string CostLabel => Kind == WallKind.Image ? "No cost" : Cpu is null ? "Not measured" : Rating switch { 0 => "Light", 1 => "Medium", _ => "Heavy" };
    public int Rating => Kind == WallKind.Image ? 0 : Cpu is null ? -1 : (Gpu > 20 || Cpu > 6) ? 2 : (Gpu > 8 || Cpu > 2) ? 1 : 0;
    public SolidColorBrush CostBrush => new(Rating switch
    {
        0 => Windows.UI.Color.FromArgb(255, 108, 203, 95),
        1 => Windows.UI.Color.FromArgb(255, 252, 225, 0),
        2 => Windows.UI.Color.FromArgb(255, 255, 153, 164),
        _ => Windows.UI.Color.FromArgb(255, 160, 160, 160),
    });
    void RaiseCost() { Raise(nameof(CostLabel)); Raise(nameof(Rating)); Raise(nameof(CostBrush)); }
    public void RefreshDetails() { Raise(nameof(Details)); Raise(nameof(CostLabel)); Raise(nameof(CostBrush)); }
}

public sealed class ScreenInfo
{
    public string Id { get; init; } = "";
    public int Number { get; init; }
    public bool Primary { get; init; }
    public int Width { get; init; }
    public int Height { get; init; }
    public int Left { get; init; }
    public int Top { get; init; }
    public string WallpaperId { get; set; } = "";
    public string State { get; set; } = "off";
    public string Label => $"Screen {Number}{(Primary ? " (main)" : "")}";
}

public sealed class PlaylistEntry : Observable
{
    public Wallpaper Wallpaper { get; init; } = null!;
    TimeSpan _start;
    public TimeSpan Start { get => _start; set => Set(ref _start, value); }
}

public sealed class Playlist : Observable
{
    public string Id { get; init; } = "";
    string _name = "";
    public string Name { get => _name; set => Set(ref _name, value); }
    bool _timeOfDay;
    public bool TimeOfDay { get => _timeOfDay; set => Set(ref _timeOfDay, value); }
    double _interval = 30;
    public double IntervalMinutes { get => _interval; set => Set(ref _interval, value); }
    bool _shuffle;
    public bool Shuffle { get => _shuffle; set => Set(ref _shuffle, value); }
    public System.Collections.ObjectModel.ObservableCollection<PlaylistEntry> Entries { get; } = new();
    public string Summary => $"{Entries.Count} wallpaper{(Entries.Count == 1 ? "" : "s")}  ·  " +
        (TimeOfDay ? "by time of day" : $"every {IntervalMinutes:0} min{(Shuffle ? ", shuffled" : "")}");
    public void RefreshSummary() => Raise(nameof(Summary));
}

public sealed class Rule : Observable
{
    string _exe = "";
    public string Exe { get => _exe; set => Set(ref _exe, value); }
    int _action;   // 0 unload, 1 pause, 2 switch wallpaper
    public int Action { get => _action; set { if (Set(ref _action, value)) Raise(nameof(WallpaperPickerVisible)); } }
    Wallpaper? _wallpaper;
    public Wallpaper? Wallpaper { get => _wallpaper; set => Set(ref _wallpaper, value); }
    public Microsoft.UI.Xaml.Visibility WallpaperPickerVisible => Action == 2 ? Microsoft.UI.Xaml.Visibility.Visible : Microsoft.UI.Xaml.Visibility.Collapsed;
}

public sealed class AppSettings : Observable
{
    bool _sound, _paused, _battery = true, _maximized = true, _freeAll = true;
    int _fps = 30;
    public bool Sound { get => _sound; set => Set(ref _sound, value); }
    public bool Paused { get => _paused; set => Set(ref _paused, value); }
    public bool PauseOnBattery { get => _battery; set => Set(ref _battery, value); }
    public bool PauseWhenMaximized { get => _maximized; set => Set(ref _maximized, value); }
    public bool FreeAllScreens { get => _freeAll; set => Set(ref _freeAll, value); }
    public int MaxFps { get => _fps; set => Set(ref _fps, value); }
    bool _taskbar;
    public bool TaskbarEnabled { get => _taskbar; set => Set(ref _taskbar, value); }
    public bool MatchColors { get; set; }          // Windows accent colour follows the wallpaper
    public string MeasureRequest { get; set; } = "";
}

public sealed class PlayerStatus
{
    public bool Running { get; set; }
    public bool Game { get; set; }
    public string Rule { get; set; } = "";
    public double Cpu { get; set; }
    public double Gpu { get; set; }
    public bool Span { get; set; }
    public string Measuring { get; set; } = "";
    public int MeasureProgress { get; set; }
    public List<ScreenInfo> Screens { get; } = new();
}

// ---------------------------------------------------------------------------
// The store: one place that loads, saves and talks to the player
// ---------------------------------------------------------------------------
public sealed class Store
{
    public static Store Instance { get; } = new();

    public string DataDir { get; }
    public string IniPath { get; }
    public string ThumbDir { get; }
    public string PlayerExe { get; }

    public System.Collections.ObjectModel.ObservableCollection<Wallpaper> Wallpapers { get; } = new();
    public System.Collections.ObjectModel.ObservableCollection<Playlist> Playlists { get; } = new();
    public System.Collections.ObjectModel.ObservableCollection<Rule> Rules { get; } = new();
    public AppSettings Settings { get; } = new();

    // Assignments: screen id -> wallpaper id / playlist id; span overrides all
    public Dictionary<string, string> ScreenWallpaper { get; } = new(StringComparer.OrdinalIgnoreCase);
    public Dictionary<string, string> ScreenPlaylist { get; } = new(StringComparer.OrdinalIgnoreCase);
    public string SpanWallpaper { get; set; } = "";
    public string SpanPlaylist { get; set; } = "";

    public PlayerStatus Status { get; private set; } = new();
    public event Action? StatusChanged;

    Store()
    {
        var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        DataDir = System.IO.Path.Combine(local, "Stillframe");
        IniPath = System.IO.Path.Combine(DataDir, "Stillframe.ini");
        ThumbDir = System.IO.Path.Combine(DataDir, "thumbs");
        Directory.CreateDirectory(ThumbDir);
        // The installer puts the app in <install>\app\ and the player in <install>\.
        var here = AppContext.BaseDirectory;
        var candidates = new[] { System.IO.Path.Combine(here, "..", "Stillframe.exe"), System.IO.Path.Combine(here, "Stillframe.exe") };
        PlayerExe = System.IO.Path.GetFullPath(candidates.FirstOrDefault(File.Exists) ?? candidates[0]);
    }

    DateTime _iniStamp;   // Stillframe.ini as we last read or wrote it

    // ---------------------------------------------------------------- load
    public void Load()
    {
        _iniStamp = File.GetLastWriteTimeUtc(IniPath);
        var sections = Ini.Read(IniPath);
        Wallpapers.Clear(); Playlists.Clear(); Rules.Clear();
        ScreenWallpaper.Clear(); ScreenPlaylist.Clear();
        SpanWallpaper = SpanPlaylist = "";
        var byId = new Dictionary<string, Wallpaper>(StringComparer.OrdinalIgnoreCase);

        foreach (var s in sections)
        {
            var (head, name) = SplitName(s.Name);
            if (head == "settings")
            {
                Settings.Sound = Bool(s.Get("sound"), false);
                Settings.Paused = Bool(s.Get("paused"), false);
                Settings.PauseOnBattery = Bool(s.Get("pause_on_battery"), true);
                Settings.PauseWhenMaximized = Bool(s.Get("pause_when_maximized"), true);
                Settings.FreeAllScreens = !s.Get("game_mode").Equals("screen", StringComparison.OrdinalIgnoreCase);
                Settings.MaxFps = int.TryParse(s.Get("max_fps"), out var f) ? Math.Clamp(f, 5, 60) : 30;
                SpanWallpaper = s.Get("span");
                Settings.TaskbarEnabled = Bool(s.Get("taskbar"), true);
                Settings.MatchColors = Bool(s.Get("match_colors"), false);
                SpanPlaylist = s.Get("span_playlist");
            }
            else if (head == "wallpaper" && ParseWallpaper(name, s) is { } w)
            {
                Wallpapers.Add(w);
                byId[w.Id] = w;
            }
            else if (head == "screen") ReadScreen(name, s);
        }
        // Playlists and rules reference wallpapers, so read them after.
        foreach (var s in sections)
        {
            var (head, name) = SplitName(s.Name);
            if (head == "playlist" && name.Length > 0)
            {
                var p = new Playlist
                {
                    Id = name, Name = s.Get("name", "Playlist"),
                    TimeOfDay = s.Get("mode").Equals("timeofday", StringComparison.OrdinalIgnoreCase),
                    IntervalMinutes = Num(s.Get("interval"), 30), Shuffle = Bool(s.Get("shuffle"), false),
                };
                var items = s.Get("items").Split('|', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                var times = s.Get("times").Split('|', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                for (int i = 0; i < items.Length; i++)
                    if (byId.TryGetValue(items[i], out var w))
                        p.Entries.Add(new PlaylistEntry { Wallpaper = w, Start = i < times.Length && TimeSpan.TryParse(times[i], out var t) ? t : TimeSpan.FromHours(i * 6 % 24) });
                Playlists.Add(p);
            }
            else if (head == "rule")
            {
                var exe = s.Get("exe");
                if (exe.Length == 0) continue;
                var act = s.Get("action").ToLowerInvariant();
                Rules.Add(new Rule
                {
                    Exe = exe,
                    Action = act == "pause" ? 1 : act == "wallpaper" ? 2 : 0,
                    Wallpaper = byId.TryGetValue(s.Get("wallpaper"), out var w) ? w : null,
                });
            }
        }
        LoadStats();
        RefreshUsage();
        foreach (var w in Wallpapers) _ = Thumbnails.LoadAsync(w);
    }

    static Wallpaper? ParseWallpaper(string id, IniSection s)
    {
        var path = s.Get("path");
        if (id.Length == 0 || path.Length == 0) return null;
        var w = new Wallpaper
        {
            Id = id, Path = path,
            Kind = KindFrom(s.Get("type"), path),
            Title = CleanTitle(s.Get("title"), path),
            Favorite = Bool(s.Get("favorite"), false),
            Fill = !s.Get("fit").Equals("fit", StringComparison.OrdinalIgnoreCase),
            Speed = Num(s.Get("speed"), 1), Volume = Num(s.Get("volume"), 0.5),
            Brightness = Num(s.Get("brightness"), 1), Saturation = Num(s.Get("saturation"), 1),
            Added = long.TryParse(s.Get("added"), out var a) ? a : 0,
            PixelWidth = int.TryParse(s.Get("width"), out var pw) ? pw : 0,
            PixelHeight = int.TryParse(s.Get("height"), out var ph) ? ph : 0,
            DurationSeconds = Num(s.Get("duration"), 0),
            Credit = s.Get("credit"),
            CreditUrl = s.Get("credit_url"),
            Original = s.Get("original"),
        };
        foreach (var kv in s.Values) if (kv.Key.StartsWith("param.", StringComparison.OrdinalIgnoreCase)) w.Params[kv.Key] = kv.Value;
        if (System.Text.RegularExpressions.Regex.IsMatch(w.Title, @"^Pexels \d+$") && w.CreditUrl.Length > 0)
            w.Title = PexelsVideo.TitleFromUrl(w.CreditUrl, 0);
        return w;
    }

    void ReadScreen(string id, IniSection s)
    {
        if (id.Length == 0) return;
        if (s.Get("wallpaper").Length > 0) ScreenWallpaper[id] = s.Get("wallpaper");
        if (s.Get("playlist").Length > 0) ScreenPlaylist[id] = s.Get("playlist");
    }

    // The player edits the file too: pausing from the tray, and "Open with -> Stillframe".
    // Take over exactly those changes, or our next Save would undo them.
    void PickUpPlayerChanges()
    {
        var stamp = File.GetLastWriteTimeUtc(IniPath);
        if (stamp == _iniStamp || !File.Exists(IniPath)) return;
        var sections = Ini.Read(IniPath);
        _iniStamp = stamp;
        ScreenWallpaper.Clear(); ScreenPlaylist.Clear();
        foreach (var s in sections)
        {
            var (head, name) = SplitName(s.Name);
            if (head == "settings")
            {
                Settings.Paused = Bool(s.Get("paused"), false);
                SpanWallpaper = s.Get("span");
                SpanPlaylist = s.Get("span_playlist");
            }
            else if (head == "screen") ReadScreen(name, s);
            else if (head == "wallpaper" && !Wallpapers.Any(x => x.Id.Equals(name, StringComparison.OrdinalIgnoreCase)) && ParseWallpaper(name, s) is { } w)
            {
                Wallpapers.Insert(0, w);
                _ = Thumbnails.LoadAsync(w, readProperties: w.Kind is WallKind.Video or WallKind.Image or WallKind.Gif);
            }
        }
        RefreshUsage();
    }

    public void LoadStats()
    {
        var stats = Ini.Read(System.IO.Path.Combine(DataDir, "stats.ini"));
        var cost = stats.FirstOrDefault(s => s.Name.Equals("cost", StringComparison.OrdinalIgnoreCase));
        if (cost == null) return;
        foreach (var w in Wallpapers)
        {
            var v = cost.Get(w.Id).Split(',');
            if (v.Length == 2 && double.TryParse(v[0], System.Globalization.CultureInfo.InvariantCulture, out var c) &&
                double.TryParse(v[1], System.Globalization.CultureInfo.InvariantCulture, out var g))
            { w.Cpu = c; w.Gpu = g; }
        }
    }

    public void ReadStatus()
    {
        if (_iniStamp != default) PickUpPlayerChanges();   // not before the first Load
        var st = new PlayerStatus();
        var path = System.IO.Path.Combine(DataDir, "status.ini");
        if (File.Exists(path))
        {
            foreach (var s in Ini.Read(path))
            {
                var (head, name) = SplitName(s.Name);
                if (head == "player")
                {
                    st.Running = Bool(s.Get("running"), false);
                    st.Game = Bool(s.Get("game"), false);
                    st.Rule = s.Get("rule");
                    st.Cpu = Num(s.Get("cpu"), 0);
                    st.Gpu = Num(s.Get("gpu"), 0);
                    st.Span = Bool(s.Get("span"), false);
                    st.Measuring = s.Get("measuring");
                    st.MeasureProgress = int.TryParse(s.Get("measure_progress"), out var mp) ? mp : 0;
                }
                else if (head == "screen" && name != "__span__" && name.Length > 0)
                {
                    var r = s.Get("rect").Split(',').Select(x => int.TryParse(x, out var n) ? n : 0).ToArray();
                    if (r.Length != 4) continue;
                    st.Screens.Add(new ScreenInfo
                    {
                        Id = name, Number = int.TryParse(s.Get("number"), out var n) ? n : st.Screens.Count + 1,
                        Primary = Bool(s.Get("primary"), false), Left = r[0], Top = r[1], Width = r[2] - r[0], Height = r[3] - r[1],
                        WallpaperId = s.Get("wallpaper"), State = s.Get("state", "off"),
                    });
                }
                else if (head == "screen" && name == "__span__")
                {
                    st.Screens.Add(new ScreenInfo { Id = name, Number = 0, WallpaperId = s.Get("wallpaper"), State = s.Get("state", "off") });
                }
            }
        }
        st.Running = st.Running && PlayerWindow() != IntPtr.Zero;
        Status = st;
        StatusChanged?.Invoke();
    }

    public IEnumerable<ScreenInfo> RealScreens => Status.Screens.Where(s => s.Id != "__span__").OrderBy(s => s.Number);

    // Which screens each wallpaper is on, for the tile badges
    public void RefreshUsage()
    {
        var screens = RealScreens.ToList();
        foreach (var w in Wallpapers)
        {
            var on = new List<string>();
            if (SpanWallpaper == w.Id) on.Add("All screens");
            else foreach (var sc in screens) if (ScreenWallpaper.TryGetValue(sc.Id, out var id) && id == w.Id && !ScreenPlaylist.ContainsKey(sc.Id)) on.Add($"Screen {sc.Number}");
            w.UsedOn = string.Join(", ", on);
        }
    }

    // ---------------------------------------------------------------- save
    public void Save()
    {
        var list = new List<IniSection>();
        var set = new IniSection { Name = "settings" };
        set.Values["sound"] = B(Settings.Sound);
        set.Values["paused"] = B(Settings.Paused);
        set.Values["pause_on_battery"] = B(Settings.PauseOnBattery);
        set.Values["pause_when_maximized"] = B(Settings.PauseWhenMaximized);
        set.Values["game_mode"] = Settings.FreeAllScreens ? "all" : "screen";
        set.Values["max_fps"] = Settings.MaxFps.ToString();
        if (SpanWallpaper.Length > 0) set.Values["span"] = SpanWallpaper;
        set.Values["taskbar"] = B(Settings.TaskbarEnabled);
        set.Values["match_colors"] = B(Settings.MatchColors);
        if (Settings.MeasureRequest.Length > 0) set.Values["measure"] = Settings.MeasureRequest;
        if (SpanPlaylist.Length > 0) set.Values["span_playlist"] = SpanPlaylist;
        list.Add(set);

        foreach (var w in Wallpapers)
        {
            var s = new IniSection { Name = "wallpaper " + w.Id };
            s.Values["path"] = w.Path;
            s.Values["title"] = w.Title.Replace('\n', ' ').Replace('\r', ' ');
            s.Values["type"] = w.Kind.ToString().ToLowerInvariant();
            s.Values["fit"] = w.Fill ? "fill" : "fit";
            s.Values["speed"] = N(w.Speed);
            s.Values["volume"] = N(w.Volume);
            s.Values["brightness"] = N(w.Brightness);
            s.Values["saturation"] = N(w.Saturation);
            s.Values["favorite"] = B(w.Favorite);
            s.Values["added"] = w.Added.ToString();
            if (w.PixelWidth > 0) { s.Values["width"] = w.PixelWidth.ToString(); s.Values["height"] = w.PixelHeight.ToString(); }
            if (w.DurationSeconds > 0) s.Values["duration"] = N(w.DurationSeconds);
            if (w.Credit.Length > 0) { s.Values["credit"] = w.Credit; s.Values["credit_url"] = w.CreditUrl; }
            if (w.Original.Length > 0) s.Values["original"] = w.Original;
            foreach (var kv in w.Params) s.Values[kv.Key] = kv.Value;
            list.Add(s);
        }
        foreach (var id in ScreenWallpaper.Keys.Union(ScreenPlaylist.Keys, StringComparer.OrdinalIgnoreCase))
        {
            var s = new IniSection { Name = "screen " + id };
            if (ScreenWallpaper.TryGetValue(id, out var w)) s.Values["wallpaper"] = w;
            if (ScreenPlaylist.TryGetValue(id, out var p)) s.Values["playlist"] = p;
            list.Add(s);
        }
        foreach (var p in Playlists)
        {
            var s = new IniSection { Name = "playlist " + p.Id };
            s.Values["name"] = p.Name.Replace('\n', ' ');
            s.Values["items"] = string.Join("|", p.Entries.Select(e => e.Wallpaper.Id));
            s.Values["mode"] = p.TimeOfDay ? "timeofday" : "interval";
            s.Values["interval"] = Math.Max(1, (int)p.IntervalMinutes).ToString();
            s.Values["times"] = string.Join("|", p.Entries.Select(e => e.Start.ToString(@"hh\:mm")));
            s.Values["shuffle"] = B(p.Shuffle);
            list.Add(s);
        }
        int n = 0;
        foreach (var r in Rules.Where(r => r.Exe.Length > 0))
        {
            var s = new IniSection { Name = "rule " + (++n) };
            s.Values["exe"] = r.Exe;
            s.Values["action"] = r.Action switch { 1 => "pause", 2 => "wallpaper", _ => "unload" };
            if (r.Action == 2 && r.Wallpaper != null) s.Values["wallpaper"] = r.Wallpaper.Id;
            list.Add(s);
        }
        Directory.CreateDirectory(DataDir);
        Ini.Write(IniPath, list, "# Stillframe settings. Managed by the Stillframe app.");
        _iniStamp = File.GetLastWriteTimeUtc(IniPath);
        RefreshUsage();
        NotifyPlayer();
    }

    // ---------------------------------------------------------------- player
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string? title);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern uint RegisterWindowMessageW(string name);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);

    static IntPtr PlayerWindow() => FindWindowW("StillframeMain_v1", null);

    public void EnsurePlayerRunning()
    {
        if (PlayerWindow() != IntPtr.Zero || !File.Exists(PlayerExe)) return;
        Process.Start(new ProcessStartInfo(PlayerExe, "--minimized") { UseShellExecute = true });
        for (int i = 0; i < 40 && PlayerWindow() == IntPtr.Zero; i++) Thread.Sleep(50);
    }

    public void NotifyPlayer()
    {
        var h = PlayerWindow();
        if (h == IntPtr.Zero) { EnsurePlayerRunning(); return; }
        PostMessageW(h, RegisterWindowMessageW("Stillframe.Reload"), IntPtr.Zero, IntPtr.Zero);
    }

    /// Ask the player to play this wallpaper for a few seconds and measure what it costs.
    public void RequestMeasure(Wallpaper w)
    {
        if (w.Kind == WallKind.Image) return;
        Settings.MeasureRequest = w.Id;
        Save();
    }

    public void ClearMeasureRequest()
    {
        if (Settings.MeasureRequest.Length == 0) return;
        Settings.MeasureRequest = "";
        Save();
    }

    public void QuitPlayer()
    {
        var h = PlayerWindow();
        if (h != IntPtr.Zero) PostMessageW(h, 0x0010 /* WM_CLOSE */, IntPtr.Zero, IntPtr.Zero);
    }

    // ---------------------------------------------------------------- library actions
    public static readonly string[] VideoExt = { ".mp4", ".m4v", ".mov", ".wmv", ".mkv", ".webm", ".avi" };
    public static readonly string[] ImageExt = { ".jpg", ".jpeg", ".png", ".bmp", ".webp", ".jxr", ".tif", ".tiff" };
    public static bool IsSupported(string path)
    {
        var ext = System.IO.Path.GetExtension(path).ToLowerInvariant();
        return ext == ".gif" || ext == ".hlsl" || ext == ".html" || ext == ".htm" || VideoExt.Contains(ext) || ImageExt.Contains(ext);
    }

    /// Built-in wallpapers ship next to the player in "wallpapers".
    public string WallpapersDir => System.IO.Path.Combine(System.IO.Path.GetDirectoryName(PlayerExe) ?? "", "wallpapers");

    public Wallpaper Import(string path, string? title = null, string credit = "", string creditUrl = "")
    {
        var existing = Wallpapers.FirstOrDefault(w => w.Path.Equals(path, StringComparison.OrdinalIgnoreCase) || w.Original.Equals(path, StringComparison.OrdinalIgnoreCase));
        if (existing != null) return existing;
        var w = new Wallpaper
        {
            Id = "w" + Guid.NewGuid().ToString("N")[..8],
            Path = path,
            Kind = KindFrom("", path),
            Title = title ?? System.IO.Path.GetFileNameWithoutExtension(path),
            Added = DateTimeOffset.UtcNow.ToUnixTimeSeconds(),
            Credit = credit,
            CreditUrl = creditUrl,
        };
        if (title == null && w.Kind == WallKind.Scene && w.Meta?.Name is { Length: > 0 } n) w.Title = n;
        Wallpapers.Insert(0, w);
        _ = Thumbnails.LoadAsync(w, readProperties: w.Kind is WallKind.Video or WallKind.Image or WallKind.Gif);
        return w;
    }

    public void Remove(Wallpaper w)
    {
        Wallpapers.Remove(w);
        foreach (var k in ScreenWallpaper.Where(kv => kv.Value == w.Id).Select(kv => kv.Key).ToList()) ScreenWallpaper.Remove(k);
        if (SpanWallpaper == w.Id) SpanWallpaper = "";
        foreach (var p in Playlists) foreach (var e in p.Entries.Where(e => e.Wallpaper == w).ToList()) p.Entries.Remove(e);
        foreach (var r in Rules.Where(r => r.Wallpaper == w)) r.Wallpaper = null;
        try { File.Delete(Thumbnails.PathFor(w)); } catch { }
        Save();
    }

    /// target: screen id, "*all*" for every screen, "*span*" for one picture across all screens
    public void Apply(Wallpaper w, string target)
    {
        if (target == "*span*") { SpanWallpaper = w.Id; SpanPlaylist = ""; }
        else
        {
            SpanWallpaper = SpanPlaylist = "";
            var ids = target == "*all*" ? RealScreens.Select(s => s.Id).ToList() : new List<string> { target };
            foreach (var id in ids) { ScreenWallpaper[id] = w.Id; ScreenPlaylist.Remove(id); }
        }
        Settings.Paused = false;
        if (w.Cpu is null && w.Kind != WallKind.Image) Settings.MeasureRequest = w.Id;   // learn its cost right away
        Save();
    }

    public void ApplyPlaylist(Playlist p, string target)
    {
        if (target == "*span*") { SpanPlaylist = p.Id; SpanWallpaper = ""; }
        else
        {
            SpanWallpaper = SpanPlaylist = "";
            var ids = target == "*all*" ? RealScreens.Select(s => s.Id).ToList() : new List<string> { target };
            foreach (var id in ids) ScreenPlaylist[id] = p.Id;
        }
        Settings.Paused = false;
        Save();
    }

    // ---------------------------------------------------------------- helpers
    static (string head, string name) SplitName(string section)
    {
        int sp = section.IndexOf(' ');
        return sp < 0 ? (section.ToLowerInvariant(), "") : (section[..sp].ToLowerInvariant(), section[(sp + 1)..].Trim());
    }
    // Older versions stored the file name with its extension as the title.
    static string CleanTitle(string title, string path)
    {
        if (title.Length == 0 || title.Equals(System.IO.Path.GetFileName(path), StringComparison.OrdinalIgnoreCase))
            return System.IO.Path.GetFileNameWithoutExtension(path);
        return title;
    }
    static bool Bool(string v, bool def) => v.Length == 0 ? def : v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1" || v.Equals("yes", StringComparison.OrdinalIgnoreCase);
    static double Num(string v, double def) => double.TryParse(v, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var d) ? d : def;
    static string B(bool b) => b ? "true" : "false";
    static string N(double d) => d.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture);
    static WallKind KindFrom(string type, string path)
    {
        type = type.ToLowerInvariant();
        if (type == "image") return WallKind.Image;
        if (type == "gif") return WallKind.Gif;
        if (type == "video") return WallKind.Video;
        if (type == "scene") return WallKind.Scene;
        if (type == "web") return WallKind.Web;
        if (path.StartsWith("http://", StringComparison.OrdinalIgnoreCase) || path.StartsWith("https://", StringComparison.OrdinalIgnoreCase)) return WallKind.Web;
        var ext = System.IO.Path.GetExtension(path).ToLowerInvariant();
        if (ext == ".hlsl") return WallKind.Scene;
        if (ext == ".html" || ext == ".htm") return WallKind.Web;
        return ext == ".gif" ? WallKind.Gif : ImageExt.Contains(ext) ? WallKind.Image : WallKind.Video;
    }
}

// ---------------------------------------------------------------------------
// Thumbnails: Windows' own shell thumbnails, cached as PNG
// ---------------------------------------------------------------------------
public static class Thumbnails
{
    public static string PathFor(Wallpaper w) => System.IO.Path.Combine(Store.Instance.ThumbDir, w.Id + ".png");

    public static async Task LoadAsync(Wallpaper w, bool readProperties = false)
    {
        var cache = PathFor(w);
        if (w.Kind == WallKind.Scene)
        {
            var png = System.IO.Path.ChangeExtension(w.Path, ".png");
            if (File.Exists(png)) w.Thumbnail = new BitmapImage(new Uri(png)) { DecodePixelWidth = 480 };
            return;
        }
        if (w.Kind == WallKind.Web) return;
        try
        {
            if (!File.Exists(cache) && File.Exists(w.Path))
            {
                var file = await Windows.Storage.StorageFile.GetFileFromPathAsync(w.Path);
                using var thumb = await file.GetThumbnailAsync(
                    w.Kind == WallKind.Video ? Windows.Storage.FileProperties.ThumbnailMode.VideosView : Windows.Storage.FileProperties.ThumbnailMode.PicturesView,
                    480, Windows.Storage.FileProperties.ThumbnailOptions.ResizeThumbnail);
                if (thumb != null)
                {
                    using var outStream = File.Create(cache);
                    await thumb.AsStreamForRead().CopyToAsync(outStream);
                }
            }
            if (readProperties && File.Exists(w.Path))
            {
                var file = await Windows.Storage.StorageFile.GetFileFromPathAsync(w.Path);
                if (w.Kind == WallKind.Video)
                {
                    var vp = await file.Properties.GetVideoPropertiesAsync();
                    w.PixelWidth = (int)vp.Width; w.PixelHeight = (int)vp.Height; w.DurationSeconds = vp.Duration.TotalSeconds;
                }
                else
                {
                    var ip = await file.Properties.GetImagePropertiesAsync();
                    w.PixelWidth = (int)ip.Width; w.PixelHeight = (int)ip.Height;
                }
                w.RefreshDetails();
                Store.Instance.Save();
            }
        }
        catch { /* a missing or unreadable file just has no thumbnail */ }
        if (File.Exists(cache))
            w.Thumbnail = new BitmapImage(new Uri(cache)) { DecodePixelWidth = 480 };
    }
}


// ---------------------------------------------------------------------------
// Scene metadata: the "// @name / @desc / @audio / @mouse / @param" header
// ---------------------------------------------------------------------------
public sealed class SceneParam
{
    public string Name { get; init; } = "";
    public string Label { get; init; } = "";
    public bool IsColor { get; init; }
    public double Min { get; init; }
    public double Max { get; init; } = 1;
    public string Default { get; init; } = "";
}

public sealed class SceneMeta
{
    public string Name { get; set; } = "";
    public string Description { get; set; } = "";
    public bool Audio { get; set; }
    public bool Mouse { get; set; }
    public List<SceneParam> Params { get; } = new();
    public string Tags => string.Join("  ·  ", new[] { Audio ? "Reacts to music" : null, Mouse ? "Follows your mouse" : null }.Where(x => x != null));

    public static SceneMeta? Load(string path)
    {
        try
        {
            var m = new SceneMeta();
            foreach (var raw in File.ReadLines(path))
            {
                int at = raw.IndexOf("// @", StringComparison.Ordinal);
                if (at < 0) continue;
                var rest = raw[(at + 4)..].Trim();
                var key = TakeWord(ref rest);
                switch (key)
                {
                    case "name": m.Name = rest.Trim(); break;
                    case "desc": m.Description = rest.Trim(); break;
                    case "audio": m.Audio = true; break;
                    case "mouse": m.Mouse = true; break;
                    case "param":
                        var name = TakeWord(ref rest);
                        var type = TakeWord(ref rest);
                        var def = TakeWord(ref rest);
                        double min = 0, max = 1;
                        if (type != "color")
                        {
                            double.TryParse(TakeWord(ref rest), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out min);
                            double.TryParse(TakeWord(ref rest), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out max);
                        }
                        var label = TakeWord(ref rest);
                        if (name.Length > 0 && m.Params.Count < 8)
                            m.Params.Add(new SceneParam { Name = name, Label = label.Length > 0 ? label : name, IsColor = type == "color", Default = def, Min = min, Max = max });
                        break;
                }
            }
            return m;
        }
        catch { return null; }
    }

    static string TakeWord(ref string s)
    {
        s = s.TrimStart();
        if (s.Length == 0) return "";
        if (s[0] == '"')
        {
            int q = s.IndexOf('"', 1);
            var w = q < 0 ? s[1..] : s[1..q];
            s = q < 0 ? "" : s[(q + 1)..];
            return w;
        }
        int sp = s.IndexOf(' ');
        var word = sp < 0 ? s : s[..sp];
        s = sp < 0 ? "" : s[sp..];
        return word;
    }
}
