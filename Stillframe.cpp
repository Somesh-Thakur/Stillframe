// Stillframe player - the always-running part of Stillframe.
//
// It shows wallpapers (video, image, animated GIF) behind the desktop icons on every screen
// and gets out of the way when you play:
//   * a fullscreen game (exclusive or borderless) UNLOADS wallpapers: decoders, textures
//     and the GPU device are released and nothing runs until you're back on the desktop;
//   * a maximized window pauses the screen it covers; battery, lock and screen-off pause all;
//   * per-app rules can unload, pause or switch wallpaper while a given app is in focus.
// Video is hardware-decoded by Media Foundation and copied GPU-to-GPU; one low-priority
// render thread draws at most max_fps and blocks completely while nothing animates.
//
// The Stillframe app window (StillframeApp.exe) edits %LOCALAPPDATA%\Stillframe\Stillframe.ini
// and posts "Stillframe.Reload". The player writes status.ini and stats.ini for the window.
// Stillframe never injects into Explorer and makes no network connections.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wtsapi32.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <wincodec.h>
#include <pdh.h>
#include <set>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <stdio.h>
#include <time.h>
#include "SceneEngine.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "pdh.lib")

// ===========================================================================
// Constants
// ===========================================================================
#define WM_TRAYICON   (WM_APP + 1)
#define WM_SF_EVAL    (WM_APP + 2)
#define WM_SF_FORMAT  (WM_APP + 3)   // wParam = engine serial
#define WM_SF_ERROR   (WM_APP + 4)   // wParam = engine serial, lParam = HRESULT

#define TIMER_RECHECK  1             // 1.5 s, only while a wallpaper is on screen
#define TIMER_PLAYLIST 2             // 30 s, only when a playlist is in use
#define TIMER_STATS    3             // 5 s, only while something animates
#define TIMER_MEASURE  4             // 1 s, only while measuring a wallpaper's cost
#define RECHECK_MS     1500

static const wchar_t* APP_NAME    = L"Stillframe";
static const wchar_t* MAIN_CLASS  = L"StillframeMain_v1";
static const wchar_t* VIDEO_CLASS = L"StillframeVideo_v1";
static const wchar_t* APP_MUTEX   = L"Local\\StillframeMutex_v1";
static const wchar_t* RUN_KEY     = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* SPAN_ID     = L"__span__";

enum class PlayState { Unloaded, Paused, Playing };
enum class Kind { None, Video, Image, Gif, Scene, Web };

template <typename T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

static std::wstring Trim(const std::wstring& s)
{
    size_t b = s.find_first_not_of(L" \t\r\n"), e = s.find_last_not_of(L" \t\r\n");
    return (b == std::wstring::npos) ? L"" : s.substr(b, e - b + 1);
}
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(towlower(c)); return s; }
static bool ParseBool(const std::wstring& v) { auto l = Lower(v); return l == L"true" || l == L"1" || l == L"yes" || l == L"on"; }
static double ParseNum(const std::wstring& v, double def, double lo, double hi)
{
    if (v.empty()) return def;
    double d = _wtof(v.c_str());
    return std::min(hi, std::max(lo, d));
}
static bool FileExists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static std::wstring FileNameOf(const std::wstring& p)
{
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}
static std::wstring StemOf(const std::wstring& p)
{
    std::wstring n = FileNameOf(p);
    size_t dot = n.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? n : n.substr(0, dot);
}
static std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep)
{
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= s.size())
    {
        size_t e = s.find(sep, start);
        if (e == std::wstring::npos) e = s.size();
        std::wstring part = Trim(s.substr(start, e - start));
        if (!part.empty()) out.push_back(part);
        start = e + 1;
    }
    return out;
}
static Kind KindFromPath(const std::wstring& path)
{
    size_t dot = path.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : Lower(path.substr(dot));
    if (path.rfind(L"http://", 0) == 0 || path.rfind(L"https://", 0) == 0) return Kind::Web;
    if (ext == L".html" || ext == L".htm") return Kind::Web;
    if (ext == L".hlsl" || ext == L".sfscene") return Kind::Scene;
    if (ext == L".gif") return Kind::Gif;
    if (ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".bmp" || ext == L".webp" || ext == L".jxr" || ext == L".tif" || ext == L".tiff")
        return Kind::Image;
    return Kind::Video;
}

// ===========================================================================
// Config (written by the Stillframe app window; the player only reads it)
// ===========================================================================
struct Wallpaper
{
    std::wstring id, path, title;
    Kind   kind = Kind::Video;
    bool   fill = true;            // false = show whole picture with bars
    double speed = 1.0, volume = 0.5, brightness = 1.0, saturation = 1.0;
    std::map<std::wstring, std::wstring> extra;   // scene settings ("param.<name>")
};

struct Playlist
{
    std::wstring id;
    std::vector<std::wstring> items;
    bool timeOfDay = false;        // false = rotate every intervalMin
    int  intervalMin = 30;
    std::vector<int> startMinutes; // time-of-day mode: minute of day for each item
    bool shuffle = false;
};

struct Rule { std::wstring exe; std::wstring action; std::wstring wallpaper; };

struct Config
{
    bool   sound = false, userPaused = false, pauseOnBattery = true, pauseWhenMaximized = true;
    bool   freeAllScreens = true;  // fullscreen game frees every screen (else only its own)
    bool   matchColors = false;    // Windows accent colour follows the main screen's wallpaper
    bool   taskbar = true;         // run the bundled taskbar engine (Ledge); on unless turned off
    std::wstring measure;          // wallpaper id the app asked us to measure
    int    maxFps = 30;
    std::wstring spanWallpaper, spanPlaylist;
    std::map<std::wstring, Wallpaper> wallpapers;
    std::map<std::wstring, std::wstring> screenWallpaper, screenPlaylist;
    std::map<std::wstring, Playlist> playlists;
    std::vector<Rule> rules;
};

static Config  g_cfg;
static wchar_t g_dataDir[MAX_PATH];
static wchar_t g_iniPath[MAX_PATH];
static wchar_t g_exePath[MAX_PATH];

using IniData = std::vector<std::pair<std::wstring, std::map<std::wstring, std::wstring>>>;

static IniData ReadIni(const wchar_t* path)
{
    IniData data;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"r, ccs=UTF-8") != 0 || !f) return data;
    data.push_back({ L"", {} });
    wchar_t line[4096];
    while (fgetws(line, 4096, f))
    {
        std::wstring s = Trim(line);
        if (s.empty() || s[0] == L'#' || s[0] == L';') continue;
        if (s.front() == L'[' && s.back() == L']') { data.push_back({ Trim(s.substr(1, s.size() - 2)), {} }); continue; }
        size_t eq = s.find(L'=');
        if (eq == std::wstring::npos) continue;
        data.back().second[Lower(Trim(s.substr(0, eq)))] = Trim(s.substr(eq + 1));
    }
    fclose(f);
    return data;
}

// Write to a temporary file and swap it in, so a crash or a full disk never leaves half a library.
static bool WriteIni(const std::wstring& path, const IniData& data)
{
    std::wstring tmp = path + L".player.tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"w, ccs=UTF-8") != 0 || !f) return false;
    for (auto& [sec, kv] : data)
    {
        if (sec.empty() && kv.empty()) continue;
        if (!sec.empty()) fwprintf(f, L"[%s]\n", sec.c_str());
        for (auto& [k, v] : kv) fwprintf(f, L"%s = %s\n", k.c_str(), v.c_str());
        fwprintf(f, L"\n");
    }
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

static std::wstring Get(const std::map<std::wstring, std::wstring>& m, const wchar_t* k)
{
    auto it = m.find(k);
    return it == m.end() ? L"" : it->second;
}

static void LoadConfig()
{
    Config c;
    for (auto& [section, kv] : ReadIni(g_iniPath))
    {
        std::wstring head = Lower(section), name;
        size_t sp = section.find(L' ');
        if (sp != std::wstring::npos) { head = Lower(section.substr(0, sp)); name = Trim(section.substr(sp + 1)); }

        if (head == L"settings")
        {
            c.sound              = ParseBool(Get(kv, L"sound"));
            c.userPaused         = ParseBool(Get(kv, L"paused"));
            c.pauseOnBattery     = Get(kv, L"pause_on_battery").empty() ? true : ParseBool(Get(kv, L"pause_on_battery"));
            c.pauseWhenMaximized = Get(kv, L"pause_when_maximized").empty() ? true : ParseBool(Get(kv, L"pause_when_maximized"));
            c.freeAllScreens     = Lower(Get(kv, L"game_mode")) != L"screen";
            c.maxFps             = static_cast<int>(ParseNum(Get(kv, L"max_fps"), 30, 5, 60));
            c.spanWallpaper      = Get(kv, L"span");
            c.spanPlaylist       = Get(kv, L"span_playlist");
            c.taskbar            = Get(kv, L"taskbar").empty() ? true : ParseBool(Get(kv, L"taskbar"));
            c.measure            = Get(kv, L"measure");
            c.matchColors        = ParseBool(Get(kv, L"match_colors"));
        }
        else if (head == L"wallpaper" && !name.empty())
        {
            Wallpaper w;
            w.id = name;
            w.path = Get(kv, L"path");
            w.title = Get(kv, L"title");
            std::wstring t = Lower(Get(kv, L"type"));
            w.kind = t == L"image" ? Kind::Image : t == L"gif" ? Kind::Gif : t == L"video" ? Kind::Video :
                     t == L"scene" ? Kind::Scene : t == L"web" ? Kind::Web : KindFromPath(w.path);
            for (auto& [k, v] : kv) if (k.rfind(L"param.", 0) == 0) w.extra[k] = v;
            w.fill = Lower(Get(kv, L"fit")) != L"fit";
            w.speed = ParseNum(Get(kv, L"speed"), 1.0, 0.25, 4.0);
            w.volume = ParseNum(Get(kv, L"volume"), 0.5, 0.0, 1.0);
            w.brightness = ParseNum(Get(kv, L"brightness"), 1.0, 0.2, 1.6);
            w.saturation = ParseNum(Get(kv, L"saturation"), 1.0, 0.0, 2.0);
            if (!w.path.empty()) c.wallpapers[w.id] = w;
        }
        else if (head == L"screen" && !name.empty())
        {
            c.screenWallpaper[name] = Get(kv, L"wallpaper");
            c.screenPlaylist[name] = Get(kv, L"playlist");
        }
        else if (head == L"playlist" && !name.empty())
        {
            Playlist p;
            p.id = name;
            p.items = Split(Get(kv, L"items"), L'|');
            p.timeOfDay = Lower(Get(kv, L"mode")) == L"timeofday";
            p.intervalMin = static_cast<int>(ParseNum(Get(kv, L"interval"), 30, 1, 24 * 60));
            p.shuffle = ParseBool(Get(kv, L"shuffle"));
            for (auto& t : Split(Get(kv, L"times"), L'|'))
            {
                int h = 0, m = 0;
                if (swscanf_s(t.c_str(), L"%d:%d", &h, &m) == 2) p.startMinutes.push_back(std::clamp(h, 0, 23) * 60 + std::clamp(m, 0, 59));
            }
            if (!p.items.empty()) c.playlists[p.id] = p;
        }
        else if (head == L"rule")
        {
            Rule r{ Lower(Get(kv, L"exe")), Lower(Get(kv, L"action")), Get(kv, L"wallpaper") };
            if (!r.exe.empty()) c.rules.push_back(r);
        }
    }
    g_cfg = std::move(c);
}

// Upgrade older Stillframe 1.1 / Lull settings into the library format.
static void MigrateOldConfig(const wchar_t* localAppData)
{
    if (GetFileAttributesW(g_iniPath) == INVALID_FILE_ATTRIBUTES)
    {
        // Lull 1.0 -> copy its video onto the main screen.
        wchar_t lull[MAX_PATH];
        _snwprintf_s(lull, MAX_PATH, _TRUNCATE, L"%s\\Lull\\Lull.ini", localAppData);
        for (auto& [sec, kv] : ReadIni(lull))
        {
            std::wstring v = Get(kv, L"video");
            if (v.empty()) continue;
            MONITORINFOEXW mi = {}; mi.cbSize = sizeof(mi);
            GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
            FILE* f = nullptr;
            if (_wfopen_s(&f, g_iniPath, L"w, ccs=UTF-8") == 0 && f)
            {
                fwprintf(f, L"[settings]\n\n[wallpaper w1]\npath = %s\ntitle = %s\n\n[screen %s]\nwallpaper = w1\n",
                    v.c_str(), StemOf(v).c_str(), mi.szDevice);
                fclose(f);
            }
        }
        return;
    }
    // Stillframe 1.1 used flat "key = value" lines with "screen \\.\DISPLAY1 = path".
    IniData data = ReadIni(g_iniPath);
    if (data.size() != 1) return;   // already sectioned
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_iniPath, L"r, ccs=UTF-8") != 0 || !f) return;
    std::vector<std::pair<std::wstring, std::wstring>> screens;
    std::map<std::wstring, std::wstring> settings;
    wchar_t line[4096];
    while (fgetws(line, 4096, f))
    {
        std::wstring s = Trim(line);
        size_t eq = s.find(L'=');
        if (s.empty() || s[0] == L'#' || eq == std::wstring::npos) continue;
        std::wstring k = Trim(s.substr(0, eq)), v = Trim(s.substr(eq + 1));
        if (k.rfind(L"screen ", 0) == 0) screens.push_back({ Trim(k.substr(7)), v });
        else settings[k] = v;
    }
    fclose(f);
    if (_wfopen_s(&f, g_iniPath, L"w, ccs=UTF-8") != 0 || !f) return;
    fwprintf(f, L"[settings]\n");
    for (auto& [k, v] : settings) fwprintf(f, L"%s = %s\n", k.c_str(), v.c_str());
    std::map<std::wstring, std::wstring> idForPath;
    int n = 0;
    for (auto& [scr, path] : screens)
        if (!idForPath.count(path))
        {
            idForPath[path] = L"w" + std::to_wstring(++n);
            fwprintf(f, L"\n[wallpaper %s]\npath = %s\ntitle = %s\n", idForPath[path].c_str(), path.c_str(), StemOf(path).c_str());
        }
    for (auto& [scr, path] : screens)
        fwprintf(f, L"\n[screen %s]\nwallpaper = %s\n", scr.c_str(), idForPath[path].c_str());
    fclose(f);
}

