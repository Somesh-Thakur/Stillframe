using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;

namespace Stillframe;

// Custom entry point: the single-instance check happens before WinUI starts, so a second
// launch just brings the open window forward and exits cleanly.
public static class Program
{
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string? cls, string title);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);

    static Mutex? _single;

    [STAThread]
    static int Main(string[] args)
    {
        _single = new Mutex(true, @"Local\StillframeAppWindow_v1", out bool first);
        if (!first)
        {
            for (int i = 0; i < 20; i++)
            {
                var h = FindWindowW(null, "Stillframe");
                if (h != IntPtr.Zero)
                {
                    if (IsIconic(h)) ShowWindow(h, 9 /* SW_RESTORE */);
                    SetForegroundWindow(h);
                    break;
                }
                Thread.Sleep(100);   // the first window may still be opening
            }
            return 0;
        }

        AppDomain.CurrentDomain.UnhandledException += (_, e) => App.LogCrash(e.ExceptionObject as Exception);
        TaskScheduler.UnobservedTaskException += (_, e) => { App.LogCrash(e.Exception); e.SetObserved(); };

        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(p =>
        {
            var context = new DispatcherQueueSynchronizationContext(DispatcherQueue.GetForCurrentThread());
            SynchronizationContext.SetSynchronizationContext(context);
            _ = new App();
        });
        return 0;
    }
}
