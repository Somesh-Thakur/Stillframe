# Stillframe

**Your desktop, alive. Still the moment you play.**

Stillframe is a live video wallpaper for Windows 11 that is built for gamers. Each screen plays its own video. When a game goes fullscreen, Stillframe unloads the video completely, so there's no decoding, no GPU memory in use and no CPU or GPU work until you're back on the desktop.

*(Stillframe was briefly called Lull. It takes over a Lull video and settings automatically.)*

## Features

- **One video per screen.** Click a screen in the map to give it its own video, or apply one video to every screen.
- **Game mode.** A fullscreen game, whether exclusive or borderless, frees every screen. You can switch this to free only the screen the game is on.
- **Smart pausing.** A screen pauses when a maximized window covers it. You can also pause everything on battery or battery saver, and Stillframe always pauses when the PC is locked or the screen is off.
- **Fill or Whole.** *Fill* crops the video to fill the screen. *Whole* shows the entire video with black bars.
- **FPS cap.** Choose 15, 24, 30 or 60. The default is 30, which halves the work for 60 fps videos.
- **Sound.** Off by default. When on, it plays from the main screen only.
- **Start with Windows**, **Open with → Stillframe** for video files, and a tray icon.

## Measured cost (laptop, 1080p 30 fps video, one screen)

| What's happening | CPU (one core) | GPU | Memory |
|---|---|---|---|
| Wallpaper playing | ~6–8 % | ~15 % (hardware video decoder) | ~95 MB |
| Maximized window covering it | **0 %** | **0 %** | paused |
| Fullscreen game | **0 %** | **0 %** | **~50 MB**, decoder and GPU memory released |

Each additional screen that is playing adds its own decoding work.

## Safety

- **No elevation.** Stillframe installs for your user only and never asks for admin rights.
- **No network access.** Stillframe makes no internet connections and contains no telemetry.
- **Explorer is left alone.** Stillframe never loads code into Explorer or any other process. It only places windows behind your desktop icons.
- **Hardened build.** The exe is built with Control Flow Guard, CET shadow-stack compatibility, ASLR (high entropy), DEP, `/sdl` and `/GS` checks. Microsoft's static analyzer (`/analyze`) reports no warnings in Stillframe's code.
- **Scanned.** Microsoft Defender scanned the release files before publishing.

### About the SmartScreen warning

The installer isn't code-signed yet, so Windows SmartScreen shows "Windows protected your PC" the first time. Click **More info → Run anyway**. The warning goes away when the app is either:

- **Code-signed**, for example with Azure Trusted Signing (about $10/month) or an OV certificate. The warning then fades as downloads build reputation.
- **Published on the Microsoft Store.** Store apps install with no warning at all.

You can also send any release file to Microsoft for a free malware review at <https://www.microsoft.com/wdsi/filesubmission>.

## Install

Download `Stillframe-Setup.exe` from [Releases](../../releases) and run it. The Stillframe window opens so you can choose a video for each screen.

To remove Stillframe, go to *Settings → Apps → Installed apps → Stillframe → Uninstall*. Your normal wallpaper comes back.

## Build from source

You need Visual Studio 2022 or newer with the C++ desktop workload. Run:

```
build.bat            REM build Stillframe.exe
build.bat analyze    REM build and run Microsoft's static code analysis
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\Stillframe.iss
```
