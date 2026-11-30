using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Stillframe;

public sealed partial class PlaylistsPage : Page
{
    readonly DispatcherTimer _saveDebounce = new() { Interval = TimeSpan.FromMilliseconds(400) };
    readonly List<WeakReference<TimePicker>> _timePickers = new();
    Playlist? _current;
    bool _loading;
    Store S => Store.Instance;

    public PlaylistsPage()
    {
        InitializeComponent();
        List.ItemsSource = S.Playlists;
        _saveDebounce.Tick += (_, _) => { _saveDebounce.Stop(); S.Save(); };
        Loaded += (_, _) =>
        {
            RefreshTargets();
            if (S.Playlists.Count > 0 && List.SelectedItem == null) List.SelectedIndex = 0;
            Show(List.SelectedItem as Playlist);
        };
    }

    void Show(Playlist? p)
    {
        _current = p;
        Editor.Visibility = p == null ? Visibility.Collapsed : Visibility.Visible;
        ListEmpty.Visibility = S.Playlists.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        if (p == null) return;
        _loading = true;
        NameBox.Text = p.Name;
        ModeBox.SelectedIndex = p.TimeOfDay ? 1 : 0;
        IntervalBox.Value = p.IntervalMinutes;
        ShuffleBox.IsOn = p.Shuffle;
        Entries.ItemsSource = p.Entries;
        _loading = false;
        UpdateModeUi();
    }

    void UpdateModeUi()
    {
        bool tod = _current?.TimeOfDay == true;
        IntervalPanel.Visibility = tod ? Visibility.Collapsed : Visibility.Visible;
        TimeHint.Visibility = tod ? Visibility.Visible : Visibility.Collapsed;
        _timePickers.RemoveAll(r => !r.TryGetTarget(out _));
        foreach (var r in _timePickers) if (r.TryGetTarget(out var tp)) tp.Visibility = tod ? Visibility.Visible : Visibility.Collapsed;
    }

    void Changed()
    {
        if (_loading || _current == null) return;
        _current.RefreshSummary();
        _saveDebounce.Stop();
        _saveDebounce.Start();
    }

    void RefreshTargets()
    {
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
        TargetBox.SelectedIndex = 0;
    }

    void List_SelectionChanged(object sender, SelectionChangedEventArgs e) => Show(List.SelectedItem as Playlist);

    void New_Click(object sender, RoutedEventArgs e)
    {
        var p = new Playlist { Id = "p" + Guid.NewGuid().ToString("N")[..8], Name = $"Playlist {S.Playlists.Count + 1}", IntervalMinutes = 30 };
        S.Playlists.Add(p);
        S.Save();
        List.SelectedItem = p;
        NameBox.Focus(FocusState.Programmatic);
        NameBox.SelectAll();
    }

    void Name_TextChanged(object sender, TextChangedEventArgs e)
    {
        if (_loading || _current == null) return;
        _current.Name = NameBox.Text.Trim().Length > 0 ? NameBox.Text.Trim() : "Playlist";
        Changed();
    }

    void Mode_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_current == null || _loading) return;
        _current.TimeOfDay = ModeBox.SelectedIndex == 1;
        if (_current.TimeOfDay)
        {
            // Give fresh entries sensible, evenly spread start times.
            var n = _current.Entries.Count;
            if (n > 0 && _current.Entries.Select(x => x.Start).Distinct().Count() < n)
                for (int i = 0; i < n; i++) _current.Entries[i].Start = TimeSpan.FromMinutes(Math.Round(24 * 60.0 * i / n / 15) * 15);
        }
        UpdateModeUi();
        Changed();
    }

    void Interval_Changed(NumberBox sender, NumberBoxValueChangedEventArgs args)
    {
        if (_current == null || double.IsNaN(args.NewValue)) return;
        _current.IntervalMinutes = Math.Clamp(args.NewValue, 1, 1440);
        Changed();
    }

    void Shuffle_Toggled(object sender, RoutedEventArgs e)
    {
        if (_current == null) return;
        _current.Shuffle = ShuffleBox.IsOn;
        Changed();
    }

    void TimePicker_Loaded(object sender, RoutedEventArgs e)
    {
        var tp = (TimePicker)sender;
        _timePickers.Add(new WeakReference<TimePicker>(tp));
        tp.Visibility = _current?.TimeOfDay == true ? Visibility.Visible : Visibility.Collapsed;
    }

    void Time_Changed(object sender, TimePickerValueChangedEventArgs e) => Changed();
    void Entries_Reordered(ListViewBase sender, DragItemsCompletedEventArgs args) => Changed();

    void RemoveEntry_Click(object sender, RoutedEventArgs e)
    {
        if (_current == null || (sender as FrameworkElement)?.Tag is not PlaylistEntry entry) return;
        _current.Entries.Remove(entry);
        Changed();
    }

    async void AddItems_Click(object sender, RoutedEventArgs e)
    {
        if (_current == null) return;
        PickGrid.ItemsSource = S.Wallpapers.ToList();
        PickDialog.XamlRoot = XamlRoot;
        if (await PickDialog.ShowAsync() != ContentDialogResult.Primary) return;
        foreach (Wallpaper w in PickGrid.SelectedItems)
        {
            var start = _current.Entries.Count == 0 ? TimeSpan.Zero : _current.Entries[^1].Start.Add(TimeSpan.FromHours(3));
            if (start.TotalHours >= 24) start = TimeSpan.FromHours(23);
            _current.Entries.Add(new PlaylistEntry { Wallpaper = w, Start = start });
        }
        Changed();
    }

    void Start_Click(object sender, RoutedEventArgs e)
    {
        if (_current == null || _current.Entries.Count == 0 || TargetBox.SelectedItem is not TargetOption t) return;
        _saveDebounce.Stop();
        S.ApplyPlaylist(_current, t.Key);
    }

    void Delete_Click(object sender, RoutedEventArgs e)
    {
        DeleteFlyout.Hide();
        if (_current == null) return;
        var p = _current;
        foreach (var k in S.ScreenPlaylist.Where(kv => kv.Value == p.Id).Select(kv => kv.Key).ToList()) S.ScreenPlaylist.Remove(k);
        if (S.SpanPlaylist == p.Id) S.SpanPlaylist = "";
        S.Playlists.Remove(p);
        S.Save();
        List.SelectedIndex = S.Playlists.Count > 0 ? 0 : -1;
        Show(List.SelectedItem as Playlist);
    }
}
