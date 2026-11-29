# Lull

**A live video wallpaper for Windows 11 that steps aside when you play.**

Lull plays any video as your desktop wallpaper. When a game or other fullscreen app opens, Lull unloads the video completely: decoding stops, GPU memory is released, and Lull uses no CPU or GPU until you're back on the desktop.

## Measured on a laptop (1080p, 30 fps video)

| What's happening | CPU (one core) | GPU | Memory |
|---|---|---|---|
| Wallpaper playing | ~6–8 % | ~15 % (hardware video decoder) | ~95 MB |
| Maximized window covering the desktop | **0 %** | **0 %** | paused |
| Fullscreen game | **0 %** | **0 %** | **~50 MB**, decoder and GPU memory released |

## How it stays light

- **Hardware decoding.** Video is decoded on the GPU through Windows Media Foundation, and each frame is copied GPU-to-GPU onto the screen. Lull includes no browser engine or video player.
- **30 fps cap by default.** A wallpaper doesn't need more, and the cap halves the work for 60 fps videos. You can change it in the settings file.
- **Nothing runs while paused.** The render thread blocks completely. While a game is running, Lull wakes only when you switch windows.
- **Polite to games.** Lull runs at below-normal priority in Windows *Efficiency mode*.
- **Pauses automatically.** Lull pauses when a maximized window covers the desktop, when you're on battery or battery saver (optional), when the PC is locked, and when the screen is off.
- **Explorer is left alone.** Lull only places a window behind your desktop icons and never loads anything into Explorer.

## Install

Download `Lull-Setup.exe` from [Releases](../../releases) and run it. Lull installs for your user only and doesn't need admin rights. The first time it runs, it asks you to choose a video.

To remove Lull, go to *Settings → Apps → Installed apps → Lull → Uninstall*. Your normal wallpaper comes back.

## Use

Click the moon icon in the tray to:

- **Choose video...** Any MP4 (H.264/H.265), MOV or WMV works. MKV and WebM work if Windows has the codecs.
- **Pause**
- **Sound** (off by default)
- **Pause on battery**
- **Start with Windows**

You can also run `Lull.exe "C:\path\to\video.mp4"`, or right-click a video and choose *Open with → Lull*.

Settings are stored in `%LOCALAPPDATA%\Lull\Lull.ini`:

```ini
video = C:\Videos\rain.mp4
sound = false
pause_on_battery = true
paused = false
# Highest frame rate Lull will draw (5-60)
max_fps = 30
```

## Limits (v1)

- The video plays on the **main monitor** only.
- Videos only: no web pages or interactive scenes.

## Build from source

You need Visual Studio 2022 or newer with the C++ desktop workload. Run:

```
build.bat
```

To build the installer, install [Inno Setup 6](https://jrsoftware.org/isinfo.php) and run:

```
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\Lull.iss
```
