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
    readonly HoverPreview _hover = new();
    Wallpaper? _selected;
    bool _loadingDetails;

    Store S => Store.Instance;

    public LibraryPage()
    {
        InitializeComponent();
        Gallery.ItemsSource = _view;
        _saveDebounce.Tick += (_, _) => { _saveDebounce.Stop(); S.Save(); };
        S.Wallpapers.CollectionChanged += (_, _) => RebuildView();
        S.StatusChanged += () => { RefreshTargets(); UpdateMeasure(); UpdateCost(); };
        Loaded += (_, _) => { RebuildView(); RefreshTargets(); };
        Unloaded += (_, _) => { PreviewVideo.MediaPlayer?.Pause(); _hover.Stop(); };
    }

    // ------------------------------------------------------------ list
    void RebuildView()
    {
        var tag = (Filter.SelectedItem?.Tag as string) ?? "all";
        var q = Search.Text?.Trim() ?? "";
        var items = S.Wallpapers.Where(w =>
            (tag == "all" || (tag == "fav" && w.Favorite) ||
             (tag == "video" && w.Kind == WallKind.Video) || (tag == "image" && w.Kind == WallKind.Image) || (tag == "gif" && w.Kind == WallKind.Gif) ||
             (tag == "scene" && w.Kind == WallKind.Scene) || (tag == "web" && w.Kind == WallKind.Web)) &&
            (q.Length == 0 || w.Title.Contains(q, StringComparison.OrdinalIgnoreCase)));
        var keep = _selected;
        _hover.Stop();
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

    // Hover a video or GIF tile to see it move.
    void Tile_PointerEntered(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (sender is not Panel host || host.Tag is not Wallpaper w || !File.Exists(w.Path)) return;
        if (w.Kind is WallKind.Video or WallKind.Gif) _hover.Enter(host, new Uri(w.Path), isGif: w.Kind == WallKind.Gif);
    }

    void Tile_PointerExited(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (sender is Panel host) _hover.Exit(host);
    }
    void Search_TextChanged(AutoSuggestBox sender, AutoSuggestBoxTextChangedEventArgs args) => RebuildView();

    // ------------------------------------------------------------ import
    void ImportSplit_Click(SplitButton sender, SplitButtonClickEventArgs args) => Import_Click(sender, new RoutedEventArgs());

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
        bool video = w.Kind == WallKind.Video, web = w.Kind == WallKind.Web, sceneKind = w.Kind == WallKind.Scene;
        bool animated = w.Kind is WallKind.Video or WallKind.Gif or WallKind.Scene;
        Visibility V(bool b) => b ? Visibility.Visible : Visibility.Collapsed;
        SpeedSlider.Visibility = SpeedLabel.Visibility = V(animated);
        VolumeSlider.Visibility = VolumeLabel.Visibility = V(video);
        FitBox.Visibility = FitLabel.Visibility = V(!web && !sceneKind);
        BrightnessSlider.Visibility = BrightnessLabel.Visibility = SaturationSlider.Visibility = SaturationLabel.Visibility = V(!web);
        LookHeader.Visibility = ResetLink.Visibility = V(!web);
        CreditLink.Visibility = V(w.Credit.Length > 0);
        CreditLink.Content = w.Credit;
        CreditLink.NavigateUri = Uri.TryCreate(w.CreditUrl, UriKind.Absolute, out var cu) ? cu : null;
        BuildSceneParams(w);
        UpdateOptimize();
        FavoriteIcon.Glyph = w.FavoriteGlyph;
        _loadingDetails = false;

        // Preview: the real thing, muted, looping.
        if (sceneKind || web)
        {
            PreviewVideo.Source = null;
            PreviewVideo.Visibility = Visibility.Collapsed;
            PreviewImage.Visibility = Visibility.Visible;
            PreviewImage.Source = w.Thumbnail;
        }
        else if (video && File.Exists(w.Path))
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

    // Scene settings: one control per @param, saved as "param.<name>" and applied live.
    void BuildSceneParams(Wallpaper w)
    {
        SceneParams.Children.Clear();
        var meta = w.Meta;
        bool any = meta != null && meta.Params.Count > 0;
        SceneHeader.Visibility = SceneParams.Visibility = any ? Visibility.Visible : Visibility.Collapsed;
        if (!any) return;
        foreach (var p in meta!.Params)
        {
            var key = "param." + p.Name;
            w.Params.TryGetValue(key, out var saved);
            var row = new Grid { ColumnSpacing = 12 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(90) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.Children.Add(new TextBlock { Text = p.Label, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis });
            FrameworkElement control;
            if (p.IsColor)
            {
                var color = ParseColor(saved ?? p.Default);
                var swatch = new Microsoft.UI.Xaml.Shapes.Rectangle { Width = 22, Height = 22, RadiusX = 4, RadiusY = 4, Fill = new Microsoft.UI.Xaml.Media.SolidColorBrush(color) };
                var hex = new TextBlock { Text = ToHex(color), VerticalAlignment = VerticalAlignment.Center };
                var picker = new ColorPicker { Color = color, IsAlphaEnabled = false, IsMoreButtonVisible = false, IsColorChannelTextInputVisible = false };
                picker.ColorChanged += (_, e) =>
                {
                    swatch.Fill = new Microsoft.UI.Xaml.Media.SolidColorBrush(e.NewColor);
                    hex.Text = ToHex(e.NewColor);
                    w.Params[key] = ToHex(e.NewColor);
                    QueueSave();
                };
                var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
                content.Children.Add(swatch);
                content.Children.Add(hex);
                var btn = new Button { Content = content, HorizontalAlignment = HorizontalAlignment.Left, Flyout = new Flyout { Content = picker } };
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(btn, p.Label);
                control = btn;
            }
            else
            {
                double v = double.TryParse(saved ?? p.Default, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var d) ? d : p.Min;
                var slider = new Slider { Minimum = p.Min, Maximum = p.Max, StepFrequency = (p.Max - p.Min) / 100, Value = Math.Clamp(v, p.Min, p.Max) };
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(slider, p.Label);
                slider.ValueChanged += (_, e) =>
                {
                    w.Params[key] = e.NewValue.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture);
                    QueueSave();
                };
                control = slider;
            }
            Grid.SetColumn(control, 1);
            row.Children.Add(control);
            SceneParams.Children.Add(row);
        }
    }

    static Windows.UI.Color ParseColor(string hex)
    {
        hex = hex.TrimStart('#');
        if (hex.Length == 6 && uint.TryParse(hex, System.Globalization.NumberStyles.HexNumber, null, out var v))
            return Windows.UI.Color.FromArgb(255, (byte)(v >> 16), (byte)(v >> 8), (byte)v);
        return Windows.UI.Color.FromArgb(255, 128, 128, 128);
    }
    static string ToHex(Windows.UI.Color c) => $"#{c.R:x2}{c.G:x2}{c.B:x2}";

    void QueueSave()
    {
        _saveDebounce.Stop();
        _saveDebounce.Start();
    }

    // ------------------------------------------------------------ web pages
    async void AddWeb_Click(object sender, RoutedEventArgs e)
    {
        WebUrl.Text = "";
        WebDialog.XamlRoot = XamlRoot;
        if (await WebDialog.ShowAsync() != ContentDialogResult.Primary) return;
        var text = WebUrl.Text.Trim();
        if (text.Length == 0) return;
        var title = System.IO.Path.GetFileNameWithoutExtension(text);
        if (!File.Exists(text))
        {
            if (!text.Contains("://")) text = "https://" + text;
            if (!Uri.TryCreate(text, UriKind.Absolute, out var u) || u.Scheme is not ("http" or "https")) return;
            text = u.AbsoluteUri;
            title = u.Host;
        }
        var w = S.Import(text, title);
        S.Save();
        RebuildView();
        Gallery.SelectedItem = w;
    }

    async void BrowseHtml_Click(object sender, RoutedEventArgs e)
    {
        var picker = new Windows.Storage.Pickers.FileOpenPicker();
        WinRT.Interop.InitializeWithWindow.Initialize(picker, WinRT.Interop.WindowNative.GetWindowHandle(App.Window!));
        picker.FileTypeFilter.Add(".html");
        picker.FileTypeFilter.Add(".htm");
        var file = await picker.PickSingleFileAsync();
        if (file != null) WebUrl.Text = file.Path;
    }

    // ------------------------------------------------------------ measuring
    void Measure_Click(object sender, RoutedEventArgs e)
    {
        if (_selected == null) return;
        S.RequestMeasure(_selected);
        _measureStarted = DateTime.Now;
        UpdateMeasure();
    }

    DateTime _measureStarted = DateTime.MinValue;

    void UpdateMeasure()
    {
        var st = S.Status;
        bool busy = st.Measuring.Length > 0;
        bool mine = busy && _selected != null && st.Measuring == _selected.Id;
        bool waiting = !busy && (DateTime.Now - _measureStarted).TotalSeconds < 4;   // player picking it up
        MeasureBar.Visibility = mine || waiting ? Visibility.Visible : Visibility.Collapsed;
        MeasureBar.IsIndeterminate = waiting && !mine;
        MeasureBar.Value = st.MeasureProgress;
        MeasureButton.IsEnabled = !busy && !waiting && st.Running;
        MeasureText.Text = mine ? "Measuring… your wallpaper plays for a few seconds" : busy ? "Measuring another wallpaper…" : "";
        if (!busy && S.Settings.MeasureRequest.Length > 0 && !waiting)
        {
            // Finished: pick up the result and stop asking.
            S.LoadStats();
            S.ClearMeasureRequest();
            UpdateCost();
        }
    }

    // ------------------------------------------------------------ lighter copy
    const string OptimizeHint = "Makes a copy that fits your screen, so it uses less of your graphics card. Your file stays as it is.";
    Wallpaper? _optimizing;

    void UpdateOptimize(string? message = null)
    {
        if (_selected is not { } w) return;
        bool mine = _optimizing == w;
        OptimizePanel.Visibility = w.Kind == WallKind.Video ? Visibility.Visible : Visibility.Collapsed;
        OptimizeButton.IsEnabled = _optimizing == null && !w.Missing;
        OptimizeButton.Content = mine ? "Optimizing…" : w.Original.Length > 0 ? "Use the original again" : "Optimize";
        OptimizeBar.Visibility = mine ? Visibility.Visible : Visibility.Collapsed;
        OptimizeText.Text = message ?? (w.Original.Length > 0 ? "You're using a lighter copy made for your screen." : OptimizeHint);
    }

    async void Optimize_Click(object sender, RoutedEventArgs e)
    {
        if (_selected is not { } w || _optimizing != null) return;
        if (w.Original.Length > 0)
        {
            if (!File.Exists(w.Original)) { UpdateOptimize("The original file isn't there any more, so Stillframe keeps the copy."); return; }
            SwitchFile(w, w.Original, "");
            return;
        }
        _optimizing = w;
        OptimizeBar.Value = 0;
        UpdateOptimize();
        string? message = null;
        try
        {
            var made = await Optimizer.MakeAsync(w, new Progress<double>(p => OptimizeBar.Value = p));
            if (!S.Wallpapers.Contains(w)) return;   // removed meanwhile
            if (made is not { } copy) message = "This video already fits your screen. There's nothing to save.";
            else
            {
                if (w.Gpu is double before) message = $"Done. It used {before:0}% GPU before. Measuring the copy now…";
                (w.PixelWidth, w.PixelHeight) = (copy.w, copy.h);
                SwitchFile(w, copy.path, w.Path);
            }
        }
        catch (Exception ex) { App.LogCrash(ex); message = "Windows couldn't convert this video. Nothing was changed."; }
        finally { _optimizing = null; UpdateOptimize(_selected == w ? message : null); }
    }

    void SwitchFile(Wallpaper w, string path, string original)
    {
        w.Path = path;
        w.Original = original;
        if (original.Length == 0) _ = Thumbnails.LoadAsync(w, readProperties: true);   // its own size again
        w.Cpu = w.Gpu = null;
        S.RequestMeasure(w);   // saves too
        if (_selected == w) ShowDetails(w);
    }

    void UpdateCost()
    {
        var w = _selected;
        if (w == null) return;
        MeasurePanel.Visibility = w.Kind == WallKind.Image ? Visibility.Collapsed : Visibility.Visible;
        MeasureButton.Content = w.Cpu is null ? "Measure cost" : "Measure again";
        CostLabelText.Text = w.CostLabel;
        CostDot.Fill = w.CostBrush;
        CpuBar.Value = w.Cpu ?? 0;
        GpuBar.Value = w.Gpu ?? 0;
        CpuText.Text = w.Kind == WallKind.Image ? "0%" : w.Cpu is double c ? $"{c:0.0}%" : "–";
        GpuText.Text = w.Kind == WallKind.Image ? "0%" : w.Gpu is double g ? $"{g:0}%" : "–";
        CostHint.Text = w.Kind == WallKind.Web && w.Cpu is null
            ? "Web pages can be heavy. Set it as your wallpaper to see its real cost."
            : w.Kind == WallKind.Image
            ? "Images are drawn once, then use nothing."
            : w.Cpu is null
                ? "Not measured yet. Measuring plays it for about 10 seconds behind your windows."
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
        // Runs every 2 seconds: leave an unchanged list alone, or it closes while you're choosing.
        if (TargetBox.ItemsSource is List<TargetOption> shown && shown.Select(o => (o.Key, o.Label)).SequenceEqual(options.Select(o => (o.Key, o.Label)))) return;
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