// ===========================================================================
// Screens and what they show
// ===========================================================================
struct GifFrame { std::vector<uint32_t> pixels; UINT delayMs; };

struct Screen
{
    std::wstring id;                 // \\.\DISPLAY1, or SPAN_ID for the spanning window
    HMONITOR     mon = nullptr;
    RECT         rc = {};
    bool         primary = false;
    int          number = 0;

    HWND             wnd = nullptr;
    IDXGISwapChain1* swap = nullptr;
    volatile LONG    needResize = 0;
    volatile LONG    needRedraw = 0;  // draw once more (static content, resize, settings change)

    // Content
    std::wstring     wallId;          // what's loaded now
    Wallpaper        wall;            // copy of its settings
    Kind             kind = Kind::None;
    PlayState        state = PlayState::Unloaded;
    bool             failed = false;
    std::wstring     failedPath;

    IMFMediaEngine*  engine = nullptr;
    UINT             serial = 0;
    UINT             vw = 0, vh = 0;
    double           resumeAt = 0.0;
    std::wstring     resumeFor;       // wallpaper id resumeAt belongs to

    ID3D11Texture2D*          srcTex = nullptr;    // image / gif frame / video intermediate
    ID3D11ShaderResourceView* srcSrv = nullptr;
    UINT                      srcW = 0, srcH = 0;

    std::vector<GifFrame> gif;
    size_t     gifIndex = 0;

    // Scene
    ID3D11PixelShader* scenePS = nullptr;
    scene::Meta        sceneMeta;
    float              sceneParams[8][4] = {};
    double             sceneTime = 0;      // advances only while playing (so pausing freezes it)
    ULONGLONG          sceneLastTick = 0;
    float              sceneFrame = 0;

    // Web (separate StillframeWeb.exe host)
    HANDLE             webProc = nullptr;
    HWND               webWnd = nullptr;
    ULONGLONG  gifNextTick = 0;

    ULONGLONG    pausedSince = 0;     // when this screen last stopped animating

    // Playlist rotation
    std::wstring playlistId;
    size_t       playlistPos = 0;
    ULONGLONG    playlistSwitchAt = 0;
};

static std::vector<std::unique_ptr<Screen>> g_screens;   // real monitors
static std::unique_ptr<Screen> g_span;                   // one window across all monitors
static CRITICAL_SECTION g_lock;
static UINT g_nextSerial = 1;

static HINSTANCE g_hInst = nullptr;
static HWND      g_hwnd = nullptr;
static HICON     g_iconSmall = nullptr;
static UINT      g_wmTaskbarCreated = 0, g_wmReload = 0;
static HWINEVENTHOOK g_hookFg = nullptr, g_hookMin = nullptr;
static HPOWERNOTIFY  g_displayNotify = nullptr;

static bool g_locked = false, g_displayOff = false, g_gameRunning = false;

// "Measure cost": play one wallpaper on the main screen for a few seconds, even behind
// windows, and record what it costs. Requested by the app via [settings] measure = <id>.
static std::wstring g_measureId;
static std::wstring g_measureDoneFor;     // request already served (so a reload doesn't repeat it)
static int g_measureTicks = 0, g_measureTotal = 10;
static double g_measureCpu = 0, g_measureGpu = 0;
static int g_measureSamples = 0;
static const Rule* g_activeRule = nullptr;
static std::wstring g_activeRuleExe;

static ID3D11Device*         g_d3d = nullptr;
static ID3D11DeviceContext*  g_ctx = nullptr;
static IMFDXGIDeviceManager* g_dxgiMgr = nullptr;
static UINT                  g_dxgiToken = 0;
static ID3D11VertexShader*   g_vs = nullptr;
static ID3D11PixelShader*    g_ps = nullptr;
static ID3D11Buffer*         g_cb = nullptr;
static ID3D11SamplerState*   g_sampler = nullptr;
static ID3D11ShaderResourceView* g_noise = nullptr;    // random values for scenes
static ID3D11SamplerState*   g_noiseWrap = nullptr;
static IWICImagingFactory*   g_wic = nullptr;
static ID3D11Buffer*         g_sceneCB = nullptr;
static scene::Listener       g_listener;
static UINT                  g_wmWebPause = 0, g_wmWebMute = 0;
static HANDLE                g_webJob = nullptr;    // every web host and its WebView2 processes, for the cost meter

static HANDLE g_renderThread = nullptr, g_renderWake = nullptr, g_renderStop = nullptr;

static std::vector<Screen*> ActiveScreens()
{
    std::vector<Screen*> v;
    if (g_span) v.push_back(g_span.get());
    for (auto& s : g_screens) v.push_back(s.get());
    return v;
}

// ===========================================================================
// Tray
// ===========================================================================
static void AddTrayIcon()
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = g_iconSmall;
    wcscpy_s(nid.szTip, L"Stillframe");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

static void RemoveTrayIcon()
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

static void ShowBalloon(const wchar_t* title, const wchar_t* text)
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(nid.szInfo, text, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ===========================================================================
// Desktop host: windows go behind the desktop icons
// ===========================================================================
static HWND FindDesktopHost(HWND* insertAfter)
{
    *insertAfter = HWND_BOTTOM;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;
    DWORD_PTR res = 0;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);

    // Windows 11 24H2+: Progman { SHELLDLL_DefView, WorkerW } -> just below the icons.
    HWND defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView && FindWindowExW(progman, nullptr, L"WorkerW", nullptr)) { *insertAfter = defView; return progman; }

    // Older builds: the wallpaper WorkerW follows the one holding the icons.
    HWND worker = nullptr;
    EnumWindows([](HWND top, LPARAM lp) -> BOOL {
        if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr))
        {
            *reinterpret_cast<HWND*>(lp) = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&worker));
    return worker ? worker : progman;
}

static void RepaintDesktop()
{
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (progman) RedrawWindow(progman, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static bool AttachScreenWindow(Screen& s)
{
    HWND insertAfter = HWND_BOTTOM;
    HWND host = FindDesktopHost(&insertAfter);
    if (!host) return false;
    if (!s.wnd)
    {
        s.wnd = CreateWindowExW(WS_EX_NOACTIVATE, VIDEO_CLASS, L"Stillframe wallpaper", WS_POPUP,
            0, 0, 1, 1, nullptr, nullptr, g_hInst, nullptr);
        if (!s.wnd) return false;
        SetWindowLongPtrW(s.wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&s));
    }
    SetParent(s.wnd, host);
    LONG_PTR style = GetWindowLongPtrW(s.wnd, GWL_STYLE);
    SetWindowLongPtrW(s.wnd, GWL_STYLE, (style & ~WS_POPUP) | WS_CHILD | WS_CLIPSIBLINGS);
    RECT rc = s.rc;
    MapWindowPoints(nullptr, host, reinterpret_cast<POINT*>(&rc), 2);
    SetWindowPos(s.wnd, insertAfter, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOACTIVATE | SWP_FRAMECHANGED);
    InterlockedExchange(&s.needResize, 1);
    InterlockedExchange(&s.needRedraw, 1);
    return true;
}

// ===========================================================================
// GPU: one shared device, one tiny shader for fit/fill + brightness/saturation
// ===========================================================================
static const char* kShader = R"(
cbuffer P : register(b0) { float4 uvRect; float brightness; float saturation; float2 pad; };
Texture2D tex : register(t0);
SamplerState smp : register(s0);
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut VS(uint id : SV_VertexID)
{
    float2 t = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uvRect.xy + t * (uvRect.zw - uvRect.xy);
    return o;
}
float4 PS(VSOut i) : SV_Target
{
    float3 c = tex.Sample(smp, i.uv).rgb;
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = lerp(float3(l, l, l), c, saturation) * brightness;
    return float4(saturate(c), 1);
}
)";

struct ShaderParams { float uvRect[4]; float brightness, saturation, pad[2]; };

static bool EnsureD3D()
{
    if (g_dxgiMgr) return true;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &g_d3d, nullptr, &g_ctx)))
        return false;
    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(g_d3d->QueryInterface(IID_PPV_ARGS(&mt)))) { mt->SetMultithreadProtected(TRUE); mt->Release(); }

    ID3DBlob* vsb = nullptr; ID3DBlob* psb = nullptr;
    bool ok = SUCCEEDED(D3DCompile(kShader, strlen(kShader), "sf", nullptr, nullptr, "VS", "vs_4_0", 0, 0, &vsb, nullptr)) &&
              SUCCEEDED(D3DCompile(kShader, strlen(kShader), "sf", nullptr, nullptr, "PS", "ps_4_0", 0, 0, &psb, nullptr)) &&
              SUCCEEDED(g_d3d->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs)) &&
              SUCCEEDED(g_d3d->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps));
    SafeRelease(vsb);
    SafeRelease(psb);
    D3D11_BUFFER_DESC bd = { sizeof(ShaderParams), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ok = ok && SUCCEEDED(g_d3d->CreateBuffer(&bd, nullptr, &g_cb)) && SUCCEEDED(g_d3d->CreateSamplerState(&sd, &g_sampler)) && scene::CreateNoise(g_d3d, &g_noise, &g_noiseWrap) &&
         SUCCEEDED(MFCreateDXGIDeviceManager(&g_dxgiToken, &g_dxgiMgr)) && SUCCEEDED(g_dxgiMgr->ResetDevice(g_d3d, g_dxgiToken));
    if (!ok)
    {
        SafeRelease(g_dxgiMgr); SafeRelease(g_noise); SafeRelease(g_noiseWrap); SafeRelease(g_sampler); SafeRelease(g_cb); SafeRelease(g_ps); SafeRelease(g_vs);
        SafeRelease(g_ctx); SafeRelease(g_d3d);
    }
    return ok;
}

static void ReleaseD3D()
{
    SafeRelease(g_sceneCB);
    SafeRelease(g_dxgiMgr); SafeRelease(g_noise); SafeRelease(g_noiseWrap); SafeRelease(g_sampler); SafeRelease(g_cb); SafeRelease(g_ps); SafeRelease(g_vs);
    SafeRelease(g_ctx); SafeRelease(g_d3d);
}

static bool CreateSwapChain(Screen& s)
{
    if (s.swap) return true;
    RECT rc;
    GetClientRect(s.wnd, &rc);
    IDXGIDevice* dev = nullptr; IDXGIAdapter* adapter = nullptr; IDXGIFactory2* factory = nullptr;
    HRESULT hr = g_d3d->QueryInterface(IID_PPV_ARGS(&dev));
    if (SUCCEEDED(hr)) hr = dev->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
    {
        DXGI_SWAP_CHAIN_DESC1 sd = {};
        sd.Width = std::max<LONG>(rc.right, 1);
        sd.Height = std::max<LONG>(rc.bottom, 1);
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        hr = factory->CreateSwapChainForHwnd(g_d3d, s.wnd, &sd, nullptr, nullptr, &s.swap);
    }
    SafeRelease(factory); SafeRelease(adapter); SafeRelease(dev);
    return SUCCEEDED(hr);
}

static bool MakeSourceTexture(Screen& s, UINT w, UINT h, bool renderTarget, const void* initial)
{
    SafeRelease(s.srcSrv);
    SafeRelease(s.srcTex);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (renderTarget ? D3D11_BIND_RENDER_TARGET : 0);
    D3D11_SUBRESOURCE_DATA init = { initial, w * 4, 0 };
    if (FAILED(g_d3d->CreateTexture2D(&td, initial ? &init : nullptr, &s.srcTex))) return false;
    if (FAILED(g_d3d->CreateShaderResourceView(s.srcTex, nullptr, &s.srcSrv))) { SafeRelease(s.srcTex); return false; }
    s.srcW = w; s.srcH = h;
    return true;
}

