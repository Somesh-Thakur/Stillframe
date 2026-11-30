# Stillframe

**Your desktop, alive. Still the moment you play.**

Stillframe is a live wallpaper app for Windows 11, built for people who game. It plays videos, images, animated GIFs, animated **scenes** and **web pages** behind your desktop icons on every screen. The moment a game goes fullscreen, it unloads them completely, so the game gets your whole GPU.

## Features

**Library**
- Import videos (MP4, MOV, WMV, MKV, WebM), images (JPG, PNG, WebP and more) and animated GIFs. Click **Import** or drag files onto the window.
- Every wallpaper has a real thumbnail and a live preview. You can search, filter by type, and mark favorites.
- Each wallpaper has its own settings: **fit** (fill or show whole), **speed**, **volume**, **brightness** and **saturation**. Changes apply to your desktop as you drag the slider.

**Discover**
- **Scenes:** eight original animated scenes come built in: Aurora, Synthwave, Pulse ring, Warp, Fireflies, Lava lamp, Liquid and Dusk ocean. Each is a few kilobytes, runs on your GPU, and has its own colours and settings. Some **react to the music** playing on your PC, and some **follow your mouse**.
- **Free HD videos from Pexels:** search thousands of videos and download them straight into your library, with the creator credited. This needs a free Pexels API key. The key is stored encrypted on your PC (Windows DPAPI) and only ever sent to Pexels.

**Web wallpapers**
- Use any web page or local `.html` file as a wallpaper. It runs in Microsoft Edge's engine (WebView2) in its own process. That process is suspended when paused and closed completely while you game.

**Taskbar** (built in)
- Make the taskbar part of your wallpaper: **Clear** (fully see-through), **Acrylic**, **Blur**, **Tinted** or the Windows default.
- Move it to **any edge** (top, bottom, left or right) straight away, with icons left-aligned (Windows 10 style) or centred.
- Show the **day on the clock**, or hide the tray clutter behind one **Hub** button.
- It uses almost nothing: it only wakes when Windows changes the taskbar. Quitting Stillframe puts the normal taskbar back.

**Screens**
- Put a different wallpaper on every screen, use one on **all screens**, or **stretch** one across all of them.

**Playlists**
- Rotate wallpapers **every few minutes** (shuffle optional) or **by time of day**, for example calm in the morning and neon at night.

**App rules**
- While a chosen app is in front, Stillframe can **free everything**, **pause**, or **switch wallpaper**. Use this for windowed games, OBS, video editors and anything else.

**Built for gaming**
- **Fullscreen games are detected automatically**, both exclusive and borderless. Wallpapers are unloaded, decoders and GPU memory are released, and Stillframe does no work until you're back.
- You choose whether a game frees **every screen** or **only the one it's on**.
- A screen covered by a maximized window pauses. After **2 minutes** hidden, it unloads too and gives its memory back.
- Stillframe also pauses on battery or battery saver, when the PC is locked, and when the screen is off.
- It runs at below-normal priority in Windows **Efficiency mode**.

**Cost meter**
- Every wallpaper shows what it **actually costs on your PC** (CPU and GPU), rated *Light*, *Medium* or *Heavy*. Click **Measure cost** and Stillframe plays it for about 10 seconds behind your windows and measures it. New wallpapers are measured automatically when you set them.

## Measured on a laptop

| What's happening | CPU (one core) | GPU | RAM in use |
|---|---|---|---|
| 1080p 30 fps video playing | ~6–8 % | ~15 % (hardware video decoder) | ~95 MB |
| Maximized window covering it | 0 % | 0 % | paused |
| Covered for 2+ minutes | 0 % | 0 % | **~8 MB** (unloaded) |
| Fullscreen game | 0 % | 0 % | unloaded |
| Image wallpaper | 0 % | 0 % | drawn once |
| Scene playing (Pulse ring, 1080p) | ~2.5 % | ~0.3 % | ~50 MB |

4K videos cost more to decode than 1080p ones. On a 1080p screen, a 1080p video looks the same and costs less.

## How it's built

Stillframe has two parts:

- **The player**, `Stillframe.exe`. It's native C++ and is the only part that stays running. Video is decoded on the GPU by Windows Media Foundation and copied GPU-to-GPU onto the screen. One low-priority thread draws, and it blocks completely while nothing animates.
- **The app window**, `app\StillframeApp.exe`. It's built with WinUI 3, the same toolkit as the Windows 11 Settings app, and runs only while it's open. Closing it frees everything it used.

They share `%LOCALAPPDATA%\Stillframe\Stillframe.ini`. The window edits it and tells the player to reload.

## Safety

- **No elevation:** it installs per user and never asks for admin rights.
- **No network in the background:** the player never connects to the internet, and there's no telemetry. The app window goes online only when you browse **Pexels** videos, or when you use a web page from the internet as a wallpaper.
- **Music listening stays local:** for music-reactive scenes, the player reads your PC's sound output (WASAPI loopback) only while such a scene is on screen. Audio is turned into 16 volume levels in memory and never recorded or sent anywhere.
- **Never touches Explorer's code:** it doesn't inject into or load anything inside Explorer. It only places windows behind your icons.
- **Hardened player build:** Control Flow Guard, CET shadow-stack compatibility, ASLR (high entropy), DEP, `/sdl` and `/GS`. Microsoft's static analyzer (`/analyze`) reports no warnings in its code.
- **Scanned:** release files are scanned with Microsoft Defender before publishing.

### About the SmartScreen warning

The installer isn't code-signed yet, so Windows SmartScreen shows "Windows protected your PC" the first time. Click **More info → Run anyway**.

Signing the installer (for example with Azure Trusted Signing) or publishing on the Microsoft Store removes the warning. You can also send any release file to Microsoft for a free malware review at <https://www.microsoft.com/wdsi/filesubmission>.

## Install

Download `Stillframe-Setup.exe` from [Releases](../../releases) and run it. Stillframe was called *Lull* before version 1.1, and it takes over Lull's wallpaper automatically.

To remove Stillframe, go to *Settings → Apps → Installed apps → Stillframe → Uninstall*. Your normal wallpaper comes back.

## Build from source

You need Visual Studio 2022 or newer, with the **C++ desktop** and **.NET desktop** workloads and the .NET 10 SDK.

```
make-dist.bat                                              REM player + app window -> dist\
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\Stillframe.iss
```

`build.bat analyze` builds only the player and runs Microsoft's static code analysis.

## Make your own scene

A scene is a small HLSL file that defines one function. Put it anywhere and drag it into Stillframe:

```hlsl
// @name   My scene
// @desc   What it looks like
// @audio                                  (optional: reacts to music)
// @param  tint  color #7c6cff      "Colour"
// @param  speed float 1.0 0.1 3.0  "Speed"

float3 scene(float2 uv, float2 px)        // uv: 0..1, origin bottom-left
{
    float wave = 0.5 + 0.5 * sin(uv.x * 10 + iTime * P_speed);
    return P_tint * wave * (0.6 + iBass);  // iBass, iLevel, audio(0..15), iMouse, iTime, iResolution
}
```

Helpers you can use: `hash21`, `noise2`, `fbm` and `hsv2rgb`. Each setting appears in the app automatically as `P_<name>`.

## Roadmap

- Clicks and other mouse input for web wallpapers.
- A community gallery for sharing scenes.
