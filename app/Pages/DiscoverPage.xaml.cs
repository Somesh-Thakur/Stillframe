using System.Collections.ObjectModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Stillframe;

public sealed class BuiltInCard : Observable
{
    public string Path { get; init; } = "";
    public string Name { get; init; } = "";
    public string Description { get; init; } = "";
    public ImageSource? Thumbnail { get; init; }
    bool _added;
    public bool Added { get => _added; set { if (Set(ref _added, value)) { Raise(nameof(ButtonText)); Raise(nameof(CanAdd)); } } }
    public string ButtonText => Added ? "In library" : "Add";
    public bool CanAdd => !Added;
}

public sealed class PexelsCard : Observable
{
    public PexelsVideo Video { get; init; } = null!;
    public ImageSource? Thumbnail { get; init; }
    public Uri? AuthorUri => Uri.TryCreate(Video.AuthorUrl, UriKind.Absolute, out var u) ? u : null;
    double _progress;
    public double Progress { get => _progress; set => Set(ref _progress, value); }
    bool _downloading, _added;
    public bool Downloading { get => _downloading; set { if (Set(ref _downloading, value)) { Raise(nameof(ButtonText)); Raise(nameof(CanAdd)); } } }
    public bool Added { get => _added; set { if (Set(ref _added, value)) { Raise(nameof(ButtonText)); Raise(nameof(CanAdd)); } } }
    public string ButtonText => Added ? "In library" : Downloading ? "Downloading…" : "Download";
    public bool CanAdd => !Added && !Downloading;
}

public sealed partial class DiscoverPage : Page
{
    // The videos that ship with Stillframe, in the "wallpapers" folder.
    static readonly (string File, string Name, string Description)[] BuiltIn =
    {
        ("ferrofluid", "Ferrofluid", "Black magnetic liquid pulled into spikes, turning slowly against orange."),
        ("fluted-glass", "Fluted glass", "A warm light drifting behind ribbed glass."),
        ("raked-sand", "Raked sand", "Low sun moving across sand lines and dark stones."),
        ("satin", "Satin", "Slow folds in heavy green cloth."),
    };
    readonly ObservableCollection<BuiltInCard> _builtIn = new();
    readonly ObservableCollection<PexelsCard> _videos = new();
    readonly HoverPreview _preview = new();
    string? _key;
    bool _loadedVideos;
    Store S => Store.Instance;

    public DiscoverPage()
    {
        InitializeComponent();
        BuiltInGrid.ItemsSource = _builtIn;
        VideoGrid.ItemsSource = _videos;
        Loaded += (_, _) => { LoadBuiltIn(); _key = SecretStore.LoadPexelsKey(); UpdatePexelsUi(); };
        Unloaded += (_, _) => _preview.Stop();
    }

    void Tabs_SelectionChanged(SelectorBar sender, SelectorBarSelectionChangedEventArgs args)
    {
        bool pexels = (Tabs.SelectedItem?.Tag as string) == "pexels";
        BuiltInPanel.Visibility = pexels ? Visibility.Collapsed : Visibility.Visible;
        _preview.Stop();
        PexelsPanel.Visibility = pexels ? Visibility.Visible : Visibility.Collapsed;
        if (pexels && _key != null && !_loadedVideos) _ = LoadVideosAsync(null);
    }

    // ------------------------------------------------------------ built-in wallpapers
    void LoadBuiltIn()
    {
        _builtIn.Clear();
        foreach (var (name, title, description) in BuiltIn)
        {
            var file = System.IO.Path.Combine(S.WallpapersDir, name + ".mp4");
            if (!File.Exists(file)) continue;
            var jpg = System.IO.Path.ChangeExtension(file, ".jpg");
            _builtIn.Add(new BuiltInCard
            {
                Path = file,
                Name = title,
                Description = description,
                Thumbnail = File.Exists(jpg) ? new BitmapImage(new Uri(jpg)) { DecodePixelWidth = 600 } : null,
                Added = S.Wallpapers.Any(w => w.Path.Equals(file, StringComparison.OrdinalIgnoreCase) || w.Original.Equals(file, StringComparison.OrdinalIgnoreCase)),
            });
        }
    }

