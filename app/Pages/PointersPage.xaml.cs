using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Color = Windows.UI.Color;

namespace Stillframe;

public sealed class PointerCard : Observable
{
    public PointerStyle Style { get; init; }
    public string Name => Style.ToString();
    public string UseLabel => $"Use {Name} pointers";
    ImageSource? _preview;
    public ImageSource? Preview { get => _preview; set => Set(ref _preview, value); }
}

public sealed partial class PointersPage : Page
{
    static readonly (string name, uint rgb)[] Presets =
        { ("Clear", 0xD5DCE6), ("Blue", 0x2F7BFF), ("Cyan", 0x13C4D6), ("Green", 0x2FBF5B), ("Yellow", 0xF2B705), ("Orange", 0xFF7A2F), ("Red", 0xE8394A), ("Pink", 0xF0569D), ("Purple", 0x8B5CF6) };
    static readonly string[] Shown = { "Arrow", "Hand", "IBeam", "Arrow", "Hand", "Wait" };   // three on light, three on dark

    readonly List<PointerCard> _cards = Enum.GetValues<PointerStyle>().Select(s => new PointerCard { Style = s }).ToList();
    Color _color;

    public PointersPage()
    {
        InitializeComponent();
        Styles.ItemsSource = _cards;
        foreach (var (name, rgb) in Presets)
        {
            var c = Color.FromArgb(255, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb);
            var b = new Button { Width = 32, Height = 32, Padding = new Thickness(0), Content = new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 18, Height = 18, Fill = new SolidColorBrush(c) } };
            AutomationProperties.SetName(b, name);
            ToolTipService.SetToolTip(b, name);
            b.Click += (_, _) => Picker.Color = c;
            Swatches.Items.Add(b);
        }
        Picker.Color = Color.FromArgb(255, 0x2F, 0x7B, 0xFF);
        Loaded += (_, _) => RestoreButton.IsEnabled = Pointers.InUse;
    }

    void Picker_ColorChanged(ColorPicker sender, ColorChangedEventArgs e)
    {
        _color = e.NewColor;
        foreach (var card in _cards) _ = Draw(card, _color);
    }

    async Task Draw(PointerCard card, Color color)
    {
        var all = await Task.Run(() => color == _color ? Strip(card.Style, color) : null);   // dragging in the picker: only the last colour counts
        if (all == null || color != _color) return;
        var bmp = new WriteableBitmap(Size * Shown.Length, Size);
        using (var s = bmp.PixelBuffer.AsStream()) s.Write(all);
        card.Preview = bmp;
    }

    // Six pointers side by side, drawn at twice the size they're shown so they're sharp on a scaled screen
    const int Size = 96;
    static byte[] Strip(PointerStyle style, Color color)
    {
        const int n = Size;
        var all = new byte[n * n * 4 * Shown.Length];
        for (int k = 0; k < Shown.Length; k++)
        {
            var px = Pointers.Render(Shown[k], style, color, n, 6);
            for (int i = 0; i < px.Length; i += 4) for (int j = 0; j < 3; j++) px[i + j] = (byte)(px[i + j] * px[i + 3] / 255);   // XAML wants premultiplied
            for (int y = 0; y < n; y++) Array.Copy(px, y * n * 4, all, (y * Shown.Length + k) * n * 4, n * 4);
        }
        return all;
    }

    async void Use_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: PointerCard card } button) return;
        var color = _color;
        button.IsEnabled = false;
        await Try(() => Task.Run(() => Pointers.Apply(card.Style, color)));
        button.IsEnabled = true;
    }

    async void Own_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is not string role) return;
        var picker = new Windows.Storage.Pickers.FileOpenPicker();
        WinRT.Interop.InitializeWithWindow.Initialize(picker, WinRT.Interop.WindowNative.GetWindowHandle(App.Window!));
        picker.FileTypeFilter.Add(".cur");
        picker.FileTypeFilter.Add(".ani");
        if (await picker.PickSingleFileAsync() is { } file) await Try(() => Task.Run(() => Pointers.ApplyFile(role, file.Path)));
    }

    async void Restore_Click(object sender, RoutedEventArgs e) => await Try(() => Task.Run(Pointers.Restore));

    async Task Try(Func<Task> work)
    {
        Problem.IsOpen = false;
        try { await work(); }
        catch (Exception ex) { App.LogCrash(ex); Problem.Message = "Windows didn't accept the pointers. Nothing else was changed."; Problem.IsOpen = true; }
        RestoreButton.IsEnabled = Pointers.InUse;
    }
}
