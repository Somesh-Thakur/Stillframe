using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace Stillframe;

public sealed partial class MainWindow : Window
{
    readonly DispatcherTimer _statusTimer = new() { Interval = TimeSpan.FromSeconds(2) };

    public MainWindow()
    {
        InitializeComponent();
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        var icon = System.IO.Path.Combine(AppContext.BaseDirectory, "Assets", "Stillframe.ico");
        AppWindow.SetIcon(icon);
        TitleIcon.Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri(icon));
        AppWindow.TitleBar.PreferredHeightOption = TitleBarHeightOption.Tall;

        // Fixed size, centred, scaled for the monitor's DPI (smaller only if the screen can't fit it).
        var scale = GetDpiForWindow(WinRT.Interop.WindowNative.GetWindowHandle(this)) / 96.0;
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        int w = Math.Min((int)(1280 * scale), area.Width - 40), h = Math.Min((int)(820 * scale), area.Height - 40);
        AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(area.X + (area.Width - w) / 2, area.Y + (area.Height - h) / 2, w, h));

        Store.Instance.ReadStatus();
        Store.Instance.Load();
        Store.Instance.StatusChanged += UpdateStatusBar;
        UpdateStatusBar();
        _statusTimer.Tick += (_, _) => { Store.Instance.ReadStatus(); Store.Instance.LoadStats(); };
        _statusTimer.Start();

        // One fixed size: the layout is designed for it, so no resizing and no maximize button.
        if (AppWindow.Presenter is OverlappedPresenter op)
        {
            op.IsResizable = false;
            op.IsMaximizable = false;
            op.IsMinimizable = false;   // our own minimize button replaces it (see MainWindow.xaml)
        }

        // "--page taskbar" (from the Hub button's Settings) opens straight on that page.
        var startPage = Environment.GetCommandLineArgs().SkipWhile(a => a != "--page").Skip(1).FirstOrDefault();
        var startItem = Nav.MenuItems.OfType<NavigationViewItem>().FirstOrDefault(i => (i.Tag as string) == startPage);
        Nav.SelectedItem = startItem ?? Nav.MenuItems.OfType<NavigationViewItem>().First();
        Closed += (_, _) => _statusTimer.Stop();
        _ = CheckForUpdateAsync();
        Activated += (_, e) =>
        {
            // Pick up changes made from the tray (pause) while the window was in the background.
            if (e.WindowActivationState != WindowActivationState.Deactivated) Store.Instance.ReadStatus();
        };
    }

    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr hwnd);
    [System.Runtime.InteropServices.DllImport("user32.dll")] static extern bool ShowWindow(IntPtr hwnd, int cmd);

    void Minimize_Click(object sender, RoutedEventArgs e) =>
        ShowWindow(WinRT.Interop.WindowNative.GetWindowHandle(this), 6 /* SW_MINIMIZE */);

    Update? _update;

    /// Shows the Update button when there's a newer version. Returns what happened, for the Settings page.
    public async Task<string> CheckForUpdateAsync()
    {
        try { _update = await Updater.CheckAsync(); }
        catch (Exception) { return "Couldn't check for updates. Are you online?"; }
        if (_update == null) return "You have the latest version.";
        UpdateButton.Content = $"Update to {_update.Version}";
        UpdateNotes.NavigateUri = new Uri(_update.PageUrl);
        UpdatePanel.Visibility = Visibility.Visible;
        return $"Version {_update.Version} is ready. Click Update at the bottom of the window.";
    }

    async void Update_Click(object sender, RoutedEventArgs e)
    {
        if (_update == null) return;
        UpdateButton.IsEnabled = false;
        UpdateError.Text = "";
        try
        {
            await Updater.InstallAsync(_update, new Progress<double>(p => UpdateButton.Content = p < 1 ? $"Downloading {p * 100:0}%" : "Installing…"));
            Close();   // the installer opens Stillframe again when it's done
        }
        catch (Exception ex)
        {
            App.LogCrash(ex);
            UpdateError.Text = "The update didn't work. Try again, or get it from What's new.";
            UpdateButton.Content = $"Update to {_update.Version}";
            UpdateButton.IsEnabled = true;
        }
    }

    void Nav_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        var page = args.IsSettingsSelected ? typeof(SettingsPage) : (args.SelectedItemContainer?.Tag as string) switch
        {
            "playlists" => typeof(PlaylistsPage),
            "discover" => typeof(DiscoverPage),
            "pointers" => typeof(PointersPage),
            "taskbar" => typeof(TaskbarPage),
            "rules" => typeof(RulesPage),
            _ => typeof(LibraryPage),
        };
        if (ContentFrame.CurrentSourcePageType != page) ContentFrame.Navigate(page);
    }

    void UpdateStatusBar()
    {
        var st = Store.Instance.Status;
        var screens = st.Screens.Where(s => s.Id != "__span__").ToList();
        int playing = st.Screens.Count(s => s.State == "playing");
        int paused = st.Screens.Count(s => s.State == "paused");
        string text; Brush dot;
        if (!st.Running) { text = "Stillframe isn't running"; dot = Res("SystemFillColorCriticalBrush"); }
        else if (Store.Instance.Settings.Paused) { text = "Paused"; dot = Res("SystemFillColorCautionBrush"); }
        else if (st.Game) { text = "Resting while you play"; dot = Res("SystemFillColorNeutralBrush"); }
        else if (st.Span && playing > 0) { text = "Playing across all screens"; dot = Res("SystemFillColorSuccessBrush"); }
        else if (playing > 0) { text = screens.Count > 1 ? $"Playing on {playing} of {screens.Count} screens" : "Playing"; dot = Res("SystemFillColorSuccessBrush"); }
        else if (paused > 0) { text = "Paused behind your windows"; dot = Res("SystemFillColorCautionBrush"); }
        else { text = "No wallpaper set"; dot = Res("SystemFillColorNeutralBrush"); }
        StatusText.Text = text;
        StatusDot.Fill = dot;
        GameText.Text = st.Game ? "Fullscreen app: wallpapers unloaded" :
                        st.Rule.Length > 0 ? $"App rule active: {st.Rule}" : "Game mode ready";
        CostText.Text = st.Running ? $"Stillframe right now: {st.Cpu:0.0}% CPU  ·  {st.Gpu:0}% GPU" : "";
    }

    static Brush Res(string key) => (Brush)Application.Current.Resources[key];
}
