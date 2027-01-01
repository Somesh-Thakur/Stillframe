<p align="center">
  <img src="docs/assets/icon.png" width="88" alt="Stillframe icon">
</p>

<h1 align="center">Stillframe</h1>

<p align="center"><b>Live wallpapers for Windows 11 that step aside when you play.</b></p>

<p align="center">
  <a href="https://github.com/Somesh-Thakur/Stillframe/releases/latest"><img src="https://img.shields.io/github/v/release/Somesh-Thakur/Stillframe?style=flat-square&color=b7a6f2&label=download" alt="Latest release"></a>
  <a href="https://github.com/Somesh-Thakur/Stillframe/releases"><img src="https://img.shields.io/github/downloads/Somesh-Thakur/Stillframe/total?style=flat-square&color=2e3a6e" alt="Downloads"></a>
  <img src="https://img.shields.io/badge/Windows%2011-64--bit-2e3a6e?style=flat-square" alt="Windows 11, 64-bit">
  <a href="LICENSE"><img src="https://img.shields.io/github/license/Somesh-Thakur/Stillframe?style=flat-square&color=2e3a6e" alt="MIT license"></a>
</p>

<p align="center">
  <a href="https://someshthakur.tech/Stillframe/"><b>Website</b></a> ·
  <a href="https://github.com/Somesh-Thakur/Stillframe/releases/latest/download/Stillframe-Setup.exe"><b>Download</b></a> ·
  <a href="#install">Install</a> ·
  <a href="#make-your-own-scene">Make a scene</a>
</p>

<p align="center">
  <img src="docs/assets/discover.png" alt="Stillframe's Discover page with the built-in wallpapers" width="860">
</p>

Stillframe plays videos, images, GIFs, animated scenes and web pages behind your desktop icons, on every screen. The moment a game goes fullscreen, it unloads them completely, so the game gets your whole CPU and GPU. It also makes the taskbar see-through, so the wallpaper shows from edge to edge.

## Why Stillframe

- **Zero cost while you game.** Fullscreen games (exclusive or borderless) are detected automatically. No game list, no setup.
- **Tiny native player.** The part that stays running is a small C++ program. The app window only runs while it's open.
- **Shows its real cost.** Every wallpaper is measured on your PC and rated Light, Medium or Heavy.
- **See-through taskbar built in.** Clear, acrylic, blur or tinted, on any edge of the screen.
- **Free and open source.** No ads, no accounts, no telemetry.

## Features

| | |
|---|---|
| **Any wallpaper** | Videos (MP4, MKV, WebM, MOV, WMV, AVI), images, GIFs and web pages. Drag them in, or search thousands of free HD videos from Pexels inside the app. |
| **Built-in wallpapers** | Four original loops, modelled, lit and rendered in Blender: Ferrofluid, Fluted glass, Raked sand and Satin. |
| **Your own scenes** | Write a small shader and use it as a wallpaper. It can react to the music playing on your PC or follow your mouse. |
| **Every screen** | A different wallpaper per monitor, one on all of them, or one stretched across all of them. |
| **Playlists** | Change the wallpaper every few minutes, or by time of day. |
| **App rules** | While a chosen app is in front, free everything, pause, or switch wallpaper. Handy for windowed games, OBS and video editors. |
| **Taskbar** | Clear, acrylic, blur, tinted or the Windows default. Any edge, icons on the left or centred, the day on the clock, and an optional compact tray. |
| **Optimize** | One click makes a lighter copy of a heavy video, sized for your screen. Your original file isn't touched. |
| **Mouse pointers** | Glass, chrome, pearl, clay, neon, pixel, solid and dark pointers in any colour, or your own `.cur` and `.ani` files. One click brings your old pointers back. |
| **Windows colours** | If you turn it on, the Windows accent colour follows your wallpaper. |
| **Look and playback** | Per-wallpaper fit, speed, volume, brightness and saturation, applied live as you drag. |

<p align="center">
  <img src="docs/assets/taskbar.png" alt="Taskbar settings" width="49%">
  <img src="docs/assets/pointers.png" alt="Mouse pointer styles" width="49%">
</p>

## When it stops working

