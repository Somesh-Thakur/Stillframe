using System.Net.Http;
using System.Security.Cryptography;

namespace Stillframe;

public static class Net
{
    public static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(30) };

    /// Download over HTTPS to a .part file, reporting progress 0..1, check it against its SHA-256, then rename it to its real name.
    public static async Task SaveAsync(Uri uri, string path, string sha256, IProgress<double> progress, CancellationToken ct)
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
        string hash;
        await using (var fs = File.OpenRead(tmp)) hash = Convert.ToHexString(await SHA256.HashDataAsync(fs, ct));
        if (!hash.Equals(sha256, StringComparison.OrdinalIgnoreCase))
        {
            File.Delete(tmp);
            throw new InvalidDataException($"{uri} doesn't match its published SHA-256.");
        }
        File.Move(tmp, path, true);
    }
}
