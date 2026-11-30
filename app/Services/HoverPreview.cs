using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Media.Core;
using Windows.Media.Playback;

namespace Stillframe;

/// Plays a muted, looping preview inside a thumbnail while the mouse rests on it.
/// Only one preview exists at a time, and it starts after a short pause so that
/// moving the mouse across a grid doesn't load anything.
public sealed class HoverPreview
{
    readonly DispatcherTimer _delay = new() { Interval = TimeSpan.FromMilliseconds(350) };
    Panel? _pendingHost, _host;
    Uri? _pendingUri;
    bool _pendingIsGif;
    FrameworkElement? _element;
    MediaPlayer? _player;

    public HoverPreview()
    {
        _delay.Tick += (_, _) => { _delay.Stop(); Start(); };
    }


    public void Enter(Panel host, Uri uri, bool isGif = false)
    {
        if (_host == host && _element != null) return;
        Stop();
        _pendingHost = host;
        _pendingUri = uri;
        _pendingIsGif = isGif;
        _delay.Start();
    }

    public void Exit(Panel host)
    {
        if (_pendingHost == host || _host == host) Stop();
    }

    void Start()
    {
        if (_pendingHost == null || _pendingUri == null) return;
        var host = _pendingHost;
        FrameworkElement el;
        if (_pendingIsGif)
        {
            el = new Image { Source = new BitmapImage(_pendingUri) { DecodePixelWidth = 480 }, Stretch = Stretch.UniformToFill, IsHitTestVisible = false };
        }
        else
        {
            var mpe = new MediaPlayerElement { Stretch = Stretch.UniformToFill, IsHitTestVisible = false, Opacity = 0 };
            mpe.OpacityTransition = new ScalarTransition { Duration = TimeSpan.FromMilliseconds(200) };
            _player = new MediaPlayer { IsMuted = true, IsLoopingEnabled = true, AutoPlay = true, RealTimePlayback = true };
            _player.MediaOpened += (_, _) => mpe.DispatcherQueue.TryEnqueue(() => mpe.Opacity = 1);   // fade in once ready
            _player.Source = MediaSource.CreateFromUri(_pendingUri);
            mpe.SetMediaPlayer(_player);
            el = mpe;
        }
        // Sit just above the thumbnail image, below any badges.
        var thumb = host.Children.OfType<Image>().FirstOrDefault();
        int index = thumb == null ? host.Children.Count : host.Children.IndexOf(thumb) + 1;
        host.Children.Insert(index, el);
        _element = el;
        _host = host;
        _pendingHost = null;
        _pendingUri = null;
    }

    public void Stop()
    {
        _delay.Stop();
        _pendingHost = null;
        _pendingUri = null;
        if (_element != null)
        {
            if (_element is MediaPlayerElement mpe) mpe.SetMediaPlayer(null);
            _host?.Children.Remove(_element);
            _element = null;
        }
        if (_player != null)
        {
            _player.Source = null;
            _player.Dispose();
            _player = null;
        }
        _host = null;
    }
}
