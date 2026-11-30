// Stillframe - a live video wallpaper for Windows 11 that goes still when you play.
//
//   * One video per screen. Each screen pauses on its own when a maximized window covers it.
//   * A fullscreen game (exclusive or borderless) UNLOADS the video: decoder memory and VRAM
//     are released and nothing runs until you're back on the desktop.
//   * Hardware decoding through Media Foundation; frames are copied GPU-to-GPU into a swap
//     chain by one low-priority render thread that blocks completely while nothing plays.
//   * Never injects into Explorer: it only places windows behind the desktop icons.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
#include <stdio.h>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "gdiplus.lib")

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------
#define WM_TRAYICON   (WM_APP + 1)
#define WM_SF_EVAL    (WM_APP + 2)   // re-check what each screen should do
#define WM_SF_FORMAT  (WM_APP + 3)   // wParam = engine serial: video size known
#define WM_SF_ERROR   (WM_APP + 4)   // wParam = engine serial, lParam = HRESULT
#define WM_SF_SHOW    (WM_APP + 5)   // bring the settings window up

#define TIMER_RECHECK 1
#define RECHECK_MS    1500           // only while some wallpaper is on screen

static const wchar_t* APP_NAME     = L"Stillframe";
static const wchar_t* MAIN_CLASS   = L"StillframeMain_v1";
static const wchar_t* VIDEO_CLASS  = L"StillframeVideo_v1";
static const wchar_t* UI_CLASS     = L"StillframeSettings_v1";
static const wchar_t* APP_MUTEX    = L"Local\\StillframeMutex_v1";
static const wchar_t* RUN_KEY      = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";

enum class PlayState { Unloaded, Paused, Playing };
enum class FitMode   { Fill, Fit };
enum class GameMode  { FreeAll, JustThatScreen };

// ---------------------------------------------------------------------------
// Config  (%LOCALAPPDATA%\Stillframe\Stillframe.ini)
// ---------------------------------------------------------------------------
struct ScreenVideo { std::wstring screenId, video; };

struct Config
{
    std::vector<ScreenVideo> videos;     // remembered per screen, even when unplugged
    bool     sound              = false; // main screen only
    bool     userPaused         = false;
    bool     pauseOnBattery     = true;
    bool     pauseWhenMaximized = true;
    GameMode gameMode           = GameMode::FreeAll;
    FitMode  fit                = FitMode::Fill;
    int      maxFps             = 30;
};

static Config  g_cfg;
static wchar_t g_dataDir[MAX_PATH];
static wchar_t g_iniPath[MAX_PATH];
static wchar_t g_exePath[MAX_PATH];

static std::wstring VideoForScreen(const std::wstring& id)
{
    for (auto& v : g_cfg.videos) if (v.screenId == id) return v.video;
    return L"";
}

static void SetVideoForScreen(const std::wstring& id, const std::wstring& video)
{
    for (auto& v : g_cfg.videos)
        if (v.screenId == id) { v.video = video; return; }
    g_cfg.videos.push_back({ id, video });
}

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------
struct Screen
{
    std::wstring id;                 // e.g. \\.\DISPLAY1 (stable across restarts)
    HMONITOR     mon = nullptr;
    RECT         rc = {};
    bool         primary = false;
    int          number = 0;         // 1-based, left to right

    HWND              wnd = nullptr;
    IMFMediaEngine*   engine = nullptr;
    IDXGISwapChain1*  swap = nullptr;
    UINT              serial = 0;    // identifies engine events
    UINT              vw = 0, vh = 0;
    double            resumeAt = 0.0;
    PlayState         state = PlayState::Unloaded;
    bool              failed = false;   // current video couldn't be played
    volatile LONG     needResize = 0;
};

static std::vector<std::unique_ptr<Screen>> g_screens;
static CRITICAL_SECTION g_lock;      // guards g_screens' engines/swap chains vs the render thread
static UINT g_nextSerial = 1;

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------
static HINSTANCE g_hInst = nullptr;
static HWND      g_hwnd = nullptr;      // hidden: tray + system notifications
static HWND      g_ui = nullptr;        // settings window
static HICON     g_iconBig = nullptr, g_iconSmall = nullptr;
static UINT      g_wmTaskbarCreated = 0;
static HWINEVENTHOOK g_hookFg = nullptr, g_hookMin = nullptr;
static HPOWERNOTIFY  g_displayNotify = nullptr;
static ULONG_PTR g_gdiplus = 0;

static bool g_locked = false, g_displayOff = false;
static bool g_gameRunning = false;      // last evaluation saw a fullscreen app

static ID3D11Device*         g_d3d = nullptr;
static IMFDXGIDeviceManager* g_dxgiMgr = nullptr;
static UINT                  g_dxgiToken = 0;

static HANDLE g_renderThread = nullptr, g_renderWake = nullptr, g_renderStop = nullptr;

template <typename T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

static std::wstring Trim(const std::wstring& s)
{
    size_t b = s.find_first_not_of(L" \t\r\n"), e = s.find_last_not_of(L" \t\r\n");
    return (b == std::wstring::npos) ? L"" : s.substr(b, e - b + 1);
}
static bool ParseBool(const std::wstring& v) { return v == L"true" || v == L"1" || v == L"yes" || v == L"on"; }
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

// ---------------------------------------------------------------------------
// Config load/save
// ---------------------------------------------------------------------------
static void LoadConfig()
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_iniPath, L"r, ccs=UTF-8") != 0 || !f) return;
    wchar_t line[2048];
    while (fgetws(line, 2048, f))
    {
        std::wstring s = Trim(line);
        if (s.empty() || s[0] == L'#') continue;
        size_t eq = s.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = Trim(s.substr(0, eq)), v = Trim(s.substr(eq + 1));
        if (k.rfind(L"screen ", 0) == 0)            SetVideoForScreen(Trim(k.substr(7)), v);
        else if (k == L"sound")                     g_cfg.sound = ParseBool(v);
        else if (k == L"paused")                    g_cfg.userPaused = ParseBool(v);
        else if (k == L"pause_on_battery")          g_cfg.pauseOnBattery = ParseBool(v);
        else if (k == L"pause_when_maximized")      g_cfg.pauseWhenMaximized = ParseBool(v);
        else if (k == L"game_mode")                 g_cfg.gameMode = (v == L"screen") ? GameMode::JustThatScreen : GameMode::FreeAll;
        else if (k == L"fit")                       g_cfg.fit = (v == L"fit") ? FitMode::Fit : FitMode::Fill;
        else if (k == L"max_fps")                   g_cfg.maxFps = std::min(60, std::max(5, _wtoi(v.c_str())));
    }
    fclose(f);
}

