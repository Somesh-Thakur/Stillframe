using Windows.Media.MediaProperties;
using Windows.Media.Transcoding;
using Windows.Storage;

namespace Stillframe;

/// Makes a lighter copy of a video with Windows' own converter: no more pixels than your screen shows
/// and no more frames than Stillframe draws. The original file is never touched.
public static class Optimizer
{
    /// The size that still covers a screen of this size; never larger than the video. H.264 needs even numbers.
    public static (uint w, uint h) Fit(uint w, uint h, int screenW, int screenH)
    {
        double k = Math.Min(1, Math.Max((double)screenW / w, (double)screenH / h));
        return ((uint)Math.Round(w * k / 2) * 2, (uint)Math.Round(h * k / 2) * 2);
    }

    /// Returns the new file, or null when the video already fits.
    public static async Task<(string path, int w, int h)?> MakeAsync(Wallpaper w, IProgress<double> progress)
    {
        var source = await StorageFile.GetFileFromPathAsync(w.Path);
        var from = await MediaEncodingProfile.CreateFromFileAsync(source);
        if (from.Video is not { Width: > 0, Height: > 0 } v) throw new InvalidDataException("Windows can't read this video.");

        var screens = Store.Instance.RealScreens.ToList();
        var (tw, th) = Fit(v.Width, v.Height, screens.Select(s => s.Width).DefaultIfEmpty(1920).Max(), screens.Select(s => s.Height).DefaultIfEmpty(1080).Max());
        double fps = v.FrameRate.Denominator > 0 ? (double)v.FrameRate.Numerator / v.FrameRate.Denominator : 30;
        int limit = Store.Instance.Settings.MaxFps;
        bool slower = fps > limit * 1.1;
        if (!slower && tw >= v.Width * 0.95) return null;

        var to = MediaEncodingProfile.CreateMp4(VideoEncodingQuality.HD1080p);
        to.Video.Width = tw; to.Video.Height = th;
        to.Video.FrameRate.Numerator = slower ? (uint)limit : v.FrameRate.Numerator;
        to.Video.FrameRate.Denominator = slower ? 1 : v.FrameRate.Denominator;
        to.Video.Bitrate = (uint)(tw * th * Math.Min(fps, limit) * 0.12);   // about 15 Mbit/s for 2560 x 1600 at 30 fps
        if (from.Audio == null) to.Audio = null;

        var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyVideos), "Stillframe");
        Directory.CreateDirectory(dir);
        var folder = await StorageFolder.GetFolderFromPathAsync(dir);
        var path = Path.Combine(dir, $"{Path.GetFileNameWithoutExtension(w.Path)} (optimized {w.Id}).mp4");   // the id keeps two videos with one name apart
        var part = await folder.CreateFileAsync(Path.GetFileName(path) + ".part", CreationCollisionOption.ReplaceExisting);
        try
        {
            var job = await new MediaTranscoder { HardwareAccelerationEnabled = true }.PrepareFileTranscodeAsync(source, part, to);
            if (!job.CanTranscode) throw new InvalidDataException($"Windows can't convert this video: {job.FailureReason}");
            await job.TranscodeAsync().AsTask(new Progress<double>(p => progress.Report(p / 100)));
            File.Move(part.Path, path, true);
        }
        catch { try { File.Delete(part.Path); } catch (IOException) { } throw; }
        return (path, (int)tw, (int)th);
    }
}