// Draw s.srcSrv into the back buffer with fill/fit and colour adjustments, then present.
static void DrawSourceAndPresent(Screen& s)
{
    if (!s.swap || !s.srcSrv) return;
    ID3D11Texture2D* back = nullptr;
    if (FAILED(s.swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC bd;
    back->GetDesc(&bd);
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(g_d3d->CreateRenderTargetView(back, nullptr, &rtv))) { back->Release(); return; }

    float black[4] = { 0, 0, 0, 1 };
    g_ctx->ClearRenderTargetView(rtv, black);

    float dstW = static_cast<float>(bd.Width), dstH = static_cast<float>(bd.Height);
    float srcA = static_cast<float>(s.srcW) / std::max(1u, s.srcH), dstA = dstW / std::max(1.f, dstH);
    ShaderParams p = { { 0, 0, 1, 1 }, static_cast<float>(s.wall.brightness), static_cast<float>(s.wall.saturation), { 0, 0 } };
    D3D11_VIEWPORT vp = { 0, 0, dstW, dstH, 0, 1 };
    if (s.kind != Kind::Video)   // video is already fitted by Media Foundation
    {
        if (s.wall.fill)
        {
            if (srcA > dstA) { float v = dstA / srcA; p.uvRect[0] = (1 - v) / 2; p.uvRect[2] = p.uvRect[0] + v; }
            else if (srcA < dstA) { float v = srcA / dstA; p.uvRect[1] = (1 - v) / 2; p.uvRect[3] = p.uvRect[1] + v; }
        }
        else
        {
            if (srcA > dstA) { vp.Height = dstW / srcA; vp.TopLeftY = (dstH - vp.Height) / 2; }
            else { vp.Width = dstH * srcA; vp.TopLeftX = (dstW - vp.Width) / 2; }
        }
    }
    g_ctx->UpdateSubresource(g_cb, 0, nullptr, &p, 0, 0);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->VSSetShader(g_vs, nullptr, 0);
    g_ctx->PSSetShader(g_ps, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShaderResources(0, 1, &s.srcSrv);
    g_ctx->PSSetSamplers(0, 1, &g_sampler);
    g_ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    g_ctx->PSSetShaderResources(0, 1, &none);
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    rtv->Release();
    back->Release();
    s.swap->Present(0, 0);
}

static void ResetVertexParams()
{
    ShaderParams p = { { 0, 0, 1, 1 }, 1, 1, { 0, 0 } };
    g_ctx->UpdateSubresource(g_cb, 0, nullptr, &p, 0, 0);
}

static bool NeedsColorPass(const Wallpaper& w) { return std::abs(w.brightness - 1.0) > 0.01 || std::abs(w.saturation - 1.0) > 0.01; }

// ===========================================================================
// Media Foundation (video)
// ===========================================================================
class EngineNotify : public IMFMediaEngineNotify
{
public:
    explicit EngineNotify(UINT serial) : m_serial(serial) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify))
        {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { ULONG r = InterlockedDecrement(&m_ref); if (!r) delete this; return r; }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD param2) override
    {
        if (event == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA || event == MF_MEDIA_ENGINE_EVENT_FORMATCHANGE)
            PostMessageW(g_hwnd, WM_SF_FORMAT, m_serial, 0);
        else if (event == MF_MEDIA_ENGINE_EVENT_ERROR)
            PostMessageW(g_hwnd, WM_SF_ERROR, m_serial, static_cast<LPARAM>(param2));
        return S_OK;
    }
private:
    LONG m_ref = 1;
    UINT m_serial;
};

static bool OpenVideo(Screen& s)
{
    IMFMediaEngineClassFactory* factory = nullptr;
    IMFAttributes* attrs = nullptr;
    IMFMediaEngine* engine = nullptr;
    UINT serial = g_nextSerial++;
    EngineNotify* notify = new EngineNotify(serial);
    HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = MFCreateAttributes(&attrs, 3);
    if (SUCCEEDED(hr)) hr = attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, g_dxgiMgr);
    if (SUCCEEDED(hr)) hr = attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify);
    if (SUCCEEDED(hr)) hr = attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
    if (SUCCEEDED(hr)) hr = factory->CreateInstance(0, attrs, &engine);
    SafeRelease(attrs);
    SafeRelease(factory);
    notify->Release();
    if (FAILED(hr) || !engine) { SafeRelease(engine); return false; }

    engine->SetMuted(!(g_cfg.sound && (s.primary || &s == g_span.get())));
    engine->SetVolume(s.wall.volume);
    engine->SetLoop(TRUE);
    engine->SetAutoPlay(FALSE);
    engine->SetDefaultPlaybackRate(s.wall.speed);
    engine->SetPlaybackRate(s.wall.speed);
    BSTR url = SysAllocString(s.wall.path.c_str());
    hr = url ? engine->SetSource(url) : E_OUTOFMEMORY;
    SysFreeString(url);
    if (FAILED(hr)) { engine->Shutdown(); engine->Release(); return false; }
    if (s.resumeFor == s.wallId && s.resumeAt > 0.0) engine->SetCurrentTime(s.resumeAt);
    EnterCriticalSection(&g_lock);
    s.engine = engine;
    s.serial = serial;
    LeaveCriticalSection(&g_lock);
    return true;
}

// ===========================================================================
// WIC (images and animated GIFs)
// ===========================================================================
static bool DecodeImage(const std::wstring& path, std::vector<uint32_t>& px, UINT& w, UINT& h)
{
    if (!g_wic) return false;
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* frame = nullptr; IWICFormatConverter* conv = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    bool ok = SUCCEEDED(g_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h;
    IWICBitmapSource* src = frame;
    const UINT maxSide = 8192;   // what any D3D11 GPU accepts
    if (ok && (w > maxSide || h > maxSide))
    {
        double k = static_cast<double>(maxSide) / std::max(w, h);
        UINT nw = std::max(1u, static_cast<UINT>(w * k)), nh = std::max(1u, static_cast<UINT>(h * k));
        ok = SUCCEEDED(g_wic->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(frame, nw, nh, WICBitmapInterpolationModeFant));
        src = scaler; w = nw; h = nh;
    }
    ok = ok && SUCCEEDED(g_wic->CreateFormatConverter(&conv)) &&
         SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    if (ok)
    {
        px.resize(static_cast<size_t>(w) * h);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(px.data())));
    }
    SafeRelease(conv); SafeRelease(scaler); SafeRelease(frame); SafeRelease(dec);
    return ok;
}

static UINT GetMetaUInt(IWICMetadataQueryReader* q, const wchar_t* name, UINT def)
{
    PROPVARIANT v; PropVariantInit(&v);
    UINT r = def;
    if (SUCCEEDED(q->GetMetadataByName(name, &v)))
    {
        if (v.vt == VT_UI2) r = v.uiVal; else if (v.vt == VT_UI1) r = v.bVal; else if (v.vt == VT_UI4) r = v.ulVal;
    }
    PropVariantClear(&v);
    return r;
}

