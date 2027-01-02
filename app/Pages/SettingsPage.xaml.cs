using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Win32;

namespace Stillframe;

public sealed partial class SettingsPage : Page
{
    const string RunKey = @"SOFTWARE\Microsoft\Windows\CurrentVersion\Run";
    bool _loading = true;
    Store S => Store.Instance;

    public SettingsPage()
    {
        InitializeComponent();
        var st = S.Settings;
        GameBox.SelectedIndex = st.FreeAllScreens ? 0 : 1;
        FpsBox.SelectedIndex = st.MaxFps switch { <= 15 => 0, <= 24 => 1, <= 30 => 2, _ => 3 };
        MaxBox.IsOn = st.PauseWhenMaximized;
        BatteryBox.IsOn = st.PauseOnBattery;
        SoundBox.IsOn = st.Sound;
        PauseBox.IsOn = st.Paused;
        ColorsBox.IsOn = st.MatchColors;
        using (var k = Registry.CurrentUser.OpenSubKey(RunKey)) StartupBox.IsOn = k?.GetValue("Stillframe") != null;
        VersionText.Text = $"Stillframe {typeof(App).Assembly.GetName().Version?.ToString(3)}";
        AboutIcon.Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri(System.IO.Path.Combine(AppContext.BaseDirectory, "Assets", "Stillframe.ico")));
        _loading = false;
        // Paused from the tray while this page is open
        Loaded += (_, _) => S.StatusChanged += ShowPaused;
        Unloaded += (_, _) => S.StatusChanged -= ShowPaused;
    }

    void ShowPaused()
    {
        _loading = true;
        PauseBox.IsOn = S.Settings.Paused;
        _loading = false;
    }

    void Push()
    {
        if (_loading) return;
        var st = S.Settings;
        st.FreeAllScreens = GameBox.SelectedIndex != 1;
        st.MaxFps = int.Parse((string)((ComboBoxItem)FpsBox.SelectedItem).Tag);
        st.PauseWhenMaximized = MaxBox.IsOn;
        st.PauseOnBattery = BatteryBox.IsOn;
        st.Sound = SoundBox.IsOn;
        st.Paused = PauseBox.IsOn;
        st.MatchColors = ColorsBox.IsOn;
        S.Save();
    }

    void Changed(object sender, SelectionChangedEventArgs e) => Push();
    void Toggled(object sender, RoutedEventArgs e) => Push();

    void Startup_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        using var k = Registry.CurrentUser.CreateSubKey(RunKey);
        if (StartupBox.IsOn) k.SetValue("Stillframe", $"\"{S.PlayerExe}\" --minimized");
        else k.DeleteValue("Stillframe", false);
    }

    async void UpdateCheck_Click(object sender, RoutedEventArgs e)
    {
        if (App.Window == null) return;
        UpdateCheck.IsEnabled = false;
        AboutHint.Text = "Checking…";
        AboutHint.Text = await App.Window.CheckForUpdateAsync();
        UpdateCheck.IsEnabled = true;
    }

    void DataFolder_Click(object sender, RoutedEventArgs e) =>
        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(S.DataDir) { UseShellExecute = true });

    // Fills in the versions, which the person sees and can change before posting. Nothing is sent from here.
    void Feedback_Click(object sender, RoutedEventArgs e)
    {
        var body = "What happened, or what would you like to see?\n\n\n\nIf the app crashed: Settings > Open data folder > app-errors.log has the details. " +
                   $"Check it for anything private before you paste it here.\n\n{VersionText.Text}, Windows {Environment.OSVersion.Version}";
        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(
            "https://github.com/Somesh-Thakur/Stillframe/issues/new?body=" + Uri.EscapeDataString(body)) { UseShellExecute = true });
    }

    void Quit_Click(object sender, RoutedEventArgs e)
    {
        S.QuitPlayer();
        App.Window?.Close();
    }
}
