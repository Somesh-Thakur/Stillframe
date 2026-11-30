using System.Collections.ObjectModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Data;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.ApplicationModel.DataTransfer;
using Windows.Media.Core;

namespace Stillframe;

// Formatters for slider tooltips
public static class Fmt
{
    public static IValueConverter Percent { get; } = new FuncConverter(v => $"{v * 100:0}%");
    public static IValueConverter Times { get; } = new FuncConverter(v => $"{v:0.##}×");
}

public sealed class FuncConverter(Func<double, string> f) : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, string language) => value is double d ? f(d) : "";
    public object ConvertBack(object value, Type targetType, object parameter, string language) => throw new NotSupportedException();
}

public sealed class TargetOption
{
    public string Key { get; init; } = "";
    public string Label { get; init; } = "";
}

public sealed partial class LibraryPage : Page
{
    readonly ObservableCollection<Wallpaper> _view = new();
    readonly DispatcherTimer _saveDebounce = new() { Interval = TimeSpan.FromMilliseconds(350) };
    Wallpaper? _selected;
    bool _loadingDetails;

    Store S => Store.Instance;

    public LibraryPage()
    {
        InitializeComponent();
        Gallery.ItemsSource = _view;
        _saveDebounce.Tick += (_, _) => { _saveDebounce.Stop(); S.Save(); };
        S.Wallpapers.CollectionChanged += (_, _) => RebuildView();
        S.StatusChanged += () => { RefreshTargets(); UpdateCost(); };
        Loaded += (_, _) => { RebuildView(); RefreshTargets(); };
        Unloaded += (_, _) => PreviewVideo.MediaPlayer?.Pause();
    }