// Decode and composite every GIF frame (handles offsets and disposal), capped in memory.
static bool DecodeGif(const std::wstring& path, std::vector<GifFrame>& frames, UINT& w, UINT& h)
{
    if (!g_wic) return false;
    IWICBitmapDecoder* dec = nullptr;
    if (FAILED(g_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    UINT count = 0;
    dec->GetFrameCount(&count);
    IWICMetadataQueryReader* gq = nullptr;
    w = h = 0;
    if (SUCCEEDED(dec->GetMetadataQueryReader(&gq)))
    {
        w = GetMetaUInt(gq, L"/logscrdesc/Width", 0);
        h = GetMetaUInt(gq, L"/logscrdesc/Height", 0);
        gq->Release();
    }
    if (!w || !h) { IWICBitmapFrameDecode* f0 = nullptr; if (SUCCEEDED(dec->GetFrame(0, &f0))) { f0->GetSize(&w, &h); f0->Release(); } }
    if (!w || !h || !count || w > 8192 || h > 8192) { dec->Release(); return false; }

    const size_t maxBytes = 256ull * 1024 * 1024;
    std::vector<uint32_t> canvas(static_cast<size_t>(w) * h, 0), previous;
    for (UINT i = 0; i < count && (frames.size() + 1) * canvas.size() * 4 <= maxBytes; ++i)
    {
        IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* conv = nullptr; IWICMetadataQueryReader* q = nullptr;
        if (FAILED(dec->GetFrame(i, &fr))) break;
        UINT fx = 0, fy = 0, fw = 0, fh = 0, delay = 10, disposal = 0;
        fr->GetSize(&fw, &fh);
        if (SUCCEEDED(fr->GetMetadataQueryReader(&q)))
        {
            fx = GetMetaUInt(q, L"/imgdesc/Left", 0);
            fy = GetMetaUInt(q, L"/imgdesc/Top", 0);
            delay = GetMetaUInt(q, L"/grctlext/Delay", 10);
            disposal = GetMetaUInt(q, L"/grctlext/Disposal", 0);
            q->Release();
        }
        if (disposal == 3) previous = canvas;
        std::vector<uint32_t> part(static_cast<size_t>(fw) * fh);
        bool ok = fw && fh && SUCCEEDED(g_wic->CreateFormatConverter(&conv)) &&
                  SUCCEEDED(conv->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
                  SUCCEEDED(conv->CopyPixels(nullptr, fw * 4, fw * fh * 4, reinterpret_cast<BYTE*>(part.data())));
        SafeRelease(conv);
        fr->Release();
        if (!ok) break;
        for (UINT y = 0; y < fh && fy + y < h; ++y)
            for (UINT x = 0; x < fw && fx + x < w; ++x)
            {
                uint32_t p = part[static_cast<size_t>(y) * fw + x];
                if (p >> 24) canvas[static_cast<size_t>(fy + y) * w + fx + x] = p;
            }
        GifFrame gf;
        gf.pixels = canvas;
        for (auto& p : gf.pixels) p |= 0xFF000000;   // transparent areas show black
        gf.delayMs = std::max(20u, delay * 10);
        frames.push_back(std::move(gf));
        if (disposal == 2)
        {
            for (UINT y = 0; y < fh && fy + y < h; ++y)
                for (UINT x = 0; x < fw && fx + x < w; ++x) canvas[static_cast<size_t>(fy + y) * w + fx + x] = 0;
        }
        else if (disposal == 3 && !previous.empty()) canvas = previous;
    }
    dec->Release();
    return !frames.empty();
}

// ===========================================================================
// Loading / unloading a screen's content
// ===========================================================================
static void UnloadContent(Screen& s)
{
    EnterCriticalSection(&g_lock);
    if (s.engine)
    {
        s.resumeAt = s.engine->GetCurrentTime();
        s.resumeFor = s.wallId;
        s.engine->Shutdown();
        SafeRelease(s.engine);
    }
    SafeRelease(s.srcSrv);
    SafeRelease(s.srcTex);
    SafeRelease(s.scenePS);
    if (s.webProc)
    {
        // The web host is its own process: ending it gives back everything it used.
        TerminateProcess(s.webProc, 0);
        WaitForSingleObject(s.webProc, 2000);
        CloseHandle(s.webProc);
        s.webProc = nullptr;
        s.webWnd = nullptr;
    }
    if (g_ctx) g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    SafeRelease(s.swap);
    s.gif.clear();
    s.gif.shrink_to_fit();
    s.kind = Kind::None;
    s.state = PlayState::Unloaded;
    s.serial = 0;
    s.vw = s.vh = 0;
    s.wallId.clear();
    LeaveCriticalSection(&g_lock);
}

static void DestroyScreenWindow(Screen& s)
{
    UnloadContent(s);
    if (s.wnd) { DestroyWindow(s.wnd); s.wnd = nullptr; }
}

// Web wallpapers run in StillframeWeb.exe (WebView2), a child of the screen window.
static bool LaunchWebHost(Screen& s, const Wallpaper& w)
{
    wchar_t dir[MAX_PATH] = {};
    wcscpy_s(dir, g_exePath);
    if (wchar_t* sl = wcsrchr(dir, L'\\')) *sl = 0;
    std::wstring host = std::wstring(dir) + L"\\StillframeWeb.exe";
    if (!FileExists(host)) return false;
    std::wstring url = w.path;
    if (url.rfind(L"http", 0) != 0)
    {
        // Local page -> file:/// URL (escapes #, % and spaces in folder names)
        wchar_t u[2084];
        DWORD n = _countof(u);
        if (FAILED(UrlCreateFromPathW(w.path.c_str(), u, &n, 0))) return false;
        url = u;
    }
    // A quote would end the --url argument early and let the rest be read as other options.
    url.erase(std::remove(url.begin(), url.end(), L'"'), url.end());
    bool muted = !(g_cfg.sound && (s.primary || &s == g_span.get()));
    std::wstring cmd = L"\"" + host + L"\" --parent " + std::to_wstring(reinterpret_cast<UINT_PTR>(s.wnd)) +
                       L" --muted " + (muted ? L"1" : L"0") + L" --url \"" + url + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(host.c_str(), buf.data(), nullptr, nullptr, FALSE, BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED, nullptr, dir, &si, &pi))
        return false;
    // In the job before it runs, so the browser processes it starts are counted too.
    if (!g_webJob) g_webJob = CreateJobObjectW(nullptr, nullptr);
    if (g_webJob) AssignProcessToJobObject(g_webJob, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    s.webProc = pi.hProcess;
    // The host makes its window a child of ours; find it (it reports in within a second).
    for (int i = 0; i < 40 && !s.webWnd; ++i)
    {
        s.webWnd = FindWindowExW(s.wnd, nullptr, L"StillframeWebHost", nullptr);
        if (!s.webWnd) Sleep(50);
    }
    return true;
}

// Costly scenes say "// @lines N": draw fewer pixels, Windows stretches the picture to the screen.
static void SizeBuffers(Screen& s)
{
    RECT rc;
    GetClientRect(s.wnd, &rc);
    LONG w = std::max<LONG>(rc.right, 1), h = std::max<LONG>(rc.bottom, 1);
    if (s.kind == Kind::Scene && s.sceneMeta.lines > 0 && h > s.sceneMeta.lines)
    {
        w = std::max<LONG>(1, MulDiv(w, s.sceneMeta.lines, h));
        h = s.sceneMeta.lines;
    }
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    s.swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
}

static void DrawScene(Screen& s, bool advance)
{
    if (!s.swap || !s.scenePS || !g_sceneCB) return;
    ULONGLONG now = GetTickCount64();
    if (advance && s.sceneLastTick) s.sceneTime = std::fmod(s.sceneTime + (now - s.sceneLastTick) / 1000.0 * s.wall.speed, 14400.0);   // float time turns jerky after many hours
    s.sceneLastTick = advance ? now : 0;
    s.sceneFrame += 1;

    ID3D11Texture2D* back = nullptr;
    if (FAILED(s.swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC bd;
    back->GetDesc(&bd);
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(g_d3d->CreateRenderTargetView(back, nullptr, &rtv))) { back->Release(); return; }

    scene::Constants c = {};
    c.resolution[0] = static_cast<float>(bd.Width);
    c.resolution[1] = static_cast<float>(bd.Height);
    c.time = static_cast<float>(s.sceneTime);
    c.frame = s.sceneFrame;
    if (s.sceneMeta.mouse)
    {
        POINT pt; GetCursorPos(&pt);
        float w = static_cast<float>(s.rc.right - s.rc.left), h = static_cast<float>(s.rc.bottom - s.rc.top);
        c.mouse[0] = (pt.x - s.rc.left) / std::max(1.f, w);
        c.mouse[1] = 1.f - (pt.y - s.rc.top) / std::max(1.f, h);
        c.mouse[2] = PtInRect(&s.rc, pt) ? 1.f : 0.f;
    }
    if (s.sceneMeta.audio) g_listener.Read(c.audio, c.bass, c.level);
    memcpy(c.params, s.sceneParams, sizeof(c.params));
    c.brightness = static_cast<float>(s.wall.brightness);
    c.saturation = static_cast<float>(s.wall.saturation);
    g_ctx->UpdateSubresource(g_sceneCB, 0, nullptr, &c, 0, 0);

    D3D11_VIEWPORT vp = { 0, 0, c.resolution[0], c.resolution[1], 0, 1 };
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->VSSetShader(g_vs, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShader(s.scenePS, nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &g_sceneCB);
    g_ctx->PSSetShaderResources(0, 1, &g_noise);
    g_ctx->PSSetSamplers(0, 1, &g_noiseWrap);
    g_ctx->Draw(3, 0);
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    rtv->Release();
    back->Release();
    s.swap->Present(0, 0);
}

static bool LoadContent(Screen& s, const Wallpaper& w)
{
    EnterCriticalSection(&g_lock);
    bool ok = EnsureD3D();
    LeaveCriticalSection(&g_lock);
    if (!ok || !AttachScreenWindow(s)) return false;
    EnterCriticalSection(&g_lock);
    s.wall = w;
    s.wallId = w.id;
    s.kind = w.kind;
    ok = CreateSwapChain(s);
    LeaveCriticalSection(&g_lock);
    if (!ok) { UnloadContent(s); return false; }

    if (w.kind == Kind::Video)
    {
        ok = OpenVideo(s);
    }
    else if (w.kind == Kind::Scene)
    {
        std::wstring err;
        EnterCriticalSection(&g_lock);
        ok = scene::Compile(g_d3d, w.path, s.sceneMeta, &s.scenePS, err);
        if (ok && !g_sceneCB)
        {
            D3D11_BUFFER_DESC bd = { sizeof(scene::Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
            ok = SUCCEEDED(g_d3d->CreateBuffer(&bd, nullptr, &g_sceneCB));
        }
        if (ok)
        {
            scene::FillParams(s.sceneMeta, w.extra, s.sceneParams);
            SizeBuffers(s);
            s.sceneLastTick = 0;
            InterlockedExchange(&s.needRedraw, 1);
        }
        LeaveCriticalSection(&g_lock);
        if (!ok && !err.empty())
        {
            std::wstring msg = FileNameOf(w.path) + L": " + err;
            ShowBalloon(L"Stillframe couldn't load that scene", msg.c_str());
        }
    }
    else if (w.kind == Kind::Web)
    {
        ok = LaunchWebHost(s, w);
    }
    else if (w.kind == Kind::Image)
    {
        std::vector<uint32_t> px; UINT iw = 0, ih = 0;
        ok = DecodeImage(w.path, px, iw, ih);
        EnterCriticalSection(&g_lock);
        ok = ok && MakeSourceTexture(s, iw, ih, false, px.data());
        if (ok) InterlockedExchange(&s.needRedraw, 1);
        LeaveCriticalSection(&g_lock);
    }
    else
    {
        std::vector<GifFrame> frames; UINT gw = 0, gh = 0;
        ok = DecodeGif(w.path, frames, gw, gh);
        EnterCriticalSection(&g_lock);
        ok = ok && MakeSourceTexture(s, gw, gh, false, frames[0].pixels.data());
        if (ok) { s.gif = std::move(frames); s.gifIndex = 0; s.gifNextTick = 0; InterlockedExchange(&s.needRedraw, 1); }
        LeaveCriticalSection(&g_lock);
    }
    if (!ok) UnloadContent(s);
    return ok;
}

// Live changes that don't need a reload (speed, volume, colour, fit).
static void ApplyLiveSettings(Screen& s, const Wallpaper& w)
{
    EnterCriticalSection(&g_lock);
    s.wall = w;
    if (s.engine)
    {
        s.engine->SetMuted(!(g_cfg.sound && (s.primary || &s == g_span.get())));
        s.engine->SetVolume(w.volume);
        s.engine->SetDefaultPlaybackRate(w.speed);
        s.engine->SetPlaybackRate(w.speed);
    }
    if (s.kind == Kind::Scene) scene::FillParams(s.sceneMeta, w.extra, s.sceneParams);
    InterlockedExchange(&s.needRedraw, 1);
    LeaveCriticalSection(&g_lock);
}

// ===========================================================================
// Render thread: one GPU copy + Present per new frame, then sleep
// ===========================================================================
static void RenderScreen(Screen& s)
{
    if (!s.swap) return;
    if (InterlockedExchange(&s.needResize, 0))
    {
        SizeBuffers(s);
        if (s.kind == Kind::Video) { SafeRelease(s.srcSrv); SafeRelease(s.srcTex); }
        InterlockedExchange(&s.needRedraw, 1);
    }

    if (s.kind == Kind::Image)
    {
        if (InterlockedExchange(&s.needRedraw, 0)) DrawSourceAndPresent(s);
        return;
    }
    if (s.kind == Kind::Scene)
    {
        bool redraw = InterlockedExchange(&s.needRedraw, 0) != 0;
        bool playing = s.state == PlayState::Playing;
        if (playing || redraw) { ResetVertexParams(); DrawScene(s, playing); }
        return;
    }
    if (s.kind == Kind::Web) return;   // drawn by the web host
    if (s.kind == Kind::Gif)
    {
        bool redraw = InterlockedExchange(&s.needRedraw, 0) != 0;
        ULONGLONG now = GetTickCount64();
        if (s.state == PlayState::Playing && s.gif.size() > 1 && now >= s.gifNextTick)
        {
            double speed = std::max(0.25, s.wall.speed);
            s.gifIndex = (s.gifIndex + 1) % s.gif.size();
            s.gifNextTick = now + static_cast<ULONGLONG>(s.gif[s.gifIndex].delayMs / speed);
            g_ctx->UpdateSubresource(s.srcTex, 0, nullptr, s.gif[s.gifIndex].pixels.data(), s.srcW * 4, 0);
            redraw = true;
        }
        if (redraw) DrawSourceAndPresent(s);
        return;
    }
    if (s.kind == Kind::Video && s.engine)
    {
        bool redraw = InterlockedExchange(&s.needRedraw, 0) != 0;
        LONGLONG pts = 0;
        bool newFrame = s.state == PlayState::Playing && s.engine->OnVideoStreamTick(&pts) == S_OK;
        if (!newFrame && !redraw) return;
        ID3D11Texture2D* back = nullptr;
        if (FAILED(s.swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
        D3D11_TEXTURE2D_DESC bd;
        back->GetDesc(&bd);
        MFVideoNormalizedRect src = { 0, 0, 1, 1 };
        if (s.wall.fill && s.vw && s.vh)
        {
            float va = static_cast<float>(s.vw) / s.vh, da = static_cast<float>(bd.Width) / bd.Height;
            if (va > da) { float v = da / va; src.left = (1 - v) / 2; src.right = src.left + v; }
            else if (va < da) { float v = va / da; src.top = (1 - v) / 2; src.bottom = src.top + v; }
        }
        RECT dst = { 0, 0, static_cast<LONG>(bd.Width), static_cast<LONG>(bd.Height) };
        MFARGB black = { 0, 0, 0, 255 };
        if (NeedsColorPass(s.wall))
        {
            // Frame -> intermediate texture -> colour shader -> back buffer.
            if (!s.srcTex || s.srcW != bd.Width || s.srcH != bd.Height) MakeSourceTexture(s, bd.Width, bd.Height, true, nullptr);
            bool ok = s.srcTex && SUCCEEDED(s.engine->TransferVideoFrame(s.srcTex, &src, &dst, &black));
            back->Release();
            if (ok) DrawSourceAndPresent(s);
            return;
        }
        if (SUCCEEDED(s.engine->TransferVideoFrame(back, &src, &dst, &black))) s.swap->Present(0, 0);
        back->Release();
    }
}

static DWORD WINAPI RenderThreadProc(LPVOID)
{
    HANDLE waits[2] = { g_renderStop, g_renderWake };
    for (;;)
    {
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0) break;
        EnterCriticalSection(&g_lock);
        bool animating = false;
        int fps = 0;
        if (g_d3d)
        {
            for (Screen* s : ActiveScreens())
            {
                if (s->state == PlayState::Unloaded) continue;
                RenderScreen(*s);
                if (s->state != PlayState::Playing || !(s->kind == Kind::Video || s->kind == Kind::Scene || (s->kind == Kind::Gif && s->gif.size() > 1))) continue;
                animating = true;
                // shortcut: one loop draws every screen, so a slow scene next to a video runs at the video's rate
                fps = std::max(fps, s->kind == Kind::Scene && s->sceneMeta.fps > 0 ? std::min(g_cfg.maxFps, s->sceneMeta.fps) : g_cfg.maxFps);
            }
        }
        if (!fps) fps = g_cfg.maxFps;
        if (!animating) ResetEvent(g_renderWake);   // static content drawn: sleep until woken
        LeaveCriticalSection(&g_lock);
        if (WaitForSingleObject(g_renderStop, 1000 / std::max(1, fps)) == WAIT_OBJECT_0) break;
    }
    return 0;
}

static void StartRenderThread()
{
    if (g_renderThread) return;
    g_renderWake = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_renderStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_renderThread = CreateThread(nullptr, 0, RenderThreadProc, nullptr, 0, nullptr);
    if (g_renderThread) SetThreadPriority(g_renderThread, THREAD_PRIORITY_BELOW_NORMAL);
}

static void StopRenderThread()
{
    if (!g_renderThread) return;
    SetEvent(g_renderStop);
    WaitForSingleObject(g_renderThread, 3000);
    CloseHandle(g_renderThread);
    CloseHandle(g_renderWake);
    CloseHandle(g_renderStop);
    g_renderThread = nullptr;
}

static void WakeRenderer() { if (g_renderWake) SetEvent(g_renderWake); }

// ===========================================================================
// Monitors
// ===========================================================================
static void RebuildScreens()
{
    struct Found { std::wstring id; HMONITOR mon; RECT rc; bool primary; };
    std::vector<Found> found;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(m, &mi))
            reinterpret_cast<std::vector<Found>*>(lp)->push_back({ mi.szDevice, m, mi.rcMonitor, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0 });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.rc.left != b.rc.left ? a.rc.left < b.rc.left : a.rc.top < b.rc.top;
    });

    std::vector<std::unique_ptr<Screen>> old, ordered;
    EnterCriticalSection(&g_lock);   // the render thread walks this list
    old.swap(g_screens);
    LeaveCriticalSection(&g_lock);
    for (size_t i = 0; i < found.size(); ++i)
    {
        std::unique_ptr<Screen> s;
        for (auto& e : old) if (e && e->id == found[i].id) { s = std::move(e); break; }
        if (!s) { s = std::make_unique<Screen>(); s->id = found[i].id; }
        s->mon = found[i].mon;
        s->rc = found[i].rc;
        s->primary = found[i].primary;
        s->number = static_cast<int>(i) + 1;
        ordered.push_back(std::move(s));
    }
    for (auto& e : old) if (e) DestroyScreenWindow(*e);   // unplugged screens
    EnterCriticalSection(&g_lock);
    g_screens = std::move(ordered);
    LeaveCriticalSection(&g_lock);

    if (g_span)
    {
        RECT u = {};
        for (auto& f : found) UnionRect(&u, &u, &f.rc);
        g_span->rc = u;
    }
    for (Screen* s : ActiveScreens()) if (s->wnd) AttachScreenWindow(*s);
}

// ===========================================================================
// Deciding what each screen shows and whether it plays
// ===========================================================================
static bool IsShellWindow(HWND h)
{
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    return !_wcsicmp(cls, L"Progman") || !_wcsicmp(cls, L"WorkerW") || !_wcsicmp(cls, L"Shell_TrayWnd") || !_wcsicmp(cls, L"Shell_SecondaryTrayWnd");
}

static bool IsCloaked(HWND h)
{
    DWORD c = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof(c))) && c;
}

static bool IsOwnWindow(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

// With an auto-hidden taskbar a maximized window covers the whole screen, but it still has a frame.
// Fullscreen games and videos take theirs off.
static bool IsMaximizedApp(HWND h)
{
    return IsZoomed(h) && (GetWindowLongW(h, GWL_STYLE) & (WS_DLGFRAME | WS_THICKFRAME));
}

static HMONITOR FullscreenMonitor()
{
    HWND fg = GetForegroundWindow();
    QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&q)) && (q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_PRESENTATION_MODE))
    {
        HMONITOR m = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) : nullptr;
        return m ? m : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    }
    if (!fg || IsOwnWindow(fg) || IsShellWindow(fg) || IsIconic(fg) || IsMaximizedApp(fg)) return nullptr;
    HMONITOR m = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    MONITORINFO mi = { sizeof(mi) };
    RECT wr = {};
    if (!m || !GetMonitorInfoW(m, &mi) || !GetWindowRect(fg, &wr)) return nullptr;
    bool covers = wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top && wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
    return covers ? m : nullptr;
}

