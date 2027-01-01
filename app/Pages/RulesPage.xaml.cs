using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Stillframe;

public sealed class AppChoice
{
    public string Exe { get; init; } = "";
    public string Label { get; init; } = "";
}

public sealed partial class RulesPage : Page
{
    public static IList<Wallpaper> LibraryItems => Store.Instance.Wallpapers;
    readonly DispatcherTimer _saveDebounce = new() { Interval = TimeSpan.FromMilliseconds(300) };
    Store S => Store.Instance;

    public RulesPage()
    {
        InitializeComponent();
        RuleList.ItemsSource = S.Rules;
        _saveDebounce.Tick += (_, _) => { _saveDebounce.Stop(); S.Save(); };
        Loaded += (_, _) => { S.Rules.CollectionChanged += Rules_Changed; UpdateEmpty(); };
        Unloaded += (_, _) => S.Rules.CollectionChanged -= Rules_Changed;   // or every visit keeps an old page alive
    }

    void Rules_Changed(object? sender, System.Collections.Specialized.NotifyCollectionChangedEventArgs e) => UpdateEmpty();
    void UpdateEmpty() => NoRules.Visibility = S.Rules.Count == 0 ? Visibility.Visible : Visibility.Collapsed;

    void Rule_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (!IsLoaded) return;
        _saveDebounce.Stop();
        _saveDebounce.Start();
    }

    void Delete_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is Rule r) { S.Rules.Remove(r); S.Save(); }
    }

    // Open apps with a window, newest name first, without duplicates or Stillframe itself.
    static List<AppChoice> OpenApps()
    {
        var list = new List<AppChoice>();
        foreach (var p in Process.GetProcesses())
        {
            try
            {
                if (p.MainWindowHandle == IntPtr.Zero || string.IsNullOrEmpty(p.MainWindowTitle)) continue;
                var exe = p.ProcessName + ".exe";
                if (exe.StartsWith("Stillframe", StringComparison.OrdinalIgnoreCase) || list.Any(a => a.Exe.Equals(exe, StringComparison.OrdinalIgnoreCase))) continue;
                var title = p.MainWindowTitle.Length > 40 ? p.MainWindowTitle[..40] + "…" : p.MainWindowTitle;
                list.Add(new AppChoice { Exe = exe.ToLowerInvariant(), Label = $"{title}  ({exe})" });
            }
            catch { }
            finally { p.Dispose(); }
        }
        return list.OrderBy(a => a.Label).ToList();
    }

    async void Add_Click(object sender, RoutedEventArgs e)
    {
        AppBox.ItemsSource = OpenApps();
        AppBox.SelectedIndex = -1;
        ActionBox.SelectedIndex = 0;
        AddDialog.XamlRoot = XamlRoot;
        if (await AddDialog.ShowAsync() != ContentDialogResult.Primary) return;
        if (AppBox.SelectedItem is not AppChoice app) return;
        if (S.Rules.Any(r => r.Exe.Equals(app.Exe, StringComparison.OrdinalIgnoreCase))) return;
        S.Rules.Add(new Rule { Exe = app.Exe, Action = ActionBox.SelectedIndex, Wallpaper = S.Wallpapers.FirstOrDefault() });
        S.Save();
    }

    async void Browse_Click(object sender, RoutedEventArgs e)
    {
        var picker = new Windows.Storage.Pickers.FileOpenPicker();
        WinRT.Interop.InitializeWithWindow.Initialize(picker, WinRT.Interop.WindowNative.GetWindowHandle(App.Window!));
        picker.FileTypeFilter.Add(".exe");
        var file = await picker.PickSingleFileAsync();
        if (file == null) return;
        var exe = System.IO.Path.GetFileName(file.Path).ToLowerInvariant();
        var items = (AppBox.ItemsSource as List<AppChoice>) ?? new List<AppChoice>();
        var choice = items.FirstOrDefault(a => a.Exe == exe) ?? new AppChoice { Exe = exe, Label = exe };
        if (!items.Contains(choice)) { items.Insert(0, choice); AppBox.ItemsSource = null; AppBox.ItemsSource = items; }
        AppBox.SelectedItem = choice;
    }
}