| What's happening | What Stillframe does |
|---|---|
| A game goes fullscreen | Unloads every wallpaper and releases GPU memory (or only the game's screen, if you prefer) |
| A window is maximized | Pauses that screen. After 2 minutes, unloads it too |
| On battery or battery saver | Pauses |
| PC locked or screen off | Pauses |

Measured on a laptop: a 1080p video costs about 6 to 8% of one CPU core and about 15% GPU (hardware decoding). The built-in wallpapers cost under 1% of the whole CPU and 14 to 16% of an Intel integrated GPU at 2560 × 1600. While paused or unloaded, the cost is 0%, and an unloaded player uses about 8 MB of RAM.

## Install

**Installer:** download [Stillframe-Setup.exe](https://github.com/Somesh-Thakur/Stillframe/releases/latest/download/Stillframe-Setup.exe) and run it. It installs for your account only and never asks for admin rights.

**winget** (no SmartScreen warning; the package is waiting for Microsoft's review):

```
winget install SomeshThakur.Stillframe
```

> **"Windows protected your PC"?** The installer isn't code-signed yet, so SmartScreen warns about it until enough people have downloaded it. Click **More info**, then **Run anyway**. [SIGNING.md](SIGNING.md) explains the plan to remove the warning. You only see it once: later versions install from the **Update** button in the app.

To uninstall, go to *Settings > Apps > Installed apps > Stillframe > Uninstall*. Your normal wallpaper and taskbar come back.

## Safety and privacy

- **No admin rights.** It installs and runs as your user.
- **No background internet.** The player never goes online, and there's no telemetry. The app window asks GitHub for a newer version when you open it, and connects to Pexels when you browse videos there. A web wallpaper loads the page you chose.
- **Locked-down web wallpapers.** They can't open pop-ups, download files, launch other apps, or use your camera, microphone or location.
- **Music stays local.** Music-reactive scenes read your PC's sound output only while they're on screen. The sound is turned into 16 volume levels in memory and never recorded or sent anywhere.
- **The taskbar add-on is contained.** To style the taskbar, a small add-on runs inside Explorer. If it ever hits an error, it stops instead of crashing Explorer. If Explorer restarts twice right after it loads, it switches itself off for that Windows build. Turning the taskbar option off puts the normal taskbar back.
- **Hardened and scanned.** Control Flow Guard, CET shadow stack, ASLR, DEP, `/sdl` and `/GS`. Microsoft's static analyzer reports no warnings, no NuGet package has a known vulnerability, and every release is scanned with Microsoft Defender.

## How it's built

| Part | What it is |
|---|---|
| `Stillframe.exe` | The player: native C++, Media Foundation for GPU video decoding, Direct3D 11 for scenes. One low-priority thread that sleeps whenever nothing animates. |
| `app\StillframeApp.exe` | The window: WinUI 3 (.NET 10). Runs only while it's open. |
| `StillframeWeb.exe` | Hosts web wallpapers in WebView2, in a separate process that's suspended when paused. |
| `taskbar\` | The taskbar engine, run by the player. |

## Build from source

You need Visual Studio 2022 or newer, with the **C++ desktop** workload, the .NET 10 SDK and [Inno Setup 6](https://jrsoftware.org/isinfo.php).

```
build-installer.bat
```

This builds everything into `dist\` and creates `installer\Output\Stillframe-Setup.exe`. `build.bat analyze` builds only the player and runs static analysis. The taskbar engine is built from a sibling `..\Ledge` folder when it's there. Without it, the build leaves the taskbar feature out.

## Make your own scene

A scene is a small HLSL file with one function. Save it anywhere and drag it into Stillframe:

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

Helpers: `hash21`, `hash22`, `noise2`, `fbm`, `hsv2rgb` and `filmic`. Add `// @lines 900` to a heavy scene to draw at most 900 lines and let Windows scale it up, and `// @fps 20` to a slow one. Each `@param` shows up in the app as a setting and in your code as `P_<name>`.

## Roadmap

- Mouse clicks for web wallpapers
- A community gallery for sharing scenes

## License

[MIT](LICENSE). Videos in Discover come from [Pexels](https://www.pexels.com) and stay under the Pexels license.
