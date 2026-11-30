# Stillframe

**Your desktop, alive. Still the moment you play.**

Stillframe is a live wallpaper app for Windows 11, built for people who game. It plays videos, images and animated GIFs behind your desktop icons on every screen. The moment a game goes fullscreen, it unloads them completely, so the game gets your whole GPU.

## Features

**Library**
- Import videos (MP4, MOV, WMV, MKV, WebM), images (JPG, PNG, WebP and more) and animated GIFs. Click **Import** or drag files onto the window.
- Every wallpaper has a real thumbnail and a live preview. You can search, filter by type, and mark favorites.
- Each wallpaper has its own settings: **fit** (fill or show whole), **speed**, **volume**, **brightness** and **saturation**. Changes apply to your desktop as you drag the slider.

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
- Every wallpaper shows what it **actually costs on your PC** (CPU and GPU), measured while it plays and rated *Light*, *Medium* or *Heavy*. Pick beautiful wallpapers that don't hurt your frame rate.

## Measured on a laptop

| What's happening | CPU (one core) | GPU | RAM in use |
|---|---|---|---|
| 1080p 30 fps video playing | ~6–8 % | ~15 % (hardware video decoder) | ~95 MB |
| Maximized window covering it | 0 % | 0 % | paused |
| Covered for 2+ minutes | 0 % | 0 % | **~8 MB** (unloaded) |
| Fullscreen game | 0 % | 0 % | unloaded |
| Image wallpaper | 0 % | 0 % | drawn once |

4K videos cost more to decode than 1080p ones. On a 1080p screen, a 1080p video looks the same and costs less.

## How it's built

Stillframe has two parts:

- **The player**, `Stillframe.exe`. It's native C++ and is the only part that stays running. Video is decoded on the GPU by Windows Media Foundation and copied GPU-to-GPU onto the screen. One low-priority thread draws, and it blocks completely while nothing animates.
- **The app window**, `app\StillframeApp.exe`. It's built with WinUI 3, the same toolkit as the Windows 11 Settings app, and runs only while it's open. Closing it frees everything it used.

They share `%LOCALAPPDATA%\Stillframe\Stillframe.ini`. The window edits it and tells the player to reload.

## Safety

- **No elevation:** it installs per user and never asks for admin rights.
- **No network:** it makes no internet connections and has no telemetry.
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

## Roadmap

- **Discover:** browse free, properly licensed wallpapers inside the app.
- **Web and shader wallpapers**, plus wallpapers that react to music.
- **Mouse-interactive wallpapers.**
