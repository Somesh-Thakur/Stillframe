using Microsoft.UI.Xaml;

namespace Stillframe;

public partial class App : Application
{
    public static MainWindow? Window { get; private set; }

    public App()
    {
        InitializeComponent();
        UnhandledException += (_, e) =>
        {
            LogCrash(e.Exception);
            e.Handled = true;   // keep the window alive; the error is in the log
        };
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        Store.Instance.EnsurePlayerRunning();
        Window = new MainWindow();
        Window.Activate();
    }

    public static void LogCrash(Exception? ex)
    {
        if (ex == null) return;
        try
        {
            var path = System.IO.Path.Combine(Store.Instance.DataDir, "app-errors.log");
            File.AppendAllText(path, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss}  {ex}\r\n\r\n");
        }
        catch { }
    }
}