    void AddBuiltIn_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is not BuiltInCard card) return;
        S.Import(card.Path, card.Name);
        S.Save();
        card.Added = true;
    }

    // ------------------------------------------------------------ pexels
    void UpdatePexelsUi()
    {
        bool hasKey = _key != null;
        KeyPanel.Visibility = hasKey ? Visibility.Collapsed : Visibility.Visible;
        SearchBar.Visibility = hasKey ? Visibility.Visible : Visibility.Collapsed;
        VideoGrid.Visibility = hasKey ? Visibility.Visible : Visibility.Collapsed;
    }

    async void SaveKey_Click(object sender, RoutedEventArgs e)
    {
        var key = KeyBox.Password.Trim();
        if (key.Length == 0) return;
        KeyError.IsOpen = false;
        // Check the key with one small request before keeping it.
        try
        {
            var test = await Pexels.SearchAsync(key, null);
            if (test == null) { KeyError.IsOpen = true; return; }
        }
        catch (Exception ex) { ShowPexelsError("Couldn't reach Pexels. Check your internet connection.", ex); return; }
        SecretStore.SavePexelsKey(key);
        _key = key;
        KeyBox.Password = "";
        UpdatePexelsUi();
        await LoadVideosAsync(null);
    }

    void ChangeKey_Click(object sender, RoutedEventArgs e)
    {
        SecretStore.SavePexelsKey(null);
        _key = null;
        _videos.Clear();
        _loadedVideos = false;
        UpdatePexelsUi();
    }

    void PexelsSearch_QuerySubmitted(AutoSuggestBox sender, AutoSuggestBoxQuerySubmittedEventArgs args) => _ = LoadVideosAsync(args.QueryText);

    async Task LoadVideosAsync(string? query)
    {
        if (_key == null) return;
        Busy.IsActive = true;
        PexelsError.IsOpen = false;
        try
        {
            var list = await Pexels.SearchAsync(_key, query);
            if (list == null) { ChangeKey_Click(this, new RoutedEventArgs()); KeyError.IsOpen = true; return; }
            _preview.Stop();
            _videos.Clear();
            foreach (var v in list)
            {
                var local = System.IO.Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyVideos), "Stillframe", $"pexels-{v.Id}.mp4");
                _videos.Add(new PexelsCard
                {
                    Video = v,
                    Thumbnail = Uri.TryCreate(v.Image, UriKind.Absolute, out var img) ? new BitmapImage(img) { DecodePixelWidth = 600 } : null,
                    Added = S.Wallpapers.Any(w => w.Path.Equals(local, StringComparison.OrdinalIgnoreCase) || w.Original.Equals(local, StringComparison.OrdinalIgnoreCase)),
                });
            }
            if (list.Count == 0) ShowPexelsError("No videos matched that search. Try another word.", null);
            _loadedVideos = true;
        }
        catch (Exception ex) { ShowPexelsError("Couldn't load videos from Pexels. Check your internet connection and try again.", ex); }
        finally { Busy.IsActive = false; }
    }

    async void AddVideo_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is not PexelsCard card) return;
        card.Downloading = true;
        try
        {
            var progress = new Progress<double>(p => card.Progress = p);
            var path = await Pexels.DownloadAsync(card.Video, progress, CancellationToken.None);
            var w = S.Import(path, card.Video.Title, $"Video by {card.Video.Author} on Pexels", card.Video.PageUrl);
            S.Save();
            card.Added = true;
        }
        catch (Exception ex) { ShowPexelsError("The download didn't finish. Try again.", ex); }
        finally { card.Downloading = false; }
    }

    // Hover a thumbnail to watch a small preview of the video.
    void Thumb_PointerEntered(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (sender is Panel { Tag: BuiltInCard own } panel) _preview.Enter(panel, new Uri(own.Path));
        else if (sender is Panel host && host.Tag is PexelsCard card && Uri.TryCreate(card.Video.PreviewUrl, UriKind.Absolute, out var uri))
            _preview.Enter(host, uri);
    }

    void Thumb_PointerExited(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (sender is Panel host) _preview.Exit(host);
    }

    void ShowPexelsError(string message, Exception? ex)
    {
        if (ex != null) App.LogCrash(ex);
        PexelsError.Title = "";
        PexelsError.Message = message;
        PexelsError.IsOpen = true;
    }
}
