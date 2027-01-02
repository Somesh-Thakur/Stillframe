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
    readonly HoverPreview _preview = new();
    Store S => Store.Instance;

    public DiscoverPage()
    {
        InitializeComponent();
        BuiltInGrid.ItemsSource = _builtIn;
        Loaded += (_, _) => LoadBuiltIn();
        Unloaded += (_, _) => _preview.Stop();
    }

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

    // Hover a thumbnail to watch a small preview of the video.
    void Thumb_PointerEntered(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (sender is Panel { Tag: BuiltInCard card } host) _preview.Enter(host, new Uri(card.Path));
    }

    void Thumb_PointerExited(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (sender is Panel host) _preview.Exit(host);
    }
}