static void SaveConfig()
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_iniPath, L"w, ccs=UTF-8") != 0 || !f) return;
    fwprintf(f, L"# Stillframe settings. Use the Stillframe window to change them.\n");
    fwprintf(f, L"sound = %s\n", g_cfg.sound ? L"true" : L"false");
    fwprintf(f, L"paused = %s\n", g_cfg.userPaused ? L"true" : L"false");
    fwprintf(f, L"pause_on_battery = %s\n", g_cfg.pauseOnBattery ? L"true" : L"false");
    fwprintf(f, L"pause_when_maximized = %s\n", g_cfg.pauseWhenMaximized ? L"true" : L"false");
    fwprintf(f, L"game_mode = %s\n", g_cfg.gameMode == GameMode::JustThatScreen ? L"screen" : L"all");
    fwprintf(f, L"fit = %s\n", g_cfg.fit == FitMode::Fit ? L"fit" : L"fill");
    fwprintf(f, L"max_fps = %d\n", g_cfg.maxFps);
    for (auto& v : g_cfg.videos)
        if (!v.video.empty()) fwprintf(f, L"screen %s = %s\n", v.screenId.c_str(), v.video.c_str());
    fclose(f);
}

static bool IsAutoStartEnabled()
{
    wchar_t buf[MAX_PATH + 32] = {};
    DWORD sz = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS;
}

static void SetAutoStart(bool enable)
{
    if (enable)
    {
        wchar_t cmd[MAX_PATH + 32];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"\"%s\" --minimized", g_exePath);
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME, REG_SZ, cmd,
            static_cast<DWORD>((wcslen(cmd) + 1) * sizeof(wchar_t)));
    }
    else
    {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME);
    }
}

// ---------------------------------------------------------------------------
// Tray
// ---------------------------------------------------------------------------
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

// ---------------------------------------------------------------------------
// Desktop host: windows go behind the desktop icons
// ---------------------------------------------------------------------------
// Windows 11 24H2+: Progman { SHELLDLL_DefView (icons), WorkerW (static wallpaper) }
//   -> our windows become children of Progman, just below the icons.
// Older builds: icons live in a top-level WorkerW; the wallpaper WorkerW follows it.
static HWND FindDesktopHost(HWND* insertAfter)
{
    *insertAfter = HWND_BOTTOM;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;

    DWORD_PTR res = 0;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);

    HWND defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView && FindWindowExW(progman, nullptr, L"WorkerW", nullptr))
    {
        *insertAfter = defView;
        return progman;
    }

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
    if (progman)
        RedrawWindow(progman, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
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
    SetWindowPos(s.wnd, insertAfter, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
        SWP_NOACTIVATE | SWP_FRAMECHANGED);
    InterlockedExchange(&s.needResize, 1);
    return true;
}

// ---------------------------------------------------------------------------
// Media Foundation
// ---------------------------------------------------------------------------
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
    STDMETHODIMP_(ULONG) Release() override
    {
        ULONG r = InterlockedDecrement(&m_ref);
        if (!r) delete this;
        return r;
    }
    // Runs on a Media Foundation thread: forward to the UI thread by serial, never by pointer.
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

static bool EnsureD3D()
{
    if (g_dxgiMgr) return true;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                         D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &g_d3d, nullptr, nullptr)))
        return false;
    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(g_d3d->QueryInterface(IID_PPV_ARGS(&mt)))) { mt->SetMultithreadProtected(TRUE); mt->Release(); }
    if (FAILED(MFCreateDXGIDeviceManager(&g_dxgiToken, &g_dxgiMgr))) { SafeRelease(g_d3d); return false; }
    if (FAILED(g_dxgiMgr->ResetDevice(g_d3d, g_dxgiToken))) { SafeRelease(g_dxgiMgr); SafeRelease(g_d3d); return false; }
    return true;
}

static void ReleaseD3D() { SafeRelease(g_dxgiMgr); SafeRelease(g_d3d); }

static bool CreateSwapChain(Screen& s)
{
    RECT rc;
    GetClientRect(s.wnd, &rc);
    IDXGIDevice* dev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;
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
    SafeRelease(factory);
    SafeRelease(adapter);
    SafeRelease(dev);
    return SUCCEEDED(hr);
}

// "Fill": crop the video to the screen's shape. "Fit": whole video, black bars.
static MFVideoNormalizedRect SourceCrop(const Screen& s, UINT dstW, UINT dstH)
{
    MFVideoNormalizedRect src = { 0.f, 0.f, 1.f, 1.f };
    if (g_cfg.fit == FitMode::Fit || !s.vw || !s.vh || !dstW || !dstH) return src;
    float va = static_cast<float>(s.vw) / s.vh, da = static_cast<float>(dstW) / dstH;
    if (va > da) { float v = da / va; src.left = (1.f - v) / 2.f; src.right = src.left + v; }
    else if (va < da) { float v = va / da; src.top = (1.f - v) / 2.f; src.bottom = src.top + v; }
    return src;
}