static std::vector<HMONITOR> CoveredMonitors()
{
    std::vector<HMONITOR> out;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        if (!IsWindowVisible(h) || IsIconic(h) || !IsZoomed(h) || IsCloaked(h) || IsShellWindow(h)) return TRUE;
        HMONITOR m = MonitorFromWindow(h, MONITOR_DEFAULTTONULL);
        auto* v = reinterpret_cast<std::vector<HMONITOR>*>(lp);
        if (m && std::find(v->begin(), v->end(), m) == v->end()) v->push_back(m);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

static bool IsOnBatteryOrSaver()
{
    SYSTEM_POWER_STATUS ps = {};
    return GetSystemPowerStatus(&ps) && (ps.ACLineStatus == 0 || ps.SystemStatusFlag == 1);
}

static std::wstring ForegroundExe()
{
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || !pid) return L"";
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return L"";
    wchar_t path[MAX_PATH] = {};
    DWORD n = MAX_PATH;
    std::wstring r;
    if (QueryFullProcessImageNameW(p, 0, path, &n)) r = Lower(FileNameOf(path));
    CloseHandle(p);
    return r;
}

static size_t ShuffledIndex(const Playlist& p, size_t pos)
{
    if (!p.shuffle || p.items.size() < 2) return pos % p.items.size();
    // Deterministic shuffle per round so every item shows once per cycle.
    std::vector<size_t> order(p.items.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    unsigned seed = static_cast<unsigned>(pos / order.size()) * 2654435761u + 17;
    for (size_t i = order.size() - 1; i > 0; --i) { seed = seed * 1103515245u + 12345u; std::swap(order[i], order[seed % (i + 1)]); }
    return order[pos % order.size()];
}

// Which wallpaper a screen should show right now (rule > playlist > fixed wallpaper).
static std::wstring ResolveWallpaper(Screen& s, const std::wstring& playlistId, const std::wstring& fixedId)
{
    if (g_activeRule && g_activeRule->action == L"wallpaper" && g_cfg.wallpapers.count(g_activeRule->wallpaper))
        return g_activeRule->wallpaper;
    auto pit = g_cfg.playlists.find(playlistId);
    if (pit != g_cfg.playlists.end())
    {
        const Playlist& p = pit->second;
        if (s.playlistId != p.id) { s.playlistId = p.id; s.playlistPos = 0; s.playlistSwitchAt = 0; }
        if (p.timeOfDay && !p.startMinutes.empty())
        {
            time_t t = time(nullptr);
            tm lt = {};
            localtime_s(&lt, &t);
            int now = lt.tm_hour * 60 + lt.tm_min, best = -1, bestStart = -1;
            for (size_t i = 0; i < p.items.size() && i < p.startMinutes.size(); ++i)
                if (p.startMinutes[i] <= now && p.startMinutes[i] > bestStart) { bestStart = p.startMinutes[i]; best = static_cast<int>(i); }
            if (best < 0)   // before the first start time today: keep last night's item
                for (size_t i = 0; i < p.items.size() && i < p.startMinutes.size(); ++i)
                    if (p.startMinutes[i] > bestStart) { bestStart = p.startMinutes[i]; best = static_cast<int>(i); }
            return p.items[static_cast<size_t>(std::max(0, best))];
        }
        ULONGLONG now = GetTickCount64();
        if (s.playlistSwitchAt == 0) s.playlistSwitchAt = now + static_cast<ULONGLONG>(p.intervalMin) * 60000;
        else if (now >= s.playlistSwitchAt) { ++s.playlistPos; s.playlistSwitchAt = now + static_cast<ULONGLONG>(p.intervalMin) * 60000; }
        return p.items[ShuffledIndex(p, s.playlistPos)];
    }
    s.playlistId.clear();
    return fixedId;
}

static void WriteStatus();

// ===========================================================================
// Windows accent colour that follows the main screen's wallpaper (off unless turned on)
// ===========================================================================
static const wchar_t* ACCENT_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
static const wchar_t* DWM_KEY = L"Software\\Microsoft\\Windows\\DWM";
static const wchar_t* POINTER_KEY = L"Control Panel\\Cursors";
static const wchar_t* ACCENT_BACKUP = L"Software\\Stillframe\\AccentBackup";
static const wchar_t* POINTER_BACKUP = L"Software\\Stillframe\\PointerBackup";   // written by the app's Pointers page
struct RegSpot { const wchar_t* key; const wchar_t* name; };
static const RegSpot kAccentSpots[] = {
    { ACCENT_KEY, L"AccentPalette" }, { ACCENT_KEY, L"AccentColorMenu" }, { ACCENT_KEY, L"StartColorMenu" },
    { DWM_KEY, L"AccentColor" }, { DWM_KEY, L"ColorizationColor" }, { DWM_KEY, L"ColorizationAfterglow" } };
// The same names as Pointers.Roles in the app, plus the scheme's own name and source.
static const RegSpot kPointerSpots[] = {
    { POINTER_KEY, L"" }, { POINTER_KEY, L"Scheme Source" }, { POINTER_KEY, L"Arrow" }, { POINTER_KEY, L"Help" }, { POINTER_KEY, L"AppStarting" },
    { POINTER_KEY, L"Wait" }, { POINTER_KEY, L"Crosshair" }, { POINTER_KEY, L"IBeam" }, { POINTER_KEY, L"NWPen" }, { POINTER_KEY, L"No" },
    { POINTER_KEY, L"SizeNS" }, { POINTER_KEY, L"SizeWE" }, { POINTER_KEY, L"SizeNWSE" }, { POINTER_KEY, L"SizeNESW" }, { POINTER_KEY, L"SizeAll" },
    { POINTER_KEY, L"UpArrow" }, { POINTER_KEY, L"Hand" } };

static bool HasBackup(const wchar_t* backup)
{
    return RegGetValueW(HKEY_CURRENT_USER, backup, L"~saved", RRF_RT_REG_DWORD, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

static bool CopyRegValue(const wchar_t* fromKey, const wchar_t* fromName, const wchar_t* toKey, const wchar_t* toName)
{
    BYTE data[2048]; DWORD size = sizeof(data), type = 0;
    return RegGetValueW(HKEY_CURRENT_USER, fromKey, fromName, RRF_RT_ANY | RRF_NOEXPAND, &type, data, &size) == ERROR_SUCCESS &&
           RegSetKeyValueW(HKEY_CURRENT_USER, toKey, toName, type, data, size) == ERROR_SUCCESS;
}

static std::wstring BackupName(const RegSpot& r) { return *r.name ? r.name : L"~default"; }

// Put back exactly what was there, and remove what wasn't. Returns false when there is nothing to undo.
static bool RestoreBackup(const wchar_t* backup, const RegSpot* spots, size_t n)
{
    if (!HasBackup(backup)) return false;
    for (size_t i = 0; i < n; ++i)
        if (!CopyRegValue(backup, BackupName(spots[i]).c_str(), spots[i].key, spots[i].name))
            RegDeleteKeyValueW(HKEY_CURRENT_USER, spots[i].key, spots[i].name);
    RegDeleteTreeW(HKEY_CURRENT_USER, backup);
    return true;
}

static void AnnounceColors() { SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet")); }

static void RestoreAccent() { if (RestoreBackup(ACCENT_BACKUP, kAccentSpots, _countof(kAccentSpots))) AnnounceColors(); }

static void RestorePointers()
{
    wchar_t scheme[128] = {}; DWORD size = sizeof(scheme);
    RegGetValueW(HKEY_CURRENT_USER, POINTER_KEY, L"", RRF_RT_REG_SZ, nullptr, scheme, &size);
    if (wcsncmp(scheme, L"Stillframe", 10) != 0) { RegDeleteTreeW(HKEY_CURRENT_USER, POINTER_BACKUP); return; }   // you picked others in Windows since
    if (RestoreBackup(POINTER_BACKUP, kPointerSpots, _countof(kPointerSpots)))
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
}

// The picture's most prominent lively colour, adjusted so white text on it stays readable.
static bool LivelyColor(const std::wstring& picture, float rgb[3])
{
    std::vector<uint32_t> px; UINT w = 0, h = 0;
    if (!DecodeImage(picture, px, w, h)) return false;
    double weight[24] = {}, sum[24][3] = {};
    for (size_t i = 0; i < px.size(); i += 7)
    {
        float c[3] = { ((px[i] >> 16) & 255) / 255.f, ((px[i] >> 8) & 255) / 255.f, (px[i] & 255) / 255.f };
        float mx = std::max({ c[0], c[1], c[2] }), d = mx - std::min({ c[0], c[1], c[2] });
        if (d < 0.08f) continue;   // grey
        float hue = mx == c[0] ? (c[1] - c[2]) / d : mx == c[1] ? 2 + (c[2] - c[0]) / d : 4 + (c[0] - c[1]) / d;
        int bin = static_cast<int>((hue < 0 ? hue + 6 : hue) * 4) % 24;
        double k = static_cast<double>(d) * d;   // vivid pixels count more than dull ones
        weight[bin] += k;
        for (int j = 0; j < 3; ++j) sum[bin][j] += k * c[j];
    }
    int best = static_cast<int>(std::max_element(weight, weight + 24) - weight);
    if (weight[best] < 1) return false;       // a grey picture: keep the colour we have
    for (int j = 0; j < 3; ++j) rgb[j] = static_cast<float>(sum[best][j] / weight[best]);
    float mn = std::min({ rgb[0], rgb[1], rgb[2] }), mx = std::max({ rgb[0], rgb[1], rgb[2] });
    for (int j = 0; j < 3; ++j) rgb[j] = std::max(0.f, (rgb[j] - mn * 0.7f) / std::max(0.01f, mx - mn * 0.7f));   // richer
    auto lum = [&] { return 0.2126f * std::pow(rgb[0], 2.2f) + 0.7152f * std::pow(rgb[1], 2.2f) + 0.0722f * std::pow(rgb[2], 2.2f); };
    for (int i = 0; i < 60 && lum() > 0.18f; ++i) for (int j = 0; j < 3; ++j) rgb[j] *= 0.97f;   // 4.5:1 against white
    return true;
}

static void SetAccent(const float rgb[3])
{
    auto shade = [&](float t, int j) {       // t > 0 towards white, t < 0 towards black
        float v = t > 0 ? rgb[j] + (1 - rgb[j]) * t : rgb[j] * (1 + t);
        return static_cast<BYTE>(std::clamp(v, 0.f, 1.f) * 255 + 0.5f); };
    const float steps[7] = { 0.65f, 0.45f, 0.2f, 0.f, -0.2f, -0.4f, -0.6f };
    BYTE palette[32] = {};
    for (int i = 0; i < 7; ++i) { for (int j = 0; j < 3; ++j) palette[i * 4 + j] = shade(steps[i], j); palette[i * 4 + 3] = 0xFF; }
    palette[28] = 0x88; palette[29] = 0x17; palette[30] = 0x98;   // Windows' own fixed last entry
    DWORD accent = 0xFF000000 | palette[14] << 16 | palette[13] << 8 | palette[12];      // ABGR
    DWORD dark = 0xFF000000 | palette[18] << 16 | palette[17] << 8 | palette[16];
    DWORD dwm = 0xC4000000 | palette[12] << 16 | palette[13] << 8 | palette[14];         // ARGB
    DWORD now = 0, size = sizeof(now);
    if (RegGetValueW(HKEY_CURRENT_USER, ACCENT_KEY, L"AccentColorMenu", RRF_RT_REG_DWORD, nullptr, &now, &size) == ERROR_SUCCESS && now == accent) return;
    if (!HasBackup(ACCENT_BACKUP))
    {
        for (auto& r : kAccentSpots) CopyRegValue(r.key, r.name, ACCENT_BACKUP, r.name);
        DWORD one = 1;
        if (RegSetKeyValueW(HKEY_CURRENT_USER, ACCENT_BACKUP, L"~saved", REG_DWORD, &one, sizeof(one)) != ERROR_SUCCESS) return;   // can't undo it: don't do it
    }
    RegSetKeyValueW(HKEY_CURRENT_USER, ACCENT_KEY, L"AccentPalette", REG_BINARY, palette, sizeof(palette));
    RegSetKeyValueW(HKEY_CURRENT_USER, ACCENT_KEY, L"AccentColorMenu", REG_DWORD, &accent, sizeof(accent));
    RegSetKeyValueW(HKEY_CURRENT_USER, ACCENT_KEY, L"StartColorMenu", REG_DWORD, &dark, sizeof(dark));
    RegSetKeyValueW(HKEY_CURRENT_USER, DWM_KEY, L"AccentColor", REG_DWORD, &accent, sizeof(accent));
    RegSetKeyValueW(HKEY_CURRENT_USER, DWM_KEY, L"ColorizationColor", REG_DWORD, &dwm, sizeof(dwm));
    RegSetKeyValueW(HKEY_CURRENT_USER, DWM_KEY, L"ColorizationAfterglow", REG_DWORD, &dwm, sizeof(dwm));
    AnnounceColors();
}

static void SyncAccent(const std::wstring& wallId)
{
    static std::wstring doneFor;
    if (!g_cfg.matchColors) { if (!doneFor.empty() || HasBackup(ACCENT_BACKUP)) RestoreAccent(); doneFor.clear(); return; }
    auto it = g_cfg.wallpapers.find(wallId);
    if (it == g_cfg.wallpapers.end() || wallId == doneFor) return;
    // shortcut: a scene's own preview picture, so colours changed in its settings don't count; render one if that matters
    const std::wstring& path = it->second.path;
    std::wstring picture = it->second.kind == Kind::Scene ? path.substr(0, path.find_last_of(L'.')) + L".png"
                                                          : std::wstring(g_dataDir) + L"\\thumbs\\" + wallId + L".png";
    if (!FileExists(picture)) return;         // not made yet (or a web page): look again next time
    doneFor = wallId;
    float rgb[3];
    if (LivelyColor(picture, rgb)) SetAccent(rgb);
}

static bool DeviceLost() { return g_d3d && FAILED(g_d3d->GetDeviceRemovedReason()); }

static void Evaluate()
{
    // The graphics driver was updated, crashed or reset: start over on a fresh device.
    if (DeviceLost())
    {
        for (Screen* s : ActiveScreens()) UnloadContent(*s);
        EnterCriticalSection(&g_lock);
        ReleaseD3D();
        LeaveCriticalSection(&g_lock);
    }

    // Per-app rule for the app in focus
    std::wstring exe = ForegroundExe();
    g_activeRule = nullptr;
    for (auto& r : g_cfg.rules) if (r.exe == exe) { g_activeRule = &r; break; }
    g_activeRuleExe = g_activeRule ? exe : L"";

    bool spanMode = !g_cfg.spanWallpaper.empty() || !g_cfg.spanPlaylist.empty();
    if (spanMode && !g_span)
    {
        for (auto& s : g_screens) DestroyScreenWindow(*s);
        auto span = std::make_unique<Screen>();
        span->id = SPAN_ID;
        span->primary = true;
        RECT u = {};
        for (auto& s : g_screens) UnionRect(&u, &u, &s->rc);
        span->rc = u;
        EnterCriticalSection(&g_lock);
        g_span = std::move(span);
        LeaveCriticalSection(&g_lock);
    }
    else if (!spanMode && g_span)
    {
        DestroyScreenWindow(*g_span);
        EnterCriticalSection(&g_lock);
        g_span.reset();
        LeaveCriticalSection(&g_lock);
    }

    bool globalPause = g_cfg.userPaused || g_locked || g_displayOff || (g_cfg.pauseOnBattery && IsOnBatteryOrSaver()) ||
                       (g_activeRule && g_activeRule->action == L"pause");
    bool ruleUnload = g_activeRule && g_activeRule->action == L"unload";
    HMONITOR fsMon = FullscreenMonitor();
    g_gameRunning = fsMon != nullptr;
    std::vector<HMONITOR> covered;
    if (g_cfg.pauseWhenMaximized) covered = CoveredMonitors();

    std::wstring colorFrom;
    bool anyVisible = false, anyAnimating = false, anyLoaded = false, anyPlaylist = false, anyResting = false, anyAudio = false;
    for (Screen* sp : ActiveScreens())
    {
        Screen& s = *sp;
        bool isSpan = &s == g_span.get();
        if (!isSpan && g_span) continue;   // spanning replaces per-screen wallpapers
        std::wstring wid = isSpan ? ResolveWallpaper(s, g_cfg.spanPlaylist, g_cfg.spanWallpaper)
                                  : ResolveWallpaper(s, g_cfg.screenPlaylist[s.id], g_cfg.screenWallpaper[s.id]);
        bool measuringHere = !g_measureId.empty() && (s.primary || isSpan);
        if (s.primary || isSpan) colorFrom = wid;
        if (measuringHere) wid = g_measureId;
        anyPlaylist |= !s.playlistId.empty();
        auto wit = g_cfg.wallpapers.find(wid);
        const Wallpaper* w = wit == g_cfg.wallpapers.end() ? nullptr : &wit->second;
        if (w && s.failed && s.failedPath != w->path) s.failed = false;
        // The web host quit by itself (WebView2 missing or crashed); not when Explorer took our window down.
        if (s.webProc && IsWindow(s.wnd) && WaitForSingleObject(s.webProc, 0) == WAIT_OBJECT_0)
        {
            s.failed = true;
            s.failedPath = s.wall.path;
            UnloadContent(s);
            ShowBalloon(L"Stillframe can't show that web page", L"It needs the Microsoft Edge WebView2 Runtime. Pick the wallpaper again to retry.");
        }

        bool thisCovered = isSpan ? !covered.empty() : std::find(covered.begin(), covered.end(), s.mon) != covered.end();
        bool gameHere = fsMon && (g_cfg.freeAllScreens || isSpan || fsMon == s.mon);

        PlayState want = PlayState::Playing;
        if (!w || s.failed || (w->kind != Kind::Web && !FileExists(w->path)) ||
            (w->kind == Kind::Web && w->path.rfind(L"http", 0) != 0 && !FileExists(w->path))) want = PlayState::Unloaded;
        else if (gameHere || ruleUnload)             want = PlayState::Unloaded;   // free everything for the game
        else if (globalPause || thisCovered)         want = PlayState::Paused;

        // While measuring: the measured wallpaper plays even behind windows; the others pause
        // so the reading only contains it. A game still wins.
        if (!g_measureId.empty() && want != PlayState::Unloaded)
            want = measuringHere ? PlayState::Playing : PlayState::Paused;

        // Deep rest: a screen that has been hidden for 2 minutes gives its memory back too.
        // It reloads (and resumes where it was) the moment the desktop is visible again.
        ULONGLONG nowTick = GetTickCount64();
        if (want == PlayState::Paused && (thisCovered || g_locked || g_displayOff) && w && w->kind != Kind::Image)
        {
            if (s.pausedSince == 0) s.pausedSince = nowTick;
            else if (nowTick - s.pausedSince > 120000) { want = PlayState::Unloaded; anyResting = true; }
        }
        else if (want == PlayState::Playing) s.pausedSince = 0;
        if (measuringHere && want == PlayState::Unloaded && g_gameRunning) g_measureId.clear();

        if (want != PlayState::Unloaded)
        {
            bool reload = s.wallId != w->id || s.wall.path != w->path || s.kind == Kind::None;
            if (reload)
            {
                UnloadContent(s);
                if (!LoadContent(s, *w)) want = PlayState::Unloaded;
            }
            else if (s.wall.speed != w->speed || s.wall.volume != w->volume || s.wall.brightness != w->brightness ||
                     s.wall.saturation != w->saturation || s.wall.fill != w->fill || s.wall.extra != w->extra)
            {
                ApplyLiveSettings(s, *w);
            }
        }

        if (want == PlayState::Unloaded)
        {
            if (s.kind != Kind::None) UnloadContent(s);
            if (s.wnd && IsWindowVisible(s.wnd)) { ShowWindow(s.wnd, SW_HIDE); RepaintDesktop(); }
            continue;
        }

        if (!IsWindowVisible(s.wnd)) { ShowWindow(s.wnd, SW_SHOWNOACTIVATE); InterlockedExchange(&s.needRedraw, 1); }
        if (s.engine)
        {
            s.engine->SetMuted(!(g_cfg.sound && (s.primary || isSpan)));
            if (want == PlayState::Playing) s.engine->Play(); else s.engine->Pause();
        }
        if (s.webWnd)
        {
            PostMessageW(s.webWnd, g_wmWebPause, want == PlayState::Playing ? 0 : 1, 0);
            PostMessageW(s.webWnd, g_wmWebMute, (g_cfg.sound && (s.primary || isSpan)) ? 0 : 1, 0);
        }
        if (want == PlayState::Playing && s.kind == Kind::Scene && s.sceneMeta.audio) anyAudio = true;
        EnterCriticalSection(&g_lock);
        s.state = want;
        LeaveCriticalSection(&g_lock);
        anyLoaded = anyVisible = true;
        anyAnimating |= want == PlayState::Playing && (s.kind == Kind::Video || s.kind == Kind::Gif || s.kind == Kind::Scene || s.kind == Kind::Web);
    }

    if (!g_gameRunning) SyncAccent(colorFrom);

    // Listen to the PC's sound only while a music-reactive scene is actually playing.
    if (anyAudio) g_listener.Start(); else if (g_listener.Running()) g_listener.Stop();
    if (anyLoaded) { StartRenderThread(); WakeRenderer(); }
    if (!anyLoaded && g_d3d)
    {
        EnterCriticalSection(&g_lock);
        ReleaseD3D();   // give the GPU memory back to the game too
        LeaveCriticalSection(&g_lock);
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }

    // Timers run only while they matter. During a game nothing runs: only a focus change wakes us.
    if ((anyVisible || anyResting) && !g_cfg.userPaused && !g_locked && !g_displayOff) SetTimer(g_hwnd, TIMER_RECHECK, RECHECK_MS, nullptr);
    else KillTimer(g_hwnd, TIMER_RECHECK);
    if (anyPlaylist) SetTimer(g_hwnd, TIMER_PLAYLIST, 30000, nullptr); else KillTimer(g_hwnd, TIMER_PLAYLIST);
    if (anyAnimating) SetTimer(g_hwnd, TIMER_STATS, 5000, nullptr); else KillTimer(g_hwnd, TIMER_STATS);
    WriteStatus();
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    MSG m;
    if (!PeekMessageW(&m, g_hwnd, WM_SF_EVAL, WM_SF_EVAL, PM_NOREMOVE)) PostMessageW(g_hwnd, WM_SF_EVAL, 0, 0);
}

// ===========================================================================
// Cost meter: measure what playing each wallpaper actually costs
// ===========================================================================
static PDH_HQUERY   g_pdhQuery = nullptr;
static PDH_HCOUNTER g_pdhGpu = nullptr;
static ULONGLONG    g_lastCpu100ns = 0, g_lastWall = 0;
static double       g_nowCpu = 0, g_nowGpu = 0;           // everything: the player and its web hosts
static double       g_webCpu = 0, g_webGpu = 0;           // the web hosts' part of it
static ULONGLONG    g_lastWeb100ns = 0;
static std::map<std::wstring, std::pair<double, double>> g_cost;   // id -> (cpu%, gpu%) smoothed

static void WriteStats();

static void LoadStats()
{
    bool webCounted = false;
    wchar_t path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\stats.ini", g_dataDir);
    for (auto& [section, kv] : ReadIni(path))
        for (auto& [id, v] : kv)
        {
            double c = 0, g = 0;
            if (section == L"cost" && swscanf_s(v.c_str(), L"%lf,%lf", &c, &g) == 2) g_cost[id] = { c, g };
            webCounted |= section == L"cost" && id == L"web_counted";
        }
    // Up to 1.5 a web page's own processes were left out: forget those readings.
    if (!webCounted) std::erase_if(g_cost, [](auto& c) { auto w = g_cfg.wallpapers.find(c.first); return w != g_cfg.wallpapers.end() && w->second.kind == Kind::Web; });
    if (!webCounted && !g_cost.empty()) WriteStats();
}

static std::set<DWORD> WebPids()
{
    std::set<DWORD> pids;
    std::vector<BYTE> buf(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 256 * sizeof(ULONG_PTR));
    auto* list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(buf.data());
    if (g_webJob && QueryInformationJobObject(g_webJob, JobObjectBasicProcessIdList, list, static_cast<DWORD>(buf.size()), nullptr))
        for (DWORD i = 0; i < list->NumberOfProcessIdsInList; ++i) pids.insert(static_cast<DWORD>(list->ProcessIdList[i]));
    return pids;
}

static void SampleCost()
{
    FILETIME c, e, k, u;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION job = {};
    if (g_webJob) QueryInformationJobObject(g_webJob, JobObjectBasicAccountingInformation, &job, sizeof(job), nullptr);
    ULONGLONG web = job.TotalKernelTime.QuadPart + job.TotalUserTime.QuadPart;
    ULONGLONG cpu = ((static_cast<ULONGLONG>(k.dwHighDateTime) << 32) | k.dwLowDateTime) + ((static_cast<ULONGLONG>(u.dwHighDateTime) << 32) | u.dwLowDateTime);
    ULONGLONG wall = GetTickCount64();
    if (g_lastWall && wall > g_lastWall)
    {
        SYSTEM_INFO si; GetSystemInfo(&si);
        double toPercent = 1 / 10000.0 / (wall - g_lastWall) * 100.0 / std::max<DWORD>(1, si.dwNumberOfProcessors);
        g_webCpu = (web - g_lastWeb100ns) * toPercent;
        g_nowCpu = (cpu - g_lastCpu100ns) * toPercent + g_webCpu;
    }
    g_lastCpu100ns = cpu; g_lastWeb100ns = web; g_lastWall = wall;

    if (!g_pdhQuery)
    {
        if (PdhOpenQueryW(nullptr, 0, &g_pdhQuery) == ERROR_SUCCESS)
        {
            if (PdhAddEnglishCounterW(g_pdhQuery, L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_pdhGpu) != ERROR_SUCCESS) g_pdhGpu = nullptr;
            PdhCollectQueryData(g_pdhQuery);
        }
    }
    else if (g_pdhGpu && PdhCollectQueryData(g_pdhQuery) == ERROR_SUCCESS)
    {
        DWORD size = 0, count = 0;
        PdhGetFormattedCounterArrayW(g_pdhGpu, PDH_FMT_DOUBLE, &size, &count, nullptr);
        if (size)
        {
            std::vector<BYTE> buf(size);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
            if (PdhGetFormattedCounterArrayW(g_pdhGpu, PDH_FMT_DOUBLE, &size, &count, items) == ERROR_SUCCESS)
            {
                double own = 0, webSum = 0;
                std::set<DWORD> webPids = WebPids();
                for (DWORD i = 0; i < count; ++i)
                {
                    DWORD pid = 0;            // "pid_1234_luid_..."
                    if (items[i].FmtValue.CStatus != ERROR_SUCCESS || swscanf_s(items[i].szName, L"pid_%lu", &pid) != 1) continue;
                    if (pid == GetCurrentProcessId()) own += items[i].FmtValue.doubleValue;
                    else if (webPids.count(pid)) webSum += items[i].FmtValue.doubleValue;
                }
                g_webGpu = std::min(100.0, webSum);
                g_nowGpu = std::min(100.0, own + webSum);
            }
        }
    }

    // Attribute the cost to what's playing: web pages share what the web hosts used, the rest share the player's own.
    std::vector<std::pair<std::wstring, bool>> playing;
    for (Screen* s : ActiveScreens()) if (s->state == PlayState::Playing && s->kind != Kind::Image && s->kind != Kind::None) playing.push_back({ s->wallId, s->kind == Kind::Web });
    if (!playing.empty())
    {
        for (auto& [id, isWeb] : playing)
        {
            bool web1 = isWeb;
            double n = static_cast<double>(std::count_if(playing.begin(), playing.end(), [&](auto& p) { return p.second == web1; }));
            double c1 = (isWeb ? g_webCpu : g_nowCpu - g_webCpu) / n, g1 = (isWeb ? g_webGpu : g_nowGpu - g_webGpu) / n;
            auto it = g_cost.find(id);
            if (it == g_cost.end()) g_cost[id] = { c1, g1 };
            else { it->second.first = it->second.first * 0.7 + c1 * 0.3; it->second.second = it->second.second * 0.7 + g1 * 0.3; }
        }
        WriteStats();
    }
    WriteStatus();
}

static void WriteStats()
{
    wchar_t statsPath[MAX_PATH];
    _snwprintf_s(statsPath, MAX_PATH, _TRUNCATE, L"%s\\stats.ini", g_dataDir);
    FILE* f = nullptr;
    if (_wfopen_s(&f, statsPath, L"w, ccs=UTF-8") != 0 || !f) return;
    fwprintf(f, L"# Measured cost while each wallpaper played: CPU %% of the whole PC, GPU %%\n[cost]\nweb_counted = 1\n");
    for (auto& [id, v] : g_cost) fwprintf(f, L"%s = %.2f,%.2f\n", id.c_str(), v.first, v.second);
    fclose(f);
}

static void StartMeasuring(const std::wstring& id)
{
    if (!g_cfg.wallpapers.count(id)) return;
    g_measureId = id;
    g_measureDoneFor = id;
    g_measureTicks = 0;
    g_measureCpu = g_measureGpu = 0;
    g_measureSamples = 0;
    g_lastWall = 0;               // fresh CPU baseline
    SetTimer(g_hwnd, TIMER_MEASURE, 1000, nullptr);
}

static void MeasureTick()
{
    if (g_measureId.empty()) { KillTimer(g_hwnd, TIMER_MEASURE); return; }
    ++g_measureTicks;
    SampleCost();                 // updates g_nowCpu / g_nowGpu
    auto wall = g_cfg.wallpapers.find(g_measureId);
    int warmUp = wall != g_cfg.wallpapers.end() && wall->second.kind == Kind::Web ? 8 : 2;   // loading a page isn't its running cost
    g_measureTotal = warmUp + 8;
    if (g_measureTicks > warmUp) { g_measureCpu += g_nowCpu; g_measureGpu += g_nowGpu; ++g_measureSamples; }
    if (g_measureTicks >= g_measureTotal)
    {
        if (g_measureSamples > 0) g_cost[g_measureId] = { g_measureCpu / g_measureSamples, g_measureGpu / g_measureSamples };
        WriteStats();
        g_measureId.clear();
        KillTimer(g_hwnd, TIMER_MEASURE);
        Evaluate();               // back to normal
    }
}

static const wchar_t* StateName(PlayState s) { return s == PlayState::Playing ? L"playing" : s == PlayState::Paused ? L"paused" : L"off"; }

static void WriteStatus()
{
    wchar_t path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\status.ini", g_dataDir);
    std::wstring tmp = std::wstring(path) + L".tmp";   // swapped in at the end: the app never reads half a file
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"w, ccs=UTF-8") != 0 || !f) return;
    float bands[16] = {}, bass = 0, level = 0;
    if (g_listener.Running()) g_listener.Read(bands, bass, level);
    fwprintf(f, L"[player]\nrunning = true\ngame = %s\nrule = %s\ncpu = %.2f\ngpu = %.2f\nspan = %s\nlistening = %s\naudio_level = %.3f\naudio_packets = %ld\naudio_max_sample = %.4f\naudio_silent_frames = %ld\naudio_error = 0x%08lX (step %d)\n",
        g_gameRunning ? L"true" : L"false", g_activeRuleExe.c_str(), g_nowCpu, g_nowGpu, g_span ? L"true" : L"false",
        g_listener.Running() ? L"true" : L"false", level, g_listener.Packets(), g_listener.MaxSample(), g_listener.SilentFrames(),
        static_cast<unsigned long>(g_listener.Error()), g_listener.Stage());
    fwprintf(f, L"measuring = %s\nmeasure_progress = %d\n", g_measureId.c_str(), g_measureId.empty() ? 0 : std::min(100, g_measureTicks * 100 / g_measureTotal));
    for (Screen* s : ActiveScreens())
        fwprintf(f, L"\n[screen %s]\nnumber = %d\nprimary = %s\nrect = %ld,%ld,%ld,%ld\nwallpaper = %s\nstate = %s\nfailed = %s\n",
            s->id.c_str(), s->number, s->primary ? L"true" : L"false", s->rc.left, s->rc.top, s->rc.right, s->rc.bottom,
            s->wallId.c_str(), StateName(s->state), s->failed ? L"true" : L"false");
    fclose(f);
    MoveFileExW(tmp.c_str(), path, MOVEFILE_REPLACE_EXISTING);
}

// ===========================================================================
// App window launch, tray menu, window procedures
// ===========================================================================
static void OpenAppWindow()
{
    wchar_t dir[MAX_PATH] = {};
    wcscpy_s(dir, g_exePath);
    wchar_t* slash = wcsrchr(dir, L'\\');
    if (slash) *slash = 0;
    wchar_t app[MAX_PATH];
    _snwprintf_s(app, MAX_PATH, _TRUNCATE, L"%s\\app\\StillframeApp.exe", dir);
    if (!FileExists(app)) _snwprintf_s(app, MAX_PATH, _TRUNCATE, L"%s\\StillframeApp.exe", dir);
    // We were just clicked (tray) or started by the user, so let the window come to the front.
    AllowSetForegroundWindow(ASFW_ANY);
    if (FileExists(app)) ShellExecuteW(nullptr, L"open", app, nullptr, nullptr, SW_SHOWNORMAL);
    else ShellExecuteW(nullptr, L"open", g_dataDir, nullptr, nullptr, SW_SHOWNORMAL);
}

static void SetPausedInIni(bool paused)
{
    // The window owns the file, but pausing from the tray must stick across restarts.
    IniData data = ReadIni(g_iniPath);
    if (data.empty() && FileExists(g_iniPath)) return;   // unreadable right now: never overwrite the library
    const wchar_t* value = paused ? L"true" : L"false";
    bool found = false;
    for (auto& [sec, kv] : data) if (Lower(sec) == L"settings") { kv[L"paused"] = value; found = true; }
    if (!found) data.push_back({ L"settings", { { L"paused", value } } });
    WriteIni(g_iniPath, data);
}

// ===========================================================================
// Taskbar engine (Ledge, bundled in "taskbar\"): Stillframe starts it, stops it,
// and its settings live on the Taskbar page of the Stillframe window.
// ===========================================================================
static std::wstring InstallDir()
{
    wchar_t dir[MAX_PATH] = {};
    wcscpy_s(dir, g_exePath);
    if (wchar_t* sl = wcsrchr(dir, L'\\')) *sl = 0;
    return dir;
}

static HWND TaskbarEngineWindow() { return FindWindowW(L"LedgeMainWnd_v9", nullptr); }

// First run: keep the taskbar where it is and give it a clear look.
static void EnsureTaskbarDefaults()
{
    wchar_t local[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
    std::wstring dir = std::wstring(local) + L"\\Ledge", ini = dir + L"\\Ledge.ini";
    if (GetFileAttributesW(ini.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    CreateDirectoryW(dir.c_str(), nullptr);
    APPBARDATA abd = { sizeof(abd) };
    abd.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    const wchar_t* edge = L"bottom";
    if (abd.hWnd && SHAppBarMessage(ABM_GETTASKBARPOS, &abd))
        edge = abd.uEdge == ABE_TOP ? L"top" : abd.uEdge == ABE_LEFT ? L"left" : abd.uEdge == ABE_RIGHT ? L"right" : L"bottom";
    FILE* f = nullptr;
    if (_wfopen_s(&f, ini.c_str(), L"w, ccs=UTF-8") != 0 || !f) return;
    fwprintf(f, L"# Taskbar settings, managed by Stillframe\ntransparency = clear\nposition = %s\ntintcolor = #0F172A\ntintalpha = 60\n"
                L"compact_tray = false\nhub_placement = opposite\nclock_show_day = true\nstartwithwindows = false\n", edge);
    fclose(f);
}

static void SyncTaskbarEngine()
{
    HWND running = TaskbarEngineWindow();
    if (!g_cfg.taskbar)
    {
        if (running) PostMessageW(running, WM_CLOSE, 0, 0);   // Ledge restores the normal taskbar on exit
        return;
    }
    if (running) return;
    std::wstring dir = InstallDir();
    std::wstring ledge = dir + L"\\taskbar\\Ledge.exe";
    if (!FileExists(ledge)) return;
    EnsureTaskbarDefaults();
    std::wstring app = dir + L"\\app\\StillframeApp.exe";
    std::wstring cmd = L"\"" + ledge + L"\" --embedded --minimized --host \"" + app + L"\"";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    std::wstring workDir = dir + L"\\taskbar";
    if (CreateProcessW(ledge.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, workDir.c_str(), &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

static void StopTaskbarEngine()
{
    HWND running = TaskbarEngineWindow();
    if (!running) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(running, &pid);
    HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    PostMessageW(running, WM_CLOSE, 0, 0);
    if (proc) { WaitForSingleObject(proc, 5000); CloseHandle(proc); }
}

// "Open with -> Stillframe": add the file to the library and show it on the main screen.
static void AddToLibraryOnMainScreen(const std::wstring& path)
{
    IniData data = ReadIni(g_iniPath);
    if (data.empty() && FileExists(g_iniPath)) return;   // unreadable right now: never overwrite the library
    std::wstring id;
    for (auto& [sec, kv] : data)
        if (Lower(sec).rfind(L"wallpaper ", 0) == 0 && _wcsicmp(Get(kv, L"path").c_str(), path.c_str()) == 0) id = Trim(sec.substr(10));
    if (id.empty())
    {
        id = L"w" + std::to_wstring(GetTickCount64() % 100000000);
        std::map<std::wstring, std::wstring> kv;
        kv[L"path"] = path;
        kv[L"title"] = StemOf(path);
        data.push_back({ L"wallpaper " + id, kv });
    }
    MONITORINFOEXW mi = {}; mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    std::wstring screenSec = std::wstring(L"screen ") + mi.szDevice;
    bool found = false;
    for (auto& [sec, kv] : data)
    {
        if (_wcsicmp(sec.c_str(), screenSec.c_str()) == 0) { kv[L"wallpaper"] = id; kv.erase(L"playlist"); found = true; }
        if (Lower(sec) == L"settings") { kv.erase(L"span"); kv.erase(L"span_playlist"); kv[L"paused"] = L"false"; }
    }
    if (!found) data.push_back({ screenSec, { { L"wallpaper", id } } });
    WriteIni(g_iniPath, data);
}

enum { IDM_OPEN = 1, IDM_PAUSE, IDM_QUIT };

static void ShowTrayMenu()
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_DEFAULT, IDM_OPEN, L"Open Stillframe");
    AppendMenuW(m, MF_STRING | (g_cfg.userPaused ? MF_CHECKED : 0), IDM_PAUSE, L"Pause all screens");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_QUIT, L"Quit");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    UINT cmd = TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == IDM_OPEN) OpenAppWindow();
    else if (cmd == IDM_PAUSE) { g_cfg.userPaused = !g_cfg.userPaused; SetPausedInIni(g_cfg.userPaused); Evaluate(); }
    else if (cmd == IDM_QUIT) DestroyWindow(g_hwnd);
}

static Screen* ScreenBySerial(UINT serial)
{
    if (!serial) return nullptr;
    for (Screen* s : ActiveScreens()) if (s->serial == serial) return s;
    return nullptr;
}

static LRESULT CALLBACK VideoWndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        Screen* s = reinterpret_cast<Screen*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!s || !s->swap) FillRect(dc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        else { InterlockedExchange(&s->needRedraw, 1); WakeRenderer(); }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (Screen* s = reinterpret_cast<Screen*>(GetWindowLongPtrW(h, GWLP_USERDATA))) { InterlockedExchange(&s->needResize, 1); WakeRenderer(); }
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

static LRESULT CALLBACK MainWndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == g_wmTaskbarCreated && g_wmTaskbarCreated)
    {
        AddTrayIcon();
        for (Screen* s : ActiveScreens()) DestroyScreenWindow(*s);   // the old desktop is gone
        Evaluate();
        return 0;
    }
    if (msg == g_wmReload && g_wmReload)
    {
        LoadConfig();
        for (Screen* s : ActiveScreens()) s->failed = false;
        if (g_cfg.measure.empty()) g_measureDoneFor.clear();   // the app has its answer: "Measure again" may ask anew
        else if (g_cfg.measure != g_measureDoneFor) StartMeasuring(g_cfg.measure);
        Evaluate();
        SyncTaskbarEngine();
        return 0;
    }
    switch (msg)
    {
    case WM_TRAYICON:
        if (LOWORD(l) == WM_LBUTTONUP) OpenAppWindow();
        else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) ShowTrayMenu();
        return 0;
    case WM_TIMER:
        if (w == TIMER_RECHECK || w == TIMER_PLAYLIST) Evaluate();
        else if (w == TIMER_STATS) SampleCost();
        else if (w == TIMER_MEASURE) MeasureTick();
        return 0;
    case WM_SF_EVAL:
        Evaluate();
        return 0;
    case WM_SF_FORMAT:
        if (Screen* s = ScreenBySerial(static_cast<UINT>(w)))
        {
            DWORD vw = 0, vh = 0;
            if (s->engine && SUCCEEDED(s->engine->GetNativeVideoSize(&vw, &vh)) && vw && vh)
            {
                EnterCriticalSection(&g_lock);
                s->vw = vw; s->vh = vh;
                InterlockedExchange(&s->needRedraw, 1);
                LeaveCriticalSection(&g_lock);
            }
        }
        return 0;
    case WM_SF_ERROR:
        if (Screen* s = ScreenBySerial(static_cast<UINT>(w)))
        {
            if (DeviceLost()) { Evaluate(); return 0; }   // not the video's fault
            wchar_t text[256];
            _snwprintf_s(text, _countof(text), _TRUNCATE, L"Windows couldn't play %s (error 0x%08X). Try an MP4 (H.264 or H.265).",
                FileNameOf(s->wall.path).c_str(), static_cast<unsigned>(l));
            ShowBalloon(L"Stillframe can't play that video", text);
            s->failed = true;
            s->failedPath = s->wall.path;
            UnloadContent(*s);
            Evaluate();
        }
        return 0;
    case WM_POWERBROADCAST:
        if (w == PBT_APMPOWERSTATUSCHANGE) Evaluate();
        else if (w == PBT_POWERSETTINGCHANGE)
        {
            auto* pbs = reinterpret_cast<POWERBROADCAST_SETTING*>(l);
            if (pbs && pbs->PowerSetting == GUID_CONSOLE_DISPLAY_STATE && pbs->DataLength >= sizeof(DWORD))
            {
                g_displayOff = *reinterpret_cast<DWORD*>(pbs->Data) == 0;
                Evaluate();
            }
        }
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (w == WTS_SESSION_LOCK)   { g_locked = true;  Evaluate(); }
        if (w == WTS_SESSION_UNLOCK) { g_locked = false; Evaluate(); }
        return 0;
    case WM_DISPLAYCHANGE:
        RebuildScreens();
        Evaluate();
        return 0;
    case WM_SETTINGCHANGE:
        if (w == SPI_SETWORKAREA) { RebuildScreens(); Evaluate(); }
        return 0;
    case WM_DESTROY:
    {
        KillTimer(h, TIMER_RECHECK); KillTimer(h, TIMER_PLAYLIST); KillTimer(h, TIMER_STATS);
        if (g_hookFg) UnhookWinEvent(g_hookFg);
        if (g_hookMin) UnhookWinEvent(g_hookMin);
        WTSUnRegisterSessionNotification(h);
        if (g_displayNotify) UnregisterPowerSettingNotification(g_displayNotify);
        for (Screen* s : ActiveScreens()) DestroyScreenWindow(*s);
        RepaintDesktop();
        StopTaskbarEngine();
        RemoveTrayIcon();
        wchar_t status[MAX_PATH];
        _snwprintf_s(status, MAX_PATH, _TRUNCATE, L"%s\\status.ini", g_dataDir);
        DeleteFileW(status);   // tells the window the player isn't running
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, w, l);
}

// ===========================================================================
// Start-up
// ===========================================================================
static int CloseWindowOfClass(const wchar_t* cls)
{
    HWND running = FindWindowW(cls, nullptr);
    if (!running) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(running, &pid);
    HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    PostMessageW(running, WM_CLOSE, 0, 0);
    if (proc) { WaitForSingleObject(proc, 5000); CloseHandle(proc); }
    return 0;
}

static void BeNiceToGames()
{
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE pt = {};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof(pt));
}

// "Stillframe.exe --snapshot <scene> <out.png> [width height seconds]": render one frame of a
// scene to a PNG. Used to make library thumbnails; audio scenes get a made-up beat.
static int Snapshot()
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 4) return 2;
    std::wstring src = argv[2], out = argv[3];
    UINT w = argc > 5 ? _wtoi(argv[4]) : 640, h = argc > 5 ? _wtoi(argv[5]) : 360;
    double t = argc > 6 ? _wtof(argv[6]) : 4.0;
    LocalFree(argv);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 3;
    InitializeCriticalSection(&g_lock);
    if (!EnsureD3D() || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic)))) return 4;
    scene::Meta meta; ID3D11PixelShader* ps = nullptr; std::wstring err;
    if (!scene::Compile(g_d3d, src, meta, &ps, err)) { fwprintf(stderr, L"%s\n", err.c_str()); return 5; }
    D3D11_BUFFER_DESC cbd = { sizeof(scene::Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* rt = nullptr; ID3D11Texture2D* staging = nullptr; ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(g_d3d->CreateBuffer(&cbd, nullptr, &g_sceneCB)) || FAILED(g_d3d->CreateTexture2D(&td, nullptr, &rt)) ||
        FAILED(g_d3d->CreateRenderTargetView(rt, nullptr, &rtv))) return 6;
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(g_d3d->CreateTexture2D(&td, nullptr, &staging))) return 6;

    scene::Constants c = {};
    c.resolution[0] = static_cast<float>(w); c.resolution[1] = static_cast<float>(h);
    c.time = static_cast<float>(t); c.frame = static_cast<float>(t * 30);
    c.mouse[0] = 0.62f; c.mouse[1] = 0.55f; c.mouse[2] = 1;
    for (int i = 0; i < 16; ++i) c.audio[i] = 0.75f * std::exp(-i / 7.f) * (0.7f + 0.3f * std::sin(i * 1.7f));
    c.bass = 0.7f; c.level = 0.45f;
    std::map<std::wstring, std::wstring> none;
    scene::FillParams(meta, none, c.params);
    c.brightness = 1; c.saturation = 1;
    g_ctx->UpdateSubresource(g_sceneCB, 0, nullptr, &c, 0, 0);
    ResetVertexParams();
    D3D11_VIEWPORT vp = { 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_vs, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShader(ps, nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &g_sceneCB);
    g_ctx->PSSetShaderResources(0, 1, &g_noise);
    g_ctx->PSSetSamplers(0, 1, &g_noiseWrap);
    g_ctx->Draw(3, 0);
    g_ctx->CopyResource(staging, rt);
    D3D11_MAPPED_SUBRESOURCE map = {};
    if (FAILED(g_ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) return 7;
    IWICBitmapEncoder* enc = nullptr; IWICStream* stream = nullptr; IWICBitmapFrameEncode* frame = nullptr;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    bool ok = SUCCEEDED(g_wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(out.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(g_wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
              SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&fmt));
    if (ok)
    {
        std::vector<BYTE> px(static_cast<size_t>(w) * h * 4);
        for (UINT y = 0; y < h; ++y) memcpy(&px[static_cast<size_t>(y) * w * 4], static_cast<BYTE*>(map.pData) + static_cast<size_t>(y) * map.RowPitch, w * 4);
        ok = SUCCEEDED(frame->WritePixels(h, w * 4, static_cast<UINT>(px.size()), px.data())) && SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    }
    g_ctx->Unmap(staging, 0);
    SafeRelease(frame); SafeRelease(enc); SafeRelease(stream);
    SafeRelease(staging); SafeRelease(rtv); SafeRelease(rt); SafeRelease(ps);
    ReleaseD3D();
    SafeRelease(g_wic);
    CoUninitialize();
    return ok ? 0 : 8;
}

int WINAPI wWinMain(_In_ HINSTANCE hInst, _In_opt_ HINSTANCE, _In_ LPWSTR cmdLine, _In_ int)
{
    if (cmdLine && wcsstr(cmdLine, L"--snapshot")) return Snapshot();
    if (cmdLine && wcsstr(cmdLine, L"--exit")) return CloseWindowOfClass(MAIN_CLASS);
    if (cmdLine && wcsstr(cmdLine, L"--restore-pointers")) { RestorePointers(); return 0; }   // the app's Pointers page
    if (cmdLine && wcsstr(cmdLine, L"--reload"))
    {
        HWND running = FindWindowW(MAIN_CLASS, nullptr);
        if (running) PostMessageW(running, RegisterWindowMessageW(L"Stillframe.Reload"), 0, 0);
        return 0;
    }
    if (cmdLine && wcsstr(cmdLine, L"--cleanup"))
    {
        CloseWindowOfClass(MAIN_CLASS);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME);
        RestoreAccent();
        RestorePointers();
        RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Stillframe");
        GetModuleFileNameW(nullptr, g_exePath, MAX_PATH);
        std::wstring ledge = InstallDir() + L"\\taskbar\\Ledge.exe";
        if (FileExists(ledge))
        {
            STARTUPINFOW si = { sizeof(si) };
            PROCESS_INFORMATION pi = {};
            std::wstring cmd = L"\"" + ledge + L"\" --cleanup";
            std::vector<wchar_t> buf(cmd.begin(), cmd.end());
            buf.push_back(0);
            if (CreateProcessW(ledge.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
            {
                WaitForSingleObject(pi.hProcess, 8000);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
        return 0;
    }

    std::wstring argVideo;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; argv && i < argc; ++i)
        {
            const wchar_t* c = nullptr;
            if (!_wcsicmp(argv[i], L"--video") && i + 1 < argc) c = argv[++i];
            else if (argv[i][0] != L'-') c = argv[i];
            wchar_t full[MAX_PATH] = {};
            if (c && GetFullPathNameW(c, MAX_PATH, full, nullptr) && FileExists(full)) argVideo = full;
        }
        if (argv) LocalFree(argv);
    }
    if (!argVideo.empty())
    {
        wchar_t local[MAX_PATH] = {};
        SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
        _snwprintf_s(g_dataDir, MAX_PATH, _TRUNCATE, L"%s\\Stillframe", local);
        CreateDirectoryW(g_dataDir, nullptr);
        _snwprintf_s(g_iniPath, MAX_PATH, _TRUNCATE, L"%s\\Stillframe.ini", g_dataDir);
        AddToLibraryOnMainScreen(argVideo);
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, APP_MUTEX);
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        if (!argVideo.empty())
        {
            HWND running = FindWindowW(MAIN_CLASS, nullptr);
            if (running) PostMessageW(running, RegisterWindowMessageW(L"Stillframe.Reload"), 0, 0);
            if (mutex) CloseHandle(mutex);
            return 0;
        }
        // Already running: a second launch means "show me Stillframe".
        HWND running = FindWindowW(MAIN_CLASS, nullptr);
        if (running && !(cmdLine && wcsstr(cmdLine, L"--minimized"))) PostMessageW(running, WM_TRAYICON, 0, WM_LBUTTONUP);
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    bool startMinimized = cmdLine && wcsstr(cmdLine, L"--minimized");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic))))
        g_wic = nullptr;   // images/GIFs then report as unplayable; video still works
    BeNiceToGames();
    InitializeCriticalSection(&g_lock);
    g_hInst = hInst;

    GetModuleFileNameW(nullptr, g_exePath, MAX_PATH);
    wchar_t local[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
    _snwprintf_s(g_dataDir, MAX_PATH, _TRUNCATE, L"%s\\Stillframe", local);
    CreateDirectoryW(g_dataDir, nullptr);
    _snwprintf_s(g_iniPath, MAX_PATH, _TRUNCATE, L"%s\\Stillframe.ini", g_dataDir);

    // Lull was the old name: close it and remove its autostart before taking over.
    CloseWindowOfClass(L"LullMainWnd_v1");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Lull");
    MigrateOldConfig(local);
    LoadConfig();
    LoadStats();

    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_wmReload = RegisterWindowMessageW(L"Stillframe.Reload");
    g_wmWebPause = RegisterWindowMessageW(L"Stillframe.WebPause");
    g_wmWebMute = RegisterWindowMessageW(L"Stillframe.WebMute");
    g_iconSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassExW(&wc);
    WNDCLASSEXW vc = { sizeof(vc) };
    vc.lpfnWndProc = VideoWndProc;
    vc.hInstance = hInst;
    vc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    vc.lpszClassName = VIDEO_CLASS;
    RegisterClassExW(&vc);

    g_hwnd = CreateWindowExW(0, MAIN_CLASS, APP_NAME, 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    ChangeWindowMessageFilterEx(g_hwnd, g_wmReload, MSGFLT_ALLOW, nullptr);
    AddTrayIcon();
    g_hookFg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_hookMin = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    g_displayNotify = RegisterPowerSettingNotification(g_hwnd, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);

    RebuildScreens();
    Evaluate();
    SyncTaskbarEngine();
    if (!startMinimized) OpenAppWindow();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_listener.Stop();
    StopRenderThread();
    EnterCriticalSection(&g_lock);
    ReleaseD3D();
    LeaveCriticalSection(&g_lock);
    if (g_pdhQuery) PdhCloseQuery(g_pdhQuery);
    SafeRelease(g_wic);
    if (g_iconSmall) DestroyIcon(g_iconSmall);
    MFShutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