    // ------------------------------------------------------------ list
    void RebuildView()
    {
        var tag = (Filter.SelectedItem?.Tag as string) ?? "all";
        var q = Search.Text?.Trim() ?? "";
        var items = S.Wallpapers.Where(w =>
            (tag == "all" || (tag == "fav" && w.Favorite) ||
             (tag == "video" && w.Kind == WallKind.Video) || (tag == "image" && w.Kind == WallKind.Image) || (tag == "gif" && w.Kind == WallKind.Gif)) &&
            (q.Length == 0 || w.Title.Contains(q, StringComparison.OrdinalIgnoreCase)));
        var keep = _selected;
        _view.Clear();
        foreach (var w in items) _view.Add(w);
        if (keep != null && _view.Contains(keep)) Gallery.SelectedItem = keep;
        else if (_view.Count > 0 && Gallery.SelectedItem == null) Gallery.SelectedIndex = 0;

        int n = S.Wallpapers.Count;
        CountText.Text = n == 1 ? "1 wallpaper" : $"{n} wallpapers";
        Empty.Visibility = n == 0 ? Visibility.Visible : Visibility.Collapsed;
        Gallery.Visibility = n == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    void Filter_SelectionChanged(SelectorBar sender, SelectorBarSelectionChangedEventArgs args) => RebuildView();
    void Search_TextChanged(AutoSuggestBox sender, AutoSuggestBoxTextChangedEventArgs args) => RebuildView();

    // ------------------------------------------------------------ import
    async void Import_Click(object sender, RoutedEventArgs e)
    {
        var picker = new Windows.Storage.Pickers.FileOpenPicker { ViewMode = Windows.Storage.Pickers.PickerViewMode.Thumbnail };
        WinRT.Interop.InitializeWithWindow.Initialize(picker, WinRT.Interop.WindowNative.GetWindowHandle(App.Window!));
        foreach (var ext in Store.VideoExt.Concat(Store.ImageExt).Append(".gif")) picker.FileTypeFilter.Add(ext);
        var files = await picker.PickMultipleFilesAsync();
        if (files == null || files.Count == 0) return;
        ImportPaths(files.Select(f => f.Path));
    }

    void ImportPaths(IEnumerable<string> paths)
    {
        Wallpaper? last = null;
        foreach (var p in paths.Where(Store.IsSupported)) last = S.Import(p);
        if (last == null) return;
        S.Save();
        Filter.SelectedItem = Filter.Items[0];
        Search.Text = "";
        RebuildView();
        Gallery.SelectedItem = last;
        Gallery.ScrollIntoView(last);
    }

    void Page_DragOver(object sender, DragEventArgs e)
    {
        if (e.DataView.Contains(StandardDataFormats.StorageItems))
        {
            e.AcceptedOperation = DataPackageOperation.Link;
            e.DragUIOverride.Caption = "Add to library";
        }
    }

    async void Page_Drop(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.StorageItems)) return;
        var items = await e.DataView.GetStorageItemsAsync();
        ImportPaths(items.Select(i => i.Path));
    }

    // ------------------------------------------------------------ details
    void Gallery_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Gallery.SelectedItem is not Wallpaper w)
        {
            if (_view.Count == 0) ShowDetails(null);
            return;
        }
        ShowDetails(w);
    }

    void ShowDetails(Wallpaper? w)
    {
        _selected = w;
        NoSelection.Visibility = w == null ? Visibility.Visible : Visibility.Collapsed;
        DetailsScroll.Visibility = w == null ? Visibility.Collapsed : Visibility.Visible;
        PreviewVideo.MediaPlayer?.Pause();
        if (w == null) return;

        _loadingDetails = true;
        TitleBox.Text = w.Title;
        DetailsText.Text = w.Details;
        FitBox.SelectedIndex = w.Fill ? 0 : 1;
        SpeedSlider.Value = w.Speed;
        VolumeSlider.Value = w.Volume;
        BrightnessSlider.Value = w.Brightness;
        SaturationSlider.Value = w.Saturation;
        bool video = w.Kind == WallKind.Video, animated = w.Kind != WallKind.Image;
        SpeedSlider.Visibility = SpeedLabel.Visibility = animated ? Visibility.Visible : Visibility.Collapsed;
        VolumeSlider.Visibility = VolumeLabel.Visibility = video ? Visibility.Visible : Visibility.Collapsed;
        FavoriteIcon.Glyph = w.FavoriteGlyph;
        _loadingDetails = false;

        // Preview: the real thing, muted, looping.
        if (video && File.Exists(w.Path))
        {
            PreviewImage.Visibility = Visibility.Collapsed;
            PreviewVideo.Visibility = Visibility.Visible;
            PreviewVideo.Source = MediaSource.CreateFromUri(new Uri(w.Path));
            if (PreviewVideo.MediaPlayer != null)
            {
                PreviewVideo.MediaPlayer.IsMuted = true;
                PreviewVideo.MediaPlayer.IsLoopingEnabled = true;
                PreviewVideo.MediaPlayer.PlaybackSession.PlaybackRate = w.Speed;
            }
        }
        else
        {
            PreviewVideo.Source = null;
            PreviewVideo.Visibility = Visibility.Collapsed;
            PreviewImage.Visibility = Visibility.Visible;
            PreviewImage.Source = File.Exists(w.Path) ? new BitmapImage(new Uri(w.Path)) { DecodePixelWidth = 640 } : null;
        }
        UpdateCost();
    }

    void UpdateCost()
    {
        var w = _selected;
        if (w == null) return;
        CostLabel.Text = w.CostLabel;
        CostDot.Fill = w.CostBrush;
        CpuBar.Value = w.Cpu ?? 0;
        GpuBar.Value = w.Gpu ?? 0;
        CpuText.Text = w.Kind == WallKind.Image ? "0%" : w.Cpu is double c ? $"{c:0.0}%" : "–";
        GpuText.Text = w.Kind == WallKind.Image ? "0%" : w.Gpu is double g ? $"{g:0}%" : "–";
        CostHint.Text = w.Kind == WallKind.Image
            ? "Images are drawn once, then use nothing."
            : w.Cpu is null
                ? "Measured by Stillframe while this wallpaper plays. Set it as your wallpaper to see its real cost."
                : "Measured on this PC while it played. CPU is a share of your whole processor. In games it drops to zero.";
    }

    void RefreshTargets()
    {
        var keep = (TargetBox.SelectedItem as TargetOption)?.Key;
        var options = new List<TargetOption>();
        var screens = S.RealScreens.ToList();
        foreach (var sc in screens) options.Add(new TargetOption { Key = sc.Id, Label = sc.Label });
        if (screens.Count > 1)
        {
            options.Add(new TargetOption { Key = "*all*", Label = "All screens" });
            options.Add(new TargetOption { Key = "*span*", Label = "Stretch across all screens" });
        }
        if (options.Count == 0) options.Add(new TargetOption { Key = "*all*", Label = "Your screen" });
        TargetBox.ItemsSource = options;
        TargetBox.SelectedItem = options.FirstOrDefault(o => o.Key == keep) ?? options.FirstOrDefault(o => screens.Any(s => s.Primary && s.Id == o.Key)) ?? options[0];
    }

    void Setting_Changed(object sender, SelectionChangedEventArgs e) => PushSettings();
    void Slider_Changed(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e) => PushSettings();

    // Settings apply live: if this wallpaper is on screen, the desktop updates as you drag.
    void PushSettings()
    {
        if (_loadingDetails || _selected == null) return;
        var w = _selected;
        w.Fill = FitBox.SelectedIndex != 1;
        w.Speed = SpeedSlider.Value;
        w.Volume = VolumeSlider.Value;
        w.Brightness = BrightnessSlider.Value;
        w.Saturation = SaturationSlider.Value;
        if (PreviewVideo.MediaPlayer != null) PreviewVideo.MediaPlayer.PlaybackSession.PlaybackRate = w.Speed;
        _saveDebounce.Stop();
        _saveDebounce.Start();
    }

    void Reset_Click(object sender, RoutedEventArgs e)
    {
        if (_selected == null) return;
        _loadingDetails = true;
        FitBox.SelectedIndex = 0;
        SpeedSlider.Value = 1; VolumeSlider.Value = 0.5; BrightnessSlider.Value = 1; SaturationSlider.Value = 1;
        _loadingDetails = false;
        PushSettings();
    }

    void TitleBox_LostFocus(object sender, RoutedEventArgs e) => CommitTitle();
    void TitleBox_KeyDown(object sender, Microsoft.UI.Xaml.Input.KeyRoutedEventArgs e)
    {
        if (e.Key == Windows.System.VirtualKey.Enter) { CommitTitle(); Gallery.Focus(FocusState.Programmatic); }
    }
    void CommitTitle()
    {
        if (_selected == null) return;
        var t = TitleBox.Text.Trim();
        if (t.Length > 0 && t != _selected.Title) { _selected.Title = t; S.Save(); }
        else TitleBox.Text = _selected.Title;
    }

    void Apply_Click(object sender, RoutedEventArgs e)
    {
        if (_selected == null || TargetBox.SelectedItem is not TargetOption t) return;
        S.Apply(_selected, t.Key);
    }

    void Favorite_Click(object sender, RoutedEventArgs e)
    {
        if (_selected == null) return;
        _selected.Favorite = !_selected.Favorite;
        FavoriteIcon.Glyph = _selected.FavoriteGlyph;
        S.Save();
    }

    void ShowInFolder_Click(object sender, RoutedEventArgs e)
    {
        if (_selected == null || !File.Exists(_selected.Path)) return;
        System.Diagnostics.Process.Start("explorer.exe", $"/select,\"{_selected.Path}\"");
    }

    void Remove_Click(object sender, RoutedEventArgs e)
    {
        RemoveFlyout.Hide();
        if (_selected == null) return;
        var w = _selected;
        _selected = null;
        PreviewVideo.Source = null;
        S.Remove(w);
        RebuildView();
        if (_view.Count == 0) ShowDetails(null);
    }
}