// One thread for all screens: a GPU copy + Present per new frame, then sleep.
static DWORD WINAPI RenderThreadProc(LPVOID)
{
    HANDLE waits[2] = { g_renderStop, g_renderWake };
    for (;;)
    {
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0) break;
        EnterCriticalSection(&g_lock);
        for (auto& sp : g_screens)
        {
            Screen& s = *sp;
            if (s.state != PlayState::Playing || !s.engine || !s.swap) continue;
            if (InterlockedExchange(&s.needResize, 0))
            {
                RECT rc;
                GetClientRect(s.wnd, &rc);
                s.swap->ResizeBuffers(0, std::max<LONG>(rc.right, 1), std::max<LONG>(rc.bottom, 1), DXGI_FORMAT_UNKNOWN, 0);
            }
            LONGLONG pts = 0;
            if (s.engine->OnVideoStreamTick(&pts) != S_OK) continue;
            ID3D11Texture2D* back = nullptr;
            if (FAILED(s.swap->GetBuffer(0, IID_PPV_ARGS(&back)))) continue;
            D3D11_TEXTURE2D_DESC td;
            back->GetDesc(&td);
            MFVideoNormalizedRect src = SourceCrop(s, td.Width, td.Height);
            RECT dst = { 0, 0, static_cast<LONG>(td.Width), static_cast<LONG>(td.Height) };
            MFARGB black = { 0, 0, 0, 255 };
            if (SUCCEEDED(s.engine->TransferVideoFrame(back, &src, &dst, &black)))
                s.swap->Present(0, 0);
            back->Release();
        }
        int fps = g_cfg.maxFps;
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

static bool CreateEngine(Screen& s, const std::wstring& video)
{
    if (s.engine) return true;
    if (!EnsureD3D()) return false;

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

    engine->SetMuted(!(g_cfg.sound && s.primary));
    engine->SetLoop(TRUE);
    engine->SetAutoPlay(FALSE);
    BSTR url = SysAllocString(video.c_str());
    hr = url ? engine->SetSource(url) : E_OUTOFMEMORY;
    SysFreeString(url);
    if (FAILED(hr)) { engine->Shutdown(); engine->Release(); return false; }
    if (s.resumeAt > 0.0) engine->SetCurrentTime(s.resumeAt);

    StartRenderThread();
    EnterCriticalSection(&g_lock);
    s.engine = engine;
    s.serial = serial;
    bool ok = CreateSwapChain(s);
    LeaveCriticalSection(&g_lock);
    return ok;
}

static void DestroyEngine(Screen& s)
{
    if (!s.engine) return;
    EnterCriticalSection(&g_lock);
    s.resumeAt = s.engine->GetCurrentTime();
    s.engine->Shutdown();
    SafeRelease(s.engine);
    SafeRelease(s.swap);       // frees the frame buffers (VRAM)
    s.state = PlayState::Unloaded;
    s.serial = 0;
    s.vw = s.vh = 0;
    LeaveCriticalSection(&g_lock);
}

static void DestroyScreen(Screen& s)
{
    DestroyEngine(s);
    if (s.wnd) { DestroyWindow(s.wnd); s.wnd = nullptr; }
}

// ---------------------------------------------------------------------------
// Monitors
// ---------------------------------------------------------------------------
static void RefreshUi();

// Rebuild the screen list after start-up or a display change, keeping running screens.
static void RebuildScreens()
{
    struct Found { std::wstring id; HMONITOR mon; RECT rc; bool primary; };
    std::vector<Found> found;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(m, &mi))
            reinterpret_cast<std::vector<Found>*>(lp)->push_back(
                { mi.szDevice, m, mi.rcMonitor, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0 });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.rc.left != b.rc.left ? a.rc.left < b.rc.left : a.rc.top < b.rc.top;
    });

    // Drop screens that disappeared.
    for (size_t i = 0; i < g_screens.size();)
    {
        bool still = std::any_of(found.begin(), found.end(), [&](const Found& f) { return f.id == g_screens[i]->id; });
        if (still) { ++i; continue; }
        DestroyScreen(*g_screens[i]);
        EnterCriticalSection(&g_lock);
        g_screens.erase(g_screens.begin() + i);
        LeaveCriticalSection(&g_lock);
    }

    // Add new screens / update moved ones, in left-to-right order.
    std::vector<std::unique_ptr<Screen>> ordered;
    EnterCriticalSection(&g_lock);
    for (size_t i = 0; i < found.size(); ++i)
    {
        std::unique_ptr<Screen> s;
        for (auto& existing : g_screens)
            if (existing && existing->id == found[i].id) { s = std::move(existing); break; }
        if (!s) { s = std::make_unique<Screen>(); s->id = found[i].id; }
        bool moved = !EqualRect(&s->rc, &found[i].rc);
        s->mon = found[i].mon;
        s->rc = found[i].rc;
        s->primary = found[i].primary;
        s->number = static_cast<int>(i) + 1;
        if (moved && s->wnd) s->needResize = 1;
        ordered.push_back(std::move(s));
    }
    g_screens = std::move(ordered);
    LeaveCriticalSection(&g_lock);

    for (auto& s : g_screens)
        if (s->wnd) AttachScreenWindow(*s);   // re-position after a layout change
}

// ---------------------------------------------------------------------------
// Should each screen play?
// ---------------------------------------------------------------------------
static bool IsShellWindow(HWND h)
{
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    return !_wcsicmp(cls, L"Progman") || !_wcsicmp(cls, L"WorkerW") ||
           !_wcsicmp(cls, L"Shell_TrayWnd") || !_wcsicmp(cls, L"Shell_SecondaryTrayWnd");
}

static bool IsCloaked(HWND h)
{
    DWORD c = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof(c))) && c;
}

// The monitor running a fullscreen game/video right now, or null.
static HMONITOR FullscreenMonitor()
{
    HWND fg = GetForegroundWindow();
    QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
    bool d3dFull = SUCCEEDED(SHQueryUserNotificationState(&q)) &&
                   (q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_PRESENTATION_MODE);
    if (d3dFull)
    {
        HMONITOR m = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) : nullptr;
        return m ? m : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    }
    if (!fg || fg == g_hwnd || fg == g_ui || IsShellWindow(fg) || IsIconic(fg)) return nullptr;
    HMONITOR m = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    MONITORINFO mi = { sizeof(mi) };
    RECT wr = {};
    if (!m || !GetMonitorInfoW(m, &mi) || !GetWindowRect(fg, &wr)) return nullptr;
    bool covers = wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
                  wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
    return covers ? m : nullptr;
}

