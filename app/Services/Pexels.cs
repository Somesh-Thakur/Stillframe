using System.Net.Http;
using System.Net.Http.Headers;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace Stillframe;

// ---------------------------------------------------------------------------
// The Pexels API key, encrypted for this Windows account (DPAPI)
// ---------------------------------------------------------------------------
public static class SecretStore
{
    [StructLayout(LayoutKind.Sequential)]
    struct Blob { public int Size; public IntPtr Data; }

    [DllImport("crypt32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CryptProtectData(ref Blob input, string? desc, IntPtr entropy, IntPtr reserved, IntPtr prompt, int flags, out Blob output);
    [DllImport("crypt32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CryptUnprotectData(ref Blob input, IntPtr desc, IntPtr entropy, IntPtr reserved, IntPtr prompt, int flags, out Blob output);
    [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr p);

    static string FilePath => Path.Combine(Store.Instance.DataDir, "pexels.key");

    static byte[]? Transform(byte[] data, bool protect)
    {
        var h = GCHandle.Alloc(data, GCHandleType.Pinned);
        try
        {
            var input = new Blob { Size = data.Length, Data = h.AddrOfPinnedObject() };
            bool ok = protect
                ? CryptProtectData(ref input, "Stillframe Pexels key", IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 1 /* UI_FORBIDDEN */, out var output)
                : CryptUnprotectData(ref input, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 1, out output);
            if (!ok) return null;
            var result = new byte[output.Size];
            Marshal.Copy(output.Data, result, 0, output.Size);
            LocalFree(output.Data);
            return result;
        }
        finally { h.Free(); }
    }

    public static string? LoadPexelsKey()
    {
        try
        {
            if (!File.Exists(FilePath)) return null;
            var plain = Transform(File.ReadAllBytes(FilePath), protect: false);
            return plain == null ? null : System.Text.Encoding.UTF8.GetString(plain);
        }
        catch { return null; }
    }

    public static void SavePexelsKey(string? key)
    {
        if (string.IsNullOrWhiteSpace(key)) { try { File.Delete(FilePath); } catch { } return; }
        var enc = Transform(System.Text.Encoding.UTF8.GetBytes(key.Trim()), protect: true);
        if (enc != null) File.WriteAllBytes(FilePath, enc);
    }
}

// ---------------------------------------------------------------------------
// Pexels videos: https://www.pexels.com/api/  (free; credit the creators)
// ---------------------------------------------------------------------------
public sealed class PexelsVideo
{
    public long Id { get; init; }
    public string PageUrl { get; init; } = "";
    public string Image { get; init; } = "";
    public int Duration { get; init; }
    public string Author { get; init; } = "";
    public string AuthorUrl { get; init; } = "";
    public string FileUrl { get; init; } = "";
    public string PreviewUrl { get; init; } = "";   // smallest MP4, for hover previews
    public int Width { get; init; }
    public int Height { get; init; }
    public string Byline => $"by {Author}";

    // "https://www.pexels.com/video/sunset-at-the-beach-4972514/" -> "Sunset at the beach"
    public string Title => TitleFromUrl(PageUrl, Id);
    public static string TitleFromUrl(string url, long id)
    {
        var slug = url.TrimEnd('/').Split('/').LastOrDefault() ?? "";
        slug = System.Text.RegularExpressions.Regex.Replace(slug, @"-?\d+$", "");
        var words = slug.Replace('-', ' ').Trim();
        if (words.Length == 0) return $"Pexels video {id}";
        return char.ToUpperInvariant(words[0]) + words[1..];
    }
    public string Length => TimeSpan.FromSeconds(Duration).ToString(Duration >= 3600 ? @"h\:mm\:ss" : @"m\:ss");
    public string Info => $"{Width} × {Height}  ·  {TimeSpan.FromSeconds(Duration):m\\:ss}";
}

public static class Net
{
    public static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(30) };

    /// Download over HTTPS to a .part file, reporting progress 0..1, then rename it to its real name.
    public static async Task SaveAsync(Uri uri, string path, IProgress<double> progress, CancellationToken ct)
    {
        if (uri.Scheme != Uri.UriSchemeHttps) throw new InvalidOperationException("Only HTTPS downloads are allowed.");
        using var res = await Http.GetAsync(uri, HttpCompletionOption.ResponseHeadersRead, ct);
        res.EnsureSuccessStatusCode();
        long total = res.Content.Headers.ContentLength ?? 0;
        var tmp = path + ".part";
        await using (var src = await res.Content.ReadAsStreamAsync(ct))
        await using (var dst = File.Create(tmp))
        {
            var buf = new byte[81920];
            long done = 0;
            int n;
            while ((n = await src.ReadAsync(buf, ct)) > 0)
            {
                await dst.WriteAsync(buf.AsMemory(0, n), ct);
                done += n;
                if (total > 0) progress.Report((double)done / total);
            }
        }
        File.Move(tmp, path, true);
    }
}

public static class Pexels
{
    /// Popular landscape videos, or a search. Returns null when the key is wrong.
    public static async Task<List<PexelsVideo>?> SearchAsync(string key, string? query, int page = 1)
    {
        var url = string.IsNullOrWhiteSpace(query)
            ? $"https://api.pexels.com/videos/popular?per_page=24&page={page}&min_width=1920"
            : $"https://api.pexels.com/videos/search?per_page=24&page={page}&orientation=landscape&query={Uri.EscapeDataString(query.Trim())}";
        using var req = new HttpRequestMessage(HttpMethod.Get, url);
        req.Headers.TryAddWithoutValidation("Authorization", key);
        using var res = await Net.Http.SendAsync(req);
        if (res.StatusCode == System.Net.HttpStatusCode.Unauthorized || res.StatusCode == System.Net.HttpStatusCode.Forbidden) return null;
        res.EnsureSuccessStatusCode();
        using var doc = JsonDocument.Parse(await res.Content.ReadAsStringAsync());
        var list = new List<PexelsVideo>();
        foreach (var v in doc.RootElement.GetProperty("videos").EnumerateArray())
        {
            // Wallpapers are landscape: skip portrait (phone-shaped) videos.
            if (v.TryGetProperty("width", out var vw) && v.TryGetProperty("height", out var vh) &&
                vw.ValueKind == JsonValueKind.Number && vh.ValueKind == JsonValueKind.Number && vh.GetInt32() > vw.GetInt32())
                continue;
            // Pick the MP4 closest to 1920 px wide without going over 2560: a wallpaper doesn't need 4K.
            JsonElement? best = null, small = null;
            int bestScore = int.MaxValue, smallWidth = int.MaxValue;
            foreach (var f in v.GetProperty("video_files").EnumerateArray())
            {
                if (f.GetProperty("file_type").GetString() != "video/mp4") continue;
                int w = f.TryGetProperty("width", out var we) && we.ValueKind == JsonValueKind.Number ? we.GetInt32() : 0;
                if (w <= 0 || w > 2560) continue;
                int score = Math.Abs(1920 - w);
                if (score < bestScore) { bestScore = score; best = f; }
                if (w >= 360 && w < smallWidth) { smallWidth = w; small = f; }
            }
            if (best is not JsonElement file) continue;
            var user = v.GetProperty("user");
            list.Add(new PexelsVideo
            {
                Id = v.GetProperty("id").GetInt64(),
                PageUrl = v.GetProperty("url").GetString() ?? "",
                Image = v.GetProperty("image").GetString() ?? "",
                Duration = v.GetProperty("duration").GetInt32(),
                Author = user.GetProperty("name").GetString() ?? "",
                AuthorUrl = user.GetProperty("url").GetString() ?? "",
                FileUrl = file.GetProperty("link").GetString() ?? "",
                PreviewUrl = (small ?? file).GetProperty("link").GetString() ?? "",
                Width = file.GetProperty("width").GetInt32(),
                Height = file.GetProperty("height").GetInt32(),
            });
        }
        return list;
    }

    /// Download to Videos\Stillframe, reporting progress 0..1. Returns the file path.
    public static async Task<string> DownloadAsync(PexelsVideo v, IProgress<double> progress, CancellationToken ct)
    {
        var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyVideos), "Stillframe");
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, $"pexels-{v.Id}.mp4");
        if (File.Exists(path)) return path;
        await Net.SaveAsync(new Uri(v.FileUrl), path, progress, ct);
        return path;
    }
}
