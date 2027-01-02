using System.Text.Json;

namespace Stillframe;

public sealed record OnlineWallpaper(string Id, string Name, string Description, string Sha256);

/// Wallpapers added after this version shipped. The list and pictures are in the repo (docs/wallpapers),
/// the videos are files of the GitHub release "wallpapers". add-wallpaper.py publishes both.
public static class OnlineWallpapers
{
    public const string Repo = "https://raw.githubusercontent.com/Somesh-Thakur/Stillframe/main/docs/wallpapers/";
    const string Videos = "https://github.com/Somesh-Thakur/Stillframe/releases/download/wallpapers/";

    public static string PathOf(OnlineWallpaper w) => Path.Combine(Store.Instance.DataDir, "wallpapers", w.Id + ".mp4");

    public static async Task<List<OnlineWallpaper>> ListAsync()
    {
        var all = JsonSerializer.Deserialize<List<OnlineWallpaper>>(await Net.Http.GetStringAsync(Repo + "list.json"), JsonSerializerOptions.Web) ?? new();
        // The id becomes a file name, so nothing but plain letters, digits and dashes.
        return all.Where(w => w is { Name: not null, Description: not null, Sha256: not null, Id: not null } &&
                              System.Text.RegularExpressions.Regex.IsMatch(w.Id, @"\A[a-z0-9-]+\z")).ToList();
    }

    public static async Task DownloadAsync(OnlineWallpaper w, IProgress<double> progress)
    {
        var path = PathOf(w);
        if (File.Exists(path)) return;
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        await Net.SaveAsync(new Uri(Videos + w.Id + ".mp4"), path, w.Sha256, progress, CancellationToken.None);
    }
}