// Monitors fully hidden by a maximized window.
static std::vector<HMONITOR> CoveredMonitors()
{
    std::vector<HMONITOR> out;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        if (!IsWindowVisible(h) || IsIconic(h) || !IsZoomed(h) || IsCloaked(h) || IsShellWindow(h) || h == g_ui) return TRUE;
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

static void Evaluate()
{
    bool globalPause = g_cfg.userPaused || g_locked || g_displayOff ||
                       (g_cfg.pauseOnBattery && IsOnBatteryOrSaver());
    HMONITOR fsMon = FullscreenMonitor();
    g_gameRunning = fsMon != nullptr;
    std::vector<HMONITOR> covered;
    if (g_cfg.pauseWhenMaximized) covered = CoveredMonitors();

    bool anyPlaying = false, anyVisible = false, anyEngine = false;
    for (auto& sp : g_screens)
    {
        Screen& s = *sp;
        std::wstring video = VideoForScreen(s.id);
        PlayState want = PlayState::Playing;
        if (video.empty() || s.failed || !FileExists(video))                       want = PlayState::Unloaded;
        else if (fsMon && (g_cfg.gameMode == GameMode::FreeAll || fsMon == s.mon)) want = PlayState::Unloaded;
        else if (globalPause)                                                     want = PlayState::Paused;
        else if (std::find(covered.begin(), covered.end(), s.mon) != covered.end()) want = PlayState::Paused;

        if (want != PlayState::Unloaded && !s.engine)
            if (!AttachScreenWindow(s) || !CreateEngine(s, video)) want = PlayState::Unloaded;

        if (want == PlayState::Unloaded)
        {
            DestroyEngine(s);
            if (s.wnd && IsWindowVisible(s.wnd)) { ShowWindow(s.wnd, SW_HIDE); RepaintDesktop(); }
        }
        else
        {
            if (!IsWindowVisible(s.wnd)) ShowWindow(s.wnd, SW_SHOWNOACTIVATE);
            if (want == PlayState::Playing) s.engine->Play(); else s.engine->Pause();
            EnterCriticalSection(&g_lock);
            s.state = want;
            LeaveCriticalSection(&g_lock);
            anyEngine = true;
            anyVisible = true;
            anyPlaying |= (want == PlayState::Playing);
        }
    }

    if (g_renderWake) { if (anyPlaying) SetEvent(g_renderWake); else ResetEvent(g_renderWake); }
    if (!anyEngine && g_d3d)
    {
        ReleaseD3D();   // give the GPU memory back to the game too
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }

    // Slow re-check only while some wallpaper is on screen (to notice maximize/restore).
    // During a game nothing runs: only a focus change wakes Stillframe.
    if (anyVisible && !g_cfg.userPaused && !g_locked && !g_displayOff)
        SetTimer(g_hwnd, TIMER_RECHECK, RECHECK_MS, nullptr);
    else
        KillTimer(g_hwnd, TIMER_RECHECK);
    RefreshUi();
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    MSG m;   // coalesce bursts (Alt+Tab) into one evaluation
    if (!PeekMessageW(&m, g_hwnd, WM_SF_EVAL, WM_SF_EVAL, PM_NOREMOVE))
        PostMessageW(g_hwnd, WM_SF_EVAL, 0, 0);
}

// ---------------------------------------------------------------------------
// Settings window (custom-drawn, dark)
// ---------------------------------------------------------------------------
enum HitId
{
    HIT_NONE = 0,
    HIT_SCREEN = 100,          // + index
    HIT_CHOOSE = 200, HIT_CLEAR, HIT_ALL,
    HIT_FIT_FILL, HIT_FIT_FIT,
    HIT_FPS = 300,             // + fps
    HIT_SOUND = 400, HIT_PAUSE, HIT_GAME_ALL, HIT_GAME_SCREEN, HIT_MAXIMIZED, HIT_BATTERY, HIT_AUTOSTART,
    HIT_FOLDER = 500, HIT_QUIT,
};

struct Hit { RECT rc; int id; };
static std::vector<Hit> g_hits;
static int  g_hover = HIT_NONE;
static int  g_selected = 0;       // index into g_screens
static bool g_tracking = false;

static float g_scale = 1.f;
static float S(float v) { return v * g_scale; }

static Gdiplus::Color Rgb(int r, int g, int b, int a = 255) { return Gdiplus::Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g), static_cast<BYTE>(b)); }

static const Gdiplus::Color C_BG      = Rgb(16, 17, 24);
static const Gdiplus::Color C_CARD    = Rgb(25, 27, 38);
static const Gdiplus::Color C_LINE    = Rgb(43, 46, 64);
static const Gdiplus::Color C_TEXT    = Rgb(238, 240, 248);
static const Gdiplus::Color C_MUTED   = Rgb(150, 156, 182);
static const Gdiplus::Color C_ACCENT  = Rgb(124, 108, 255);
static const Gdiplus::Color C_ACCENT2 = Rgb(160, 148, 255);
static const Gdiplus::Color C_GREEN   = Rgb(64, 214, 148);
static const Gdiplus::Color C_AMBER   = Rgb(245, 186, 72);
static const Gdiplus::Color C_GREY    = Rgb(98, 104, 128);

static void AddHit(float x, float y, float w, float h, int id)
{
    g_hits.push_back({ { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) }, id });
}

