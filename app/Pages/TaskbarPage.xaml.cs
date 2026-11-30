using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace Stillframe;

public sealed partial class TaskbarPage : Page
{
    TaskbarSettings _t = new();
    bool _loading = true;
    readonly DispatcherTimer _saveDebounce = new() { Interval = TimeSpan.FromMilliseconds(250) };
    readonly DispatcherTimer _stateTimer = new() { Interval = TimeSpan.FromSeconds(2) };
    Store S => Store.Instance;

    public TaskbarPage()
    {
        InitializeComponent();
        _saveDebounce.Tick += (_, _) => { _saveDebounce.Stop(); _t.Save(); };
        _stateTimer.Tick += (_, _) => UpdateState();
        Loaded += (_, _) => { LoadValues(); _stateTimer.Start(); };
        Unloaded += (_, _) => _stateTimer.Stop();
    }

    void LoadValues()
    {
        _loading = true;
        _t = TaskbarSettings.Load();
        EnableBox.IsOn = S.Settings.TaskbarEnabled;
        Select(EdgePicker, _t.Position);
        Select(StylePicker, _t.Transparency);
        AlignBox.SelectedIndex = TaskbarSettings.IconsLeft ? 1 : 0;
        AlphaSlider.Value = Math.Round(_t.TintAlpha / 2.55);
        var c = ParseColor(_t.TintColor);
        TintPicker.Color = c;
        TintSwatch.Fill = new SolidColorBrush(c);
        DayBox.IsOn = _t.ClockShowDay;
        CompactBox.IsOn = _t.CompactTray;
        HubBox.SelectedIndex = _t.HubPlacement == "beside_clock" ? 1 : 0;
        _loading = false;
        UpdateEnabledUi();
        UpdateState();
    }

    static void Select(GridView g, string tag)
    {
        foreach (var item in g.Items.OfType<GridViewItem>())
            if ((item.Tag as string) == tag) { g.SelectedItem = item; return; }
        g.SelectedIndex = 0;
    }

    void UpdateEnabledUi()
    {
        Options.Opacity = EnableBox.IsOn ? 1 : 0.5;
        Options.IsHitTestVisible = EnableBox.IsOn;
        bool glass = _t.Transparency is "acrylic" or "blur" or "tinted";
        TintRow.Visibility = glass ? Visibility.Visible : Visibility.Collapsed;
        HubRow.Visibility = CompactBox.IsOn ? Visibility.Visible : Visibility.Collapsed;
    }

    void UpdateState()
    {
        bool running = TaskbarSettings.EngineRunning;
        EngineState.Text = !EnableBox.IsOn ? "Off. Your taskbar looks like normal Windows."
                         : running ? "On. Uses almost nothing: it only wakes up when Windows changes the taskbar."
                         : "Starting…";
        var notice = TaskbarSettings.ReadNotice();
        if (!string.IsNullOrEmpty(notice))
        {
            var lines = notice.Split('\n', 2);
            Notice.Title = lines[0].Trim();
            Notice.Message = lines.Length > 1 ? lines[1].Trim() : "";
            Notice.IsOpen = true;
        }
    }

    void Notice_Closed(InfoBar sender, InfoBarClosedEventArgs args) => TaskbarSettings.ClearNotice();

    void Enable_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        S.Settings.TaskbarEnabled = EnableBox.IsOn;
        S.Save();   // the player starts or stops the taskbar engine
        UpdateEnabledUi();
        UpdateState();
    }

    void Push()
    {
        if (_loading) return;
        _t.Position = (EdgePicker.SelectedItem as GridViewItem)?.Tag as string ?? "bottom";
        _t.Transparency = (StylePicker.SelectedItem as GridViewItem)?.Tag as string ?? "clear";
        _t.TintAlpha = (int)Math.Round(AlphaSlider.Value * 2.55);
        _t.ClockShowDay = DayBox.IsOn;
        _t.CompactTray = CompactBox.IsOn;
        _t.HubPlacement = (HubBox.SelectedItem as ComboBoxItem)?.Tag as string ?? "opposite";
        bool left = AlignBox.SelectedIndex == 1;
        if (left != TaskbarSettings.IconsLeft) TaskbarSettings.IconsLeft = left;
        UpdateEnabledUi();
        _saveDebounce.Stop();
        _saveDebounce.Start();
    }

    void Changed(object sender, SelectionChangedEventArgs e) => Push();
    void Toggled(object sender, RoutedEventArgs e) => Push();
    void Alpha_Changed(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e) => Push();

    void Tint_Changed(ColorPicker sender, ColorChangedEventArgs args)
    {
        TintSwatch.Fill = new SolidColorBrush(args.NewColor);
        _t.TintColor = $"#{args.NewColor.R:X2}{args.NewColor.G:X2}{args.NewColor.B:X2}";
        Push();
    }

    static Windows.UI.Color ParseColor(string hex)
    {
        hex = hex.TrimStart('#');
        return hex.Length == 6 && uint.TryParse(hex, System.Globalization.NumberStyles.HexNumber, null, out var v)
            ? Windows.UI.Color.FromArgb(255, (byte)(v >> 16), (byte)(v >> 8), (byte)v)
            : Windows.UI.Color.FromArgb(255, 15, 23, 42);
    }
}
