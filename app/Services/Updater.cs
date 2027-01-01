using System.Diagnostics;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.Json;

namespace Stillframe;

public sealed record Update(Version Version, Uri Installer, string Sha256, string PageUrl);

/// Looks for a newer release on GitHub and installs it over this one. Nothing about the user is sent.
public static class Updater
{
    const string Api = "https://api.github.com/repos/Somesh-Thakur/Stillframe/releases/latest";
    const string Downloads = "https://github.com/Somesh-Thakur/Stillframe/releases/download/";
    const string Asset = "Stillframe-Setup.exe";

    static string Folder => Path.Combine(Store.Instance.DataDir, "update");

    public static Version Current
    {
        get { var v = typeof(App).Assembly.GetName().Version!; return new Version(v.Major, v.Minor, v.Build); }
    }

    /// The newer release, or null when this is the latest. Throws when GitHub can't be reached.
    public static async Task<Update?> CheckAsync()
    {
        try { if (Directory.Exists(Folder)) Directory.Delete(Folder, true); } catch { }   // the last update's installer

        using var req = new HttpRequestMessage(HttpMethod.Get, Api);
        req.Headers.TryAddWithoutValidation("User-Agent", "Stillframe");   // GitHub refuses requests without one
        using var res = await Net.Http.SendAsync(req);
        res.EnsureSuccessStatusCode();
        using var doc = JsonDocument.Parse(await res.Content.ReadAsStringAsync());
        var root = doc.RootElement;
        if (!Version.TryParse(root.GetProperty("tag_name").GetString()?.TrimStart('v'), out var version) || version <= Current) return null;

        foreach (var a in root.GetProperty("assets").EnumerateArray())
        {
            if (a.GetProperty("name").GetString() != Asset) continue;
            var url = a.GetProperty("browser_download_url").GetString() ?? "";
            var digest = a.TryGetProperty("digest", out var d) ? d.GetString() ?? "" : "";
            // Only our own release file, and only with a fingerprint to check it against.
            if (!url.StartsWith(Downloads, StringComparison.Ordinal) || !digest.StartsWith("sha256:", StringComparison.Ordinal)) return null;
            return new Update(version, new Uri(url), digest["sha256:".Length..], root.GetProperty("html_url").GetString() ?? "");
        }
        return null;
    }

    /// Download, verify and start the installer. It closes Stillframe, replaces it and opens it again.
    public static async Task InstallAsync(Update u, IProgress<double> progress)
    {
        Directory.CreateDirectory(Folder);
        var file = Path.Combine(Folder, Asset);
        await Net.SaveAsync(u.Installer, file, progress, CancellationToken.None);

        string hash;
        await using (var fs = File.OpenRead(file)) hash = Convert.ToHexString(await SHA256.HashDataAsync(fs));
        if (!hash.Equals(u.Sha256, StringComparison.OrdinalIgnoreCase))
        {
            File.Delete(file);
            throw new InvalidDataException($"Update {u.Version} doesn't match its published SHA-256.");
        }
        Process.Start(new ProcessStartInfo(file, "/SILENT /SP- /NORESTART /REOPEN=1") { UseShellExecute = true });
    }
}