static void RoundRect(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r)
{
    float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

static void FillRound(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color fill, Gdiplus::Color border = Rgb(0, 0, 0, 0))
{
    Gdiplus::GraphicsPath p;
    RoundRect(p, x, y, w, h, r);
    Gdiplus::SolidBrush b(fill);
    g.FillPath(&b, &p);
    if (border.GetA())
    {
        Gdiplus::Pen pen(border, S(1));
        g.DrawPath(&pen, &p);
    }
}

struct Fonts
{
    Gdiplus::FontFamily family{ L"Segoe UI" };
    std::unique_ptr<Gdiplus::Font> title, body, bold, caption, section;
    Fonts()
    {
        title   = std::make_unique<Gdiplus::Font>(&family, S(22), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        body    = std::make_unique<Gdiplus::Font>(&family, S(13), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        bold    = std::make_unique<Gdiplus::Font>(&family, S(13), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        caption   = std::make_unique<Gdiplus::Font>(&family, S(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        section = std::make_unique<Gdiplus::Font>(&family, S(10.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    }
};

static void Text(Gdiplus::Graphics& g, const std::wstring& s, Gdiplus::Font* f, Gdiplus::Color c,
    float x, float y, float w, float h, Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear)
{
    Gdiplus::StringFormat sf;
    sf.SetAlignment(align);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::SolidBrush b(c);
    g.DrawString(s.c_str(), -1, f, Gdiplus::RectF(x, y, w, h), &sf, &b);
}

static void Button(Gdiplus::Graphics& g, Fonts& f, const std::wstring& label, float x, float y, float w, float h, int id, bool selected = false, bool danger = false)
{
    bool hov = g_hover == id;
    Gdiplus::Color fill = selected ? C_ACCENT : (hov ? Rgb(44, 47, 68) : Rgb(33, 36, 52));
    Gdiplus::Color border = selected ? C_ACCENT2 : (danger ? Rgb(140, 60, 74) : (hov ? Rgb(90, 96, 130) : C_LINE));
    if (danger && hov) fill = Rgb(92, 38, 50);
    FillRound(g, x, y, w, h, S(7), fill, border);
    Text(g, label, selected ? f.bold.get() : f.body.get(), C_TEXT, x, y, w, h, Gdiplus::StringAlignmentCenter);
    AddHit(x, y, w, h, id);
}

static void Toggle(Gdiplus::Graphics& g, Fonts& f, const std::wstring& label, const std::wstring& hint, float x, float y, float w, int id, bool on)
{
    float h = S(hint.empty() ? 36.f : 46.f);
    if (g_hover == id) FillRound(g, x - S(8), y, w + S(16), h, S(8), Rgb(31, 34, 49));
    Text(g, label, f.body.get(), C_TEXT, x, y + S(hint.empty() ? 0.f : 4.f), w - S(60), S(hint.empty() ? 36.f : 22.f));
    if (!hint.empty()) Text(g, hint, f.caption.get(), C_MUTED, x, y + S(22), w - S(60), S(18));
    float tw = S(42), th = S(22), tx = x + w - tw, ty = y + (h - th) / 2;
    FillRound(g, tx, ty, tw, th, th / 2, on ? C_ACCENT : Rgb(50, 54, 74));
    Gdiplus::SolidBrush knob(C_TEXT);
    float k = th - S(6);
    g.FillEllipse(&knob, on ? tx + tw - k - S(3) : tx + S(3), ty + S(3), k, k);
    AddHit(x - S(8), y, w + S(16), h, id);
}

static float SectionHeader(Gdiplus::Graphics& g, Fonts& f, const wchar_t* title, float x, float y, float w)
{
    Text(g, title, f.section.get(), C_ACCENT2, x, y, w, S(18));
    return y + S(22);
}

static std::wstring StatusLine(Gdiplus::Color* dot)
{
    int playing = 0, withVideo = 0;
    for (auto& s : g_screens)
    {
        if (!VideoForScreen(s->id).empty()) ++withVideo;
        if (s->state == PlayState::Playing) ++playing;
    }
    *dot = C_GREY;
    if (withVideo == 0) return L"No video chosen yet";
    if (g_cfg.userPaused) { *dot = C_AMBER; return L"Paused"; }
    if (g_gameRunning && playing == 0) { *dot = C_GREY; return L"Sleeping while you play"; }
    if (playing == 0) { *dot = C_AMBER; return L"Paused for now"; }
    *dot = C_GREEN;
    wchar_t buf[64] = {};
    if (g_screens.size() == 1) wcscpy_s(buf, L"Playing");
    else _snwprintf_s(buf, _countof(buf), _TRUNCATE, L"Playing on %d of %d screens", playing, static_cast<int>(g_screens.size()));
    return buf;
}

static void PaintUi(HDC hdc, int width, int height)
{
    g_hits.clear();
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    Gdiplus::SolidBrush bg(C_BG);
    g.FillRectangle(&bg, 0, 0, width, height);
    Fonts f;

    const float pad = S(22), W = width - pad * 2;
    float y = S(18);

    // Header
    Text(g, APP_NAME, f.title.get(), C_TEXT, pad, y, W * 0.5f, S(30));
    Gdiplus::Color dot;
    std::wstring status = StatusLine(&dot);
    Gdiplus::SolidBrush dotBrush(dot);
    Gdiplus::RectF measured;
    g.MeasureString(status.c_str(), -1, f.body.get(), Gdiplus::PointF(0, 0), &measured);
    float sx = pad + W - measured.Width;
    g.FillEllipse(&dotBrush, sx - S(14), y + S(11), S(8), S(8));
    Text(g, status, f.body.get(), C_MUTED, pad, y, W, S(30), Gdiplus::StringAlignmentFar);
    y += S(30);
    Text(g, L"Your desktop, alive. Still the moment you play.", f.caption.get(), C_MUTED, pad, y, W, S(18));
    y += S(30);

    // Screens card: a little map of the monitors
    float cardY = y, mapH = S(130);
    float cardH = S(14) + mapH + S(12) + S(24) + S(34) + S(12) + S(36) + S(16);
    FillRound(g, pad, cardY, W, cardH, S(12), C_CARD, C_LINE);
    float cx = pad + S(16), cw = W - S(32);
    y = SectionHeader(g, f, L"SCREENS", cx, cardY + S(12), cw);

    if (!g_screens.empty())
    {
        if (g_selected >= static_cast<int>(g_screens.size())) g_selected = 0;
        RECT bounds = g_screens[0]->rc;
        for (auto& s : g_screens) UnionRect(&bounds, &bounds, &s->rc);
        float bw = static_cast<float>(bounds.right - bounds.left), bh = static_cast<float>(bounds.bottom - bounds.top);
        float k = std::min(cw / bw, (mapH - S(10)) / bh);
        float ox = cx + (cw - bw * k) / 2, oy = y + (mapH - bh * k) / 2;
        for (size_t i = 0; i < g_screens.size(); ++i)
        {
            Screen& s = *g_screens[i];
            float rx = ox + (s.rc.left - bounds.left) * k + S(3), ry = oy + (s.rc.top - bounds.top) * k + S(3);
            float rw = (s.rc.right - s.rc.left) * k - S(6), rh = (s.rc.bottom - s.rc.top) * k - S(6);
            bool sel = static_cast<int>(i) == g_selected, hov = g_hover == HIT_SCREEN + static_cast<int>(i);
            FillRound(g, rx, ry, rw, rh, S(8), sel ? Rgb(38, 36, 72) : (hov ? Rgb(36, 39, 56) : Rgb(30, 32, 46)),
                sel ? C_ACCENT : (hov ? Rgb(90, 96, 130) : C_LINE));
            if (sel) { Gdiplus::Pen p(C_ACCENT, S(2)); Gdiplus::GraphicsPath gp; RoundRect(gp, rx, ry, rw, rh, S(8)); g.DrawPath(&p, &gp); }
            Text(g, std::to_wstring(s.number), f.title.get(), sel ? C_TEXT : C_MUTED, rx, ry + rh * 0.12f, rw, rh * 0.45f, Gdiplus::StringAlignmentCenter);
            std::wstring v = VideoForScreen(s.id);
            Text(g, v.empty() ? L"No video" : FileNameOf(v), f.caption.get(), C_MUTED, rx + S(6), ry + rh * 0.55f, rw - S(12), S(18), Gdiplus::StringAlignmentCenter);
            Gdiplus::Color sc = s.state == PlayState::Playing ? C_GREEN : s.state == PlayState::Paused ? C_AMBER : C_GREY;
            Gdiplus::SolidBrush sb(sc);
            g.FillEllipse(&sb, rx + S(8), ry + S(8), S(7), S(7));
            AddHit(rx, ry, rw, rh, HIT_SCREEN + static_cast<int>(i));
        }
        y += mapH + S(12);

        Screen& sel = *g_screens[g_selected];
        wchar_t info[160];
        _snwprintf_s(info, _countof(info), _TRUNCATE, L"Screen %d  \x00B7  %ld \x00D7 %ld%s", sel.number,
            sel.rc.right - sel.rc.left, sel.rc.bottom - sel.rc.top, sel.primary ? L"  \x00B7  Main screen" : L"");
        Text(g, info, f.bold.get(), C_TEXT, cx, y, cw, S(24));
        y += S(24);
        std::wstring v = VideoForScreen(sel.id);
        std::wstring vl = v.empty() ? L"No video. Choose one to bring this screen to life."
                                    : (sel.failed ? L"Can't play: " + FileNameOf(v) : FileNameOf(v));
        Text(g, vl, f.body.get(), sel.failed ? C_AMBER : C_MUTED, cx, y, cw, S(34));
        y += S(34) + S(12);
        float bx = cx;
        Button(g, f, L"Choose video\x2026", bx, y, S(132), S(36), HIT_CHOOSE, true); bx += S(140);
        if (!v.empty()) { Button(g, f, L"Remove", bx, y, S(92), S(36), HIT_CLEAR); bx += S(100); }
        if (!v.empty() && g_screens.size() > 1) Button(g, f, L"Use on all screens", bx, y, S(160), S(36), HIT_ALL);
    }
    y = cardY + cardH + S(14);

    // Two columns: Playback | Gaming & power
    const float gap = S(14), colW = (W - gap) / 2;
    const float rowH = S(14) + S(22) + S(56) + S(46) * 2 + S(36) + S(10);

    float px = pad;
    FillRound(g, px, y, colW, rowH, S(12), C_CARD, C_LINE);
    cx = px + S(16); cw = colW - S(32);
    float ry = SectionHeader(g, f, L"PLAYBACK", cx, y + S(12), cw);
    Text(g, L"Fit", f.body.get(), C_TEXT, cx, ry, S(60), S(32));
    Button(g, f, L"Fill", cx + cw - S(176), ry, S(84), S(32), HIT_FIT_FILL, g_cfg.fit == FitMode::Fill);
    Button(g, f, L"Whole", cx + cw - S(84), ry, S(84), S(32), HIT_FIT_FIT, g_cfg.fit == FitMode::Fit);
    ry += S(42);
    Text(g, L"Max FPS", f.body.get(), C_TEXT, cx, ry, S(80), S(32));
    const int fpsOpts[] = { 15, 24, 30, 60 };
    for (int i = 0; i < 4; ++i)
        Button(g, f, std::to_wstring(fpsOpts[i]), cx + cw - S(176) + i * S(44), ry, S(40), S(32), HIT_FPS + fpsOpts[i], g_cfg.maxFps == fpsOpts[i]);
    ry += S(44);
    Toggle(g, f, L"Sound", L"Main screen only", cx, ry, cw, HIT_SOUND, g_cfg.sound); ry += S(48);
    Toggle(g, f, L"Pause all screens", L"", cx, ry, cw, HIT_PAUSE, g_cfg.userPaused);

    float gx = pad + colW + gap;
    FillRound(g, gx, y, colW, rowH, S(12), C_CARD, C_LINE);
    cx = gx + S(16); cw = colW - S(32);
    ry = SectionHeader(g, f, L"GAMING & POWER", cx, y + S(12), cw);
    Text(g, L"When a game goes fullscreen", f.body.get(), C_TEXT, cx, ry, cw, S(22));
    ry += S(24);
    Button(g, f, L"Free every screen", cx, ry, (cw - S(8)) / 2, S(30), HIT_GAME_ALL, g_cfg.gameMode == GameMode::FreeAll);
    Button(g, f, L"Only that one", cx + (cw + S(8)) / 2, ry, (cw - S(8)) / 2, S(30), HIT_GAME_SCREEN, g_cfg.gameMode == GameMode::JustThatScreen);
    ry += S(34);
    Toggle(g, f, L"Pause behind maximized windows", L"Only the covered screen", cx, ry, cw, HIT_MAXIMIZED, g_cfg.pauseWhenMaximized); ry += S(46);
    Toggle(g, f, L"Pause on battery", L"Or when battery saver is on", cx, ry, cw, HIT_BATTERY, g_cfg.pauseOnBattery); ry += S(46);
    Toggle(g, f, L"Start with Windows", L"", cx, ry, cw, HIT_AUTOSTART, IsAutoStartEnabled());
    y += rowH + S(16);

    // Footer
    Button(g, f, L"Open settings folder", pad, y, S(170), S(34), HIT_FOLDER);
    Button(g, f, L"Quit Stillframe", pad + W - S(140), y, S(140), S(34), HIT_QUIT, false, true);
    y += S(40);
    Text(g, L"Closing this window keeps Stillframe running in the tray.", f.caption.get(), C_MUTED, pad, y, W, S(18), Gdiplus::StringAlignmentCenter);
}

static int UiHitTest(int x, int y)
{
    POINT pt = { x, y };
    for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it)
        if (PtInRect(&it->rc, pt)) return it->id;
    return HIT_NONE;
}

static void RefreshUi()
{
    if (g_ui && IsWindowVisible(g_ui)) InvalidateRect(g_ui, nullptr, FALSE);
}

static bool PickVideoFile(HWND owner, std::wstring& out)
{
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    COMDLG_FILTERSPEC types[] = {
        { L"Videos", L"*.mp4;*.m4v;*.mov;*.wmv;*.mkv;*.webm;*.avi" },
        { L"All files", L"*.*" },
    };
    dlg->SetFileTypes(ARRAYSIZE(types), types);
    dlg->SetTitle(L"Choose a video for this screen");
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner)))
    {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)))
        {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                out = path;
                CoTaskMemFree(path);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

// Changing a screen's video: drop its old engine so the next evaluation loads the new file.
static void ApplyVideo(Screen& s, const std::wstring& video)
{
    SetVideoForScreen(s.id, video);
    DestroyEngine(s);
    s.resumeAt = 0.0;
    s.failed = false;
}

static void OnUiClick(int id)
{
    Screen* sel = (g_selected < static_cast<int>(g_screens.size())) ? g_screens[g_selected].get() : nullptr;
    bool reevaluate = true;
    if (id >= HIT_SCREEN && id < HIT_SCREEN + 100)
    {
        g_selected = id - HIT_SCREEN;
        reevaluate = false;
    }
    else if (id >= HIT_FPS && id < HIT_FPS + 100)
    {
        EnterCriticalSection(&g_lock);
        g_cfg.maxFps = id - HIT_FPS;
        LeaveCriticalSection(&g_lock);
    }
    else switch (id)
    {
    case HIT_CHOOSE:
    {
        std::wstring path;
        if (sel && PickVideoFile(g_ui, path))
        {
            ApplyVideo(*sel, path);
            g_cfg.userPaused = false;
        }
        break;
    }
    case HIT_CLEAR:   if (sel) ApplyVideo(*sel, L""); break;
    case HIT_ALL:
        if (sel)
        {
            std::wstring v = VideoForScreen(sel->id);
            for (auto& s : g_screens) if (s.get() != sel && VideoForScreen(s->id) != v) ApplyVideo(*s, v);
        }
        break;
    case HIT_FIT_FILL: g_cfg.fit = FitMode::Fill; break;
    case HIT_FIT_FIT:  g_cfg.fit = FitMode::Fit;  break;
    case HIT_SOUND:
        g_cfg.sound = !g_cfg.sound;
        for (auto& s : g_screens) if (s->engine) s->engine->SetMuted(!(g_cfg.sound && s->primary));
        break;
    case HIT_PAUSE:       g_cfg.userPaused = !g_cfg.userPaused; break;
    case HIT_GAME_ALL:    g_cfg.gameMode = GameMode::FreeAll; break;
    case HIT_GAME_SCREEN: g_cfg.gameMode = GameMode::JustThatScreen; break;
    case HIT_MAXIMIZED:   g_cfg.pauseWhenMaximized = !g_cfg.pauseWhenMaximized; break;
    case HIT_BATTERY:     g_cfg.pauseOnBattery = !g_cfg.pauseOnBattery; break;
    case HIT_AUTOSTART:   SetAutoStart(!IsAutoStartEnabled()); break;
    case HIT_FOLDER:      ShellExecuteW(nullptr, L"open", g_dataDir, nullptr, nullptr, SW_SHOWNORMAL); reevaluate = false; break;
    case HIT_QUIT:        DestroyWindow(g_hwnd); return;
    default: return;
    }
    SaveConfig();
    if (reevaluate) Evaluate(); else RefreshUi();
}

static void LayoutUi()
{
    UINT dpi = GetDpiForWindow(g_ui);
    g_scale = dpi / 96.f;
    RECT rc = { 0, 0, static_cast<LONG>(S(780)), static_cast<LONG>(S(690)) };
    AdjustWindowRectExForDpi(&rc, GetWindowLongW(g_ui, GWL_STYLE), FALSE, 0, dpi);
    SetWindowPos(g_ui, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ShowUi()
{
    if (!g_ui) return;
    if (!IsWindowVisible(g_ui))
    {
        LayoutUi();
        // Center on the screen with the mouse.
        POINT pt; GetCursorPos(&pt);
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
        RECT wr; GetWindowRect(g_ui, &wr);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        SetWindowPos(g_ui, nullptr, mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2,
            std::max<LONG>(mi.rcWork.top, mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }
    ShowWindow(g_ui, SW_SHOW);
    if (IsIconic(g_ui)) ShowWindow(g_ui, SW_RESTORE);
    SetForegroundWindow(g_ui);
    RefreshUi();
}

static LRESULT CALLBACK UiWndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        PaintUi(mem, rc.right, rc.bottom);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE:
    {
        if (!g_tracking)
        {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            g_tracking = true;
        }
        int hit = UiHitTest(static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)));
        if (hit != g_hover) { g_hover = hit; InvalidateRect(h, nullptr, FALSE); }
        SetCursor(LoadCursorW(nullptr, hit ? IDC_HAND : IDC_ARROW));
        return 0;
    }
    case WM_MOUSELEAVE:
        g_tracking = false;
        if (g_hover) { g_hover = HIT_NONE; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) return TRUE;   // set in WM_MOUSEMOVE
        break;
    case WM_LBUTTONUP:
    {
        int hit = UiHitTest(static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)));
        if (hit) OnUiClick(hit);
        return 0;
    }
    case WM_DPICHANGED:
    {
        RECT* r = reinterpret_cast<RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutUi();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_CLOSE:
        ShowWindow(h, SW_HIDE);   // keep running in the tray
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

// ---------------------------------------------------------------------------
// Tray menu & main window
// ---------------------------------------------------------------------------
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
    if (cmd == IDM_OPEN) ShowUi();
    else if (cmd == IDM_PAUSE) { g_cfg.userPaused = !g_cfg.userPaused; SaveConfig(); Evaluate(); }
    else if (cmd == IDM_QUIT) DestroyWindow(g_hwnd);
}

static Screen* ScreenBySerial(UINT serial)
{
    for (auto& s : g_screens) if (s->serial == serial && serial) return s.get();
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
        if (!s || !s->engine) FillRect(dc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
    {
        Screen* s = reinterpret_cast<Screen*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (s) InterlockedExchange(&s->needResize, 1);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, w, l);
}

static LRESULT CALLBACK MainWndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == g_wmTaskbarCreated && g_wmTaskbarCreated)
    {
        // Explorer restarted: our windows went with the old desktop. Rebuild them.
        AddTrayIcon();
        for (auto& s : g_screens) DestroyScreen(*s);
        Evaluate();
        return 0;
    }
    switch (msg)
    {
    case WM_TRAYICON:
        if (LOWORD(l) == WM_LBUTTONUP) ShowUi();
        else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) ShowTrayMenu();
        return 0;
    case WM_SF_SHOW:
        ShowUi();
        return 0;
    case WM_TIMER:
        if (w == TIMER_RECHECK) Evaluate();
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
                LeaveCriticalSection(&g_lock);
            }
        }
        return 0;
    case WM_SF_ERROR:
        if (Screen* s = ScreenBySerial(static_cast<UINT>(w)))
        {
            wchar_t text[256];
            _snwprintf_s(text, _countof(text), _TRUNCATE,
                L"Screen %d: Windows couldn't play %s (error 0x%08X). Try an MP4 (H.264 or H.265).",
                s->number, FileNameOf(VideoForScreen(s->id)).c_str(), static_cast<unsigned>(l));
            ShowBalloon(L"Stillframe can't play that video", text);
            DestroyEngine(*s);
            s->failed = true;   // stop retrying until a different video is chosen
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
                g_displayOff = (*reinterpret_cast<DWORD*>(pbs->Data) == 0);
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
        KillTimer(h, TIMER_RECHECK);
        if (g_hookFg) UnhookWinEvent(g_hookFg);
        if (g_hookMin) UnhookWinEvent(g_hookMin);
        WTSUnRegisterSessionNotification(h);
        if (g_displayNotify) UnregisterPowerSettingNotification(g_displayNotify);
        for (auto& s : g_screens) DestroyScreen(*s);
        RepaintDesktop();
        if (g_ui) { DestroyWindow(g_ui); g_ui = nullptr; }
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

// ---------------------------------------------------------------------------
// Start-up helpers
// ---------------------------------------------------------------------------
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

// The app used to be called "Lull": close it, take over its video, remove its autostart.
static void MigrateFromLull(const wchar_t* localAppData)
{
    CloseWindowOfClass(L"LullMainWnd_v1");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Lull");
    if (GetFileAttributesW(g_iniPath) != INVALID_FILE_ATTRIBUTES) return;
    wchar_t oldIni[MAX_PATH];
    _snwprintf_s(oldIni, MAX_PATH, _TRUNCATE, L"%s\\Lull\\Lull.ini", localAppData);
    FILE* f = nullptr;
    if (_wfopen_s(&f, oldIni, L"r, ccs=UTF-8") != 0 || !f) return;
    wchar_t line[2048];
    while (fgetws(line, 2048, f))
    {
        std::wstring s = Trim(line);
        if (s.rfind(L"video", 0) == 0 && s.find(L'=') != std::wstring::npos)
        {
            std::wstring v = Trim(s.substr(s.find(L'=') + 1));
            MONITORINFOEXW mi = {}; mi.cbSize = sizeof(mi);
            GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
            if (!v.empty()) SetVideoForScreen(mi.szDevice, v);
        }
    }
    fclose(f);
    SaveConfig();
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

int WINAPI wWinMain(_In_ HINSTANCE hInst, _In_opt_ HINSTANCE, _In_ LPWSTR cmdLine, _In_ int)
{
    if (cmdLine && wcsstr(cmdLine, L"--exit")) return CloseWindowOfClass(MAIN_CLASS);
    if (cmdLine && wcsstr(cmdLine, L"--cleanup"))
    {
        CloseWindowOfClass(MAIN_CLASS);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME);
        return 0;
    }

    // Video passed on the command line ("Open with" / drag onto the exe).
    std::wstring argVideo;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i)
    {
        const wchar_t* c = nullptr;
        if (!_wcsicmp(argv[i], L"--video") && i + 1 < argc) c = argv[++i];
        else if (argv[i][0] != L'-') c = argv[i];
        wchar_t full[MAX_PATH];
        if (c && GetFullPathNameW(c, MAX_PATH, full, nullptr) && FileExists(full)) argVideo = full;
    }
    if (argv) LocalFree(argv);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, APP_MUTEX);
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        HWND running = FindWindowW(MAIN_CLASS, nullptr);
        if (running) PostMessageW(running, WM_SF_SHOW, 0, 0);
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    bool startMinimized = cmdLine && wcsstr(cmdLine, L"--minimized");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdiplus, &gsi, nullptr);
    BeNiceToGames();
    InitializeCriticalSection(&g_lock);
    g_hInst = hInst;

    GetModuleFileNameW(nullptr, g_exePath, MAX_PATH);
    wchar_t local[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
    _snwprintf_s(g_dataDir, MAX_PATH, _TRUNCATE, L"%s\\Stillframe", local);
    CreateDirectoryW(g_dataDir, nullptr);
    _snwprintf_s(g_iniPath, MAX_PATH, _TRUNCATE, L"%s\\Stillframe.ini", g_dataDir);
    LoadConfig();
    MigrateFromLull(local);

    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_iconBig = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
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

    WNDCLASSEXW uc = { sizeof(uc) };
    uc.lpfnWndProc = UiWndProc;
    uc.hInstance = hInst;
    uc.hIcon = g_iconBig;
    uc.hIconSm = g_iconSmall;
    uc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    uc.lpszClassName = UI_CLASS;
    RegisterClassExW(&uc);

    g_hwnd = CreateWindowExW(0, MAIN_CLASS, APP_NAME, 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    g_ui = CreateWindowExW(0, UI_CLASS, APP_NAME, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 780, 690, nullptr, nullptr, hInst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_ui, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    COLORREF caption = RGB(16, 17, 24);
    DwmSetWindowAttribute(g_ui, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));

    AddTrayIcon();
    g_hookFg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
        WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_hookMin = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
        WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    g_displayNotify = RegisterPowerSettingNotification(g_hwnd, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);

    RebuildScreens();
    if (!argVideo.empty())
    {
        for (auto& s : g_screens) if (s->primary) ApplyVideo(*s, argVideo);
        g_cfg.userPaused = false;
        SaveConfig();
    }
    for (size_t i = 0; i < g_screens.size(); ++i) if (g_screens[i]->primary) g_selected = static_cast<int>(i);
    Evaluate();

    bool anyVideo = std::any_of(g_cfg.videos.begin(), g_cfg.videos.end(), [](const ScreenVideo& v) { return !v.video.empty(); });
    if (!startMinimized || !anyVideo) ShowUi();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopRenderThread();
    ReleaseD3D();
    if (g_iconBig) DestroyIcon(g_iconBig);
    if (g_iconSmall) DestroyIcon(g_iconSmall);
    Gdiplus::GdiplusShutdown(g_gdiplus);
    MFShutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
