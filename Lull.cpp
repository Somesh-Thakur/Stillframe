// Lull - a live video wallpaper for Windows 11 that gets out of the way when you play.
//
// Design goals
//   * Near-zero cost: the video is decoded by the GPU's hardware decoder (Media Foundation),
//     the process runs at below-normal priority in Windows "Efficiency mode", and nothing
//     polls while a game is running.
//   * Gamer-first: a fullscreen app (exclusive or borderless) fully UNLOADS the video,
//     freeing decoder memory and VRAM. A maximized window, battery power, a locked PC or a
//     sleeping display PAUSE it.
//   * Safe: Lull only adds a window behind the desktop icons. It never injects into Explorer.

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
#include <algorithm>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <string>
#include <stdio.h>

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

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------
#define WM_TRAYICON     (WM_APP + 1)
#define WM_LULL_EVAL    (WM_APP + 2)   // re-check whether the wallpaper should play
#define WM_LULL_FORMAT  (WM_APP + 3)   // video size known / changed
#define WM_LULL_ERROR   (WM_APP + 4)   // Media Foundation error (wParam = HRESULT)

#define TIMER_RECHECK   1
#define RECHECK_MS      1500           // only runs while the wallpaper is visible

static const wchar_t* MAIN_CLASS  = L"LullMainWnd_v1";
static const wchar_t* VIDEO_CLASS = L"LullVideoWnd_v1";
static const wchar_t* APP_MUTEX   = L"Local\\LullMutex_v1";
static const wchar_t* RUN_KEY     = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";

enum MenuId
{
    IDM_CHOOSE = 100,
    IDM_PAUSE,
    IDM_SOUND,
    IDM_PAUSE_BATTERY,
    IDM_AUTOSTART,
    IDM_OPEN_FOLDER,
    IDM_EXIT,
};

// What the wallpaper is doing right now.
enum class PlayState
{
    Unloaded,   // no decoder, no VRAM (fullscreen game, or nothing chosen yet)
    Paused,     // decoder kept, last frame shown, no decoding work
    Playing,
};

// ---------------------------------------------------------------------------
// Config (%LOCALAPPDATA%\Lull\Lull.ini)
// ---------------------------------------------------------------------------
struct Config
{
    std::wstring video;
    bool sound          = false;
    bool pauseOnBattery = true;
    bool userPaused     = false;
    int  maxFps         = 30;    // a wallpaper never needs more; halves GPU work for 60 fps videos
};

static Config   g_cfg;
static wchar_t  g_dataDir[MAX_PATH];
static wchar_t  g_iniPath[MAX_PATH];
static wchar_t  g_exePath[MAX_PATH];

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------
static HINSTANCE g_hInst      = nullptr;
static HWND      g_hwnd       = nullptr;   // hidden main window (tray, messages)
static HWND      g_videoWnd   = nullptr;   // child of the desktop, below the icons
static HICON     g_icon       = nullptr;
static UINT      g_wmTaskbarCreated = 0;
static HWINEVENTHOOK g_hookFg  = nullptr;
static HWINEVENTHOOK g_hookMin = nullptr;
static HPOWERNOTIFY  g_displayNotify = nullptr;

static bool g_locked     = false;
static bool g_displayOff = false;

static PlayState g_state = PlayState::Unloaded;
static double    g_resumeAt = 0.0;    // seconds; restored after an unload
static UINT      g_videoW = 0, g_videoH = 0;
static bool      g_errorShown = false;

static ID3D11Device*          g_d3d    = nullptr;
static IMFDXGIDeviceManager*  g_dxgiMgr = nullptr;
static UINT                   g_dxgiToken = 0;
static IMFMediaEngine*        g_engine = nullptr;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
template <typename T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

static std::wstring Trim(const std::wstring& s)
{
    size_t b = s.find_first_not_of(L" \t\r\n");
    size_t e = s.find_last_not_of(L" \t\r\n");
    return (b == std::wstring::npos) ? L"" : s.substr(b, e - b + 1);
}

static bool ParseBool(const std::wstring& v)
{
    return v == L"true" || v == L"1" || v == L"yes" || v == L"on";
}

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
        if      (k == L"video")            g_cfg.video = v;
        else if (k == L"sound")            g_cfg.sound = ParseBool(v);
        else if (k == L"pause_on_battery") g_cfg.pauseOnBattery = ParseBool(v);
        else if (k == L"paused")           g_cfg.userPaused = ParseBool(v);
        else if (k == L"max_fps")          g_cfg.maxFps = std::min(60, std::max(5, _wtoi(v.c_str())));
    }
    fclose(f);
}

static void SaveConfig()
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_iniPath, L"w, ccs=UTF-8") != 0 || !f) return;
    fwprintf(f,
        L"# Lull settings (right-click the tray icon to change them)\n"
        L"video = %s\n"
        L"sound = %s\n"
        L"pause_on_battery = %s\n"
        L"paused = %s\n"
        L"# Highest frame rate Lull will draw (5-60)\n"
        L"max_fps = %d\n",
        g_cfg.video.c_str(),
        g_cfg.sound ? L"true" : L"false",
        g_cfg.pauseOnBattery ? L"true" : L"false",
        g_cfg.userPaused ? L"true" : L"false",
        g_cfg.maxFps);
    fclose(f);
}

static bool IsAutoStartEnabled()
{
    wchar_t buf[MAX_PATH + 32] = {};
    DWORD sz = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, L"Lull", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS;
}

static void SetAutoStart(bool enable)
{
    if (enable)
    {
        wchar_t cmd[MAX_PATH + 32];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE, L"\"%s\" --minimized", g_exePath);
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Lull", REG_SZ, cmd,
            static_cast<DWORD>((wcslen(cmd) + 1) * sizeof(wchar_t)));
    }
    else
    {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Lull");
    }
}

// ---------------------------------------------------------------------------
// Tray icon (drawn at runtime: a soft crescent moon)
// ---------------------------------------------------------------------------
static HICON CreateLullIcon(int size)
{
    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!color) return nullptr;

    // Moon = big disc minus an offset disc, with 4x4 supersampling for smooth edges.
    uint32_t* px = static_cast<uint32_t*>(bits);
    const float r1 = size * 0.42f, cx1 = size * 0.5f, cy1 = size * 0.5f;
    const float r2 = size * 0.36f, cx2 = size * 0.68f, cy2 = size * 0.34f;
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx)
                {
                    float fx = x + (sx + 0.5f) / 4.0f, fy = y + (sy + 0.5f) / 4.0f;
                    bool in1 = (fx - cx1) * (fx - cx1) + (fy - cy1) * (fy - cy1) <= r1 * r1;
                    bool in2 = (fx - cx2) * (fx - cx2) + (fy - cy2) * (fy - cy2) <= r2 * r2;
                    if (in1 && !in2) ++hits;
                }
            uint32_t a = hits * 255 / 16;
            // Lavender (#B9A8FF), premultiplied
            uint32_t r = 0xB9 * a / 255, g = 0xA8 * a / 255, b = 0xFF * a / 255;
            px[y * size + x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }

    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmColor = color;
    ii.hbmMask = mask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}

static void AddTrayIcon()
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = g_icon;
    wcscpy_s(nid.szTip, L"Lull - live wallpaper");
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
// Desktop host: put our window behind the desktop icons
// ---------------------------------------------------------------------------
// Windows 11 24H2+: Progman { SHELLDLL_DefView (icons), WorkerW (static wallpaper) }.
//   -> our window becomes a child of Progman, placed just below the icons.
// Older builds: the icons live in a top-level WorkerW; the wallpaper WorkerW is the next
//   top-level window after it -> our window becomes a child of that WorkerW.
static HWND FindDesktopHost(HWND* insertAfter)
{
    *insertAfter = HWND_BOTTOM;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return nullptr;

    // Ask Explorer to create the wallpaper WorkerW (harmless if it already exists).
    DWORD_PTR res = 0;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);

    HWND defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    HWND innerWorker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
    if (defView && innerWorker)
    {
        *insertAfter = defView;   // directly below the icons, above the static wallpaper
        return progman;
    }

    // Legacy layout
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

// The monitor the wallpaper plays on (v1: the primary monitor).
static RECT PrimaryMonitorRect()
{
    POINT origin = { 0, 0 };
    HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    return mi.rcMonitor;
}

static HMONITOR WallpaperMonitor()
{
    POINT origin = { 0, 0 };
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

static void ApplyVideoCrop();

static bool AttachVideoWindow()
{
    HWND insertAfter = HWND_BOTTOM;
    HWND host = FindDesktopHost(&insertAfter);
    if (!host) return false;

    if (!g_videoWnd)
    {
        g_videoWnd = CreateWindowExW(WS_EX_NOACTIVATE, VIDEO_CLASS, L"Lull wallpaper",
            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g_hInst, nullptr);
        if (!g_videoWnd) return false;
    }

    SetParent(g_videoWnd, host);
    LONG_PTR style = GetWindowLongPtrW(g_videoWnd, GWL_STYLE);
    style = (style & ~WS_POPUP) | WS_CHILD | WS_CLIPSIBLINGS;
    SetWindowLongPtrW(g_videoWnd, GWL_STYLE, style);

    // Monitor rect -> host client coordinates
    RECT rc = PrimaryMonitorRect();
    MapWindowPoints(nullptr, host, reinterpret_cast<POINT*>(&rc), 2);
    SetWindowPos(g_videoWnd, insertAfter, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
        SWP_NOACTIVATE | SWP_FRAMECHANGED | ((g_state == PlayState::Unloaded) ? 0 : SWP_SHOWWINDOW));
    ApplyVideoCrop();
    return true;
}

// Make Explorer repaint its own wallpaper where our window was.
static void RepaintDesktop()
{
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (progman)
        RedrawWindow(progman, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// ---------------------------------------------------------------------------
// Media Foundation player (hardware decode, renders straight into g_videoWnd)
// ---------------------------------------------------------------------------
class EngineNotify : public IMFMediaEngineNotify
{
public:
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
    // Called on a Media Foundation worker thread: hand everything to the UI thread.
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD param2) override
    {
        switch (event)
        {
        case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:
        case MF_MEDIA_ENGINE_EVENT_FORMATCHANGE:
            PostMessageW(g_hwnd, WM_LULL_FORMAT, 0, 0);
            break;
        case MF_MEDIA_ENGINE_EVENT_ERROR:
            PostMessageW(g_hwnd, WM_LULL_ERROR, static_cast<WPARAM>(param2), 0);
            break;
        }
        return S_OK;
    }
private:
    LONG m_ref = 1;
};

static bool EnsureD3D()
{
    if (g_dxgiMgr) return true;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                         D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &g_d3d, nullptr, nullptr);
    if (FAILED(hr)) return false;

    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(g_d3d->QueryInterface(IID_PPV_ARGS(&mt))))
    {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }
    if (FAILED(MFCreateDXGIDeviceManager(&g_dxgiToken, &g_dxgiMgr))) return false;
    return SUCCEEDED(g_dxgiMgr->ResetDevice(g_d3d, g_dxgiToken));
}

static void ReleaseD3D()
{
    SafeRelease(g_dxgiMgr);
    SafeRelease(g_d3d);
}

// The engine runs in "frame server" mode: it decodes on the GPU, and a small render thread
// copies each new frame GPU-to-GPU into our swap chain. The thread sleeps between frames
// (capped at max_fps) and blocks completely while the wallpaper is paused.
static CRITICAL_SECTION g_renderLock;              // guards engine + swap chain
static IDXGISwapChain1* g_swap = nullptr;
static HANDLE g_renderThread = nullptr;
static HANDLE g_renderWake = nullptr;              // manual-reset: set while Playing
static HANDLE g_renderStop = nullptr;
static volatile LONG g_needResize = 0;

static bool CreateSwapChain()
{
    if (g_swap) return true;
    RECT rc;
    GetClientRect(g_videoWnd, &rc);
    IDXGIDevice* dxgiDev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;
    HRESULT hr = g_d3d->QueryInterface(IID_PPV_ARGS(&dxgiDev));
    if (SUCCEEDED(hr)) hr = dxgiDev->GetAdapter(&adapter);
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
        sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        hr = factory->CreateSwapChainForHwnd(g_d3d, g_videoWnd, &sd, nullptr, nullptr, &g_swap);
    }
    SafeRelease(factory);
    SafeRelease(adapter);
    SafeRelease(dxgiDev);
    return SUCCEEDED(hr);
}

// "Cover" like a wallpaper: crop the video to the screen's shape instead of letterboxing.
static MFVideoNormalizedRect CoverCrop(UINT dstW, UINT dstH)
{
    MFVideoNormalizedRect src = { 0.f, 0.f, 1.f, 1.f };
    if (!g_videoW || !g_videoH || !dstW || !dstH) return src;
    float videoAspect = static_cast<float>(g_videoW) / g_videoH;
    float dstAspect = static_cast<float>(dstW) / dstH;
    if (videoAspect > dstAspect)
    {
        float visible = dstAspect / videoAspect;
        src.left = (1.f - visible) / 2.f;
        src.right = src.left + visible;
    }
    else if (videoAspect < dstAspect)
    {
        float visible = videoAspect / dstAspect;
        src.top = (1.f - visible) / 2.f;
        src.bottom = src.top + visible;
    }
    return src;
}

// Render thread: one GPU copy + Present per new video frame, nothing else.
static DWORD WINAPI RenderThreadProc(LPVOID)
{
    HANDLE waits[2] = { g_renderStop, g_renderWake };
    for (;;)
    {
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0) break;

        EnterCriticalSection(&g_renderLock);
        if (g_engine && g_swap)
        {
            if (InterlockedExchange(&g_needResize, 0))
            {
                RECT rc;
                GetClientRect(g_videoWnd, &rc);
                g_swap->ResizeBuffers(0, std::max<LONG>(rc.right, 1), std::max<LONG>(rc.bottom, 1), DXGI_FORMAT_UNKNOWN, 0);
            }
            LONGLONG pts = 0;
            if (g_engine->OnVideoStreamTick(&pts) == S_OK)
            {
                ID3D11Texture2D* back = nullptr;
                if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))))
                {
                    D3D11_TEXTURE2D_DESC td;
                    back->GetDesc(&td);
                    MFVideoNormalizedRect src = CoverCrop(td.Width, td.Height);
                    RECT dst = { 0, 0, static_cast<LONG>(td.Width), static_cast<LONG>(td.Height) };
                    MFARGB black = { 0, 0, 0, 255 };
                    if (SUCCEEDED(g_engine->TransferVideoFrame(back, &src, &dst, &black)))
                        g_swap->Present(0, 0);
                    back->Release();
                }
            }
        }
        LeaveCriticalSection(&g_renderLock);

        // Sleep until the next frame is due (or until told to stop).
        if (WaitForSingleObject(g_renderStop, 1000 / std::max(1, g_cfg.maxFps)) == WAIT_OBJECT_0) break;
    }
    return 0;
}

static void StartRenderThread()
{
    if (g_renderThread) return;
    InitializeCriticalSection(&g_renderLock);
    g_renderWake = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_renderStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_renderThread = CreateThread(nullptr, 0, RenderThreadProc, nullptr, 0, nullptr);
    // The render thread only copies frames; let it run at low priority so games never wait.
    SetThreadPriority(g_renderThread, THREAD_PRIORITY_BELOW_NORMAL);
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
    DeleteCriticalSection(&g_renderLock);
}

static bool CreateEngine()
{
    if (g_engine) return true;
    if (g_cfg.video.empty() || GetFileAttributesW(g_cfg.video.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    if (!EnsureD3D()) return false;

    IMFMediaEngineClassFactory* factory = nullptr;
    IMFAttributes* attrs = nullptr;
    IMFMediaEngine* engine = nullptr;
    EngineNotify* notify = new EngineNotify();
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

    engine->SetMuted(!g_cfg.sound);
    engine->SetLoop(TRUE);
    engine->SetAutoPlay(FALSE);
    BSTR url = SysAllocString(g_cfg.video.c_str());
    hr = engine->SetSource(url);
    SysFreeString(url);
    if (FAILED(hr)) { engine->Shutdown(); engine->Release(); return false; }
    if (g_resumeAt > 0.0) engine->SetCurrentTime(g_resumeAt);

    StartRenderThread();
    EnterCriticalSection(&g_renderLock);
    g_engine = engine;
    bool ok = CreateSwapChain();
    LeaveCriticalSection(&g_renderLock);
    return ok;
}

static void DestroyEngine()
{
    if (!g_engine) return;
    ResetEvent(g_renderWake);
    EnterCriticalSection(&g_renderLock);
    g_resumeAt = g_engine->GetCurrentTime();
    g_engine->Shutdown();
    SafeRelease(g_engine);
    SafeRelease(g_swap);          // frees the frame buffers (VRAM)
    LeaveCriticalSection(&g_renderLock);
    g_videoW = g_videoH = 0;
}

static void ApplyVideoCrop()
{
    // Cropping happens per frame in the render thread; just resize the buffers.
    InterlockedExchange(&g_needResize, 1);
}

// ---------------------------------------------------------------------------
// When should the wallpaper play?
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
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

// A fullscreen game or video (exclusive or borderless) on the wallpaper's monitor.
static bool IsFullscreenAppRunning()
{
    QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&q)) &&
        (q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_PRESENTATION_MODE))
        return true;

    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_hwnd || IsShellWindow(fg) || IsIconic(fg)) return false;
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != WallpaperMonitor()) return false;

    RECT wr = {};
    if (!GetWindowRect(fg, &wr)) return false;
    RECT mon = PrimaryMonitorRect();
    return wr.left <= mon.left && wr.top <= mon.top && wr.right >= mon.right && wr.bottom >= mon.bottom;
}

// Any visible maximized window on the wallpaper's monitor hides the desktop completely.
static bool IsDesktopCovered()
{
    struct Ctx { HMONITOR mon; bool covered; } ctx = { WallpaperMonitor(), false };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        Ctx* c = reinterpret_cast<Ctx*>(lp);
        if (!IsWindowVisible(h) || IsIconic(h) || !IsZoomed(h) || IsCloaked(h) || IsShellWindow(h)) return TRUE;
        if (MonitorFromWindow(h, MONITOR_DEFAULTTONULL) != c->mon) return TRUE;
        c->covered = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.covered;
}

static bool IsOnBatteryOrSaver()
{
    SYSTEM_POWER_STATUS ps = {};
    if (!GetSystemPowerStatus(&ps)) return false;
    return ps.ACLineStatus == 0 || ps.SystemStatusFlag == 1;   // on battery, or battery saver on
}

static const wchar_t* StateName(PlayState s)
{
    return s == PlayState::Playing ? L"Playing" : s == PlayState::Paused ? L"Paused" : L"Unloaded";
}

static void Evaluate()
{
    PlayState want = PlayState::Playing;
    if (g_cfg.video.empty())                              want = PlayState::Unloaded;
    else if (IsFullscreenAppRunning())                    want = PlayState::Unloaded;  // game: free everything
    else if (g_cfg.userPaused || g_locked || g_displayOff) want = PlayState::Paused;
    else if (g_cfg.pauseOnBattery && IsOnBatteryOrSaver()) want = PlayState::Paused;
    else if (IsDesktopCovered())                          want = PlayState::Paused;

    if (want != PlayState::Unloaded && !g_engine)
    {
        if (!AttachVideoWindow() || !CreateEngine())
            want = PlayState::Unloaded;
    }

    if (want == PlayState::Unloaded)
    {
        if (g_engine) DestroyEngine();
        ReleaseD3D();   // give the GPU memory back to the game too
        if (g_videoWnd && IsWindowVisible(g_videoWnd))
        {
            ShowWindow(g_videoWnd, SW_HIDE);
            RepaintDesktop();
        }
        if (g_state != PlayState::Unloaded)
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }
    else
    {
        if (!IsWindowVisible(g_videoWnd)) ShowWindow(g_videoWnd, SW_SHOWNOACTIVATE);
        if (want == PlayState::Playing) { g_engine->Play();  SetEvent(g_renderWake); }
        else                            { g_engine->Pause(); ResetEvent(g_renderWake); }
    }
    g_state = want;

    // Re-check on a slow timer only while the wallpaper is on screen (to notice a window
    // being maximized or restored). In a game nothing runs: only a focus change wakes us.
    if (g_state == PlayState::Playing || (g_state == PlayState::Paused && !g_cfg.userPaused && !g_locked && !g_displayOff))
        SetTimer(g_hwnd, TIMER_RECHECK, RECHECK_MS, nullptr);
    else
        KillTimer(g_hwnd, TIMER_RECHECK);
}

// ---------------------------------------------------------------------------
// Events that can change the answer
// ---------------------------------------------------------------------------
static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    // Coalesce bursts (e.g. Alt+Tab) into a single evaluation.
    MSG m;
    if (!PeekMessageW(&m, g_hwnd, WM_LULL_EVAL, WM_LULL_EVAL, PM_NOREMOVE))
        PostMessageW(g_hwnd, WM_LULL_EVAL, 0, 0);
}

static void InstallHooks()
{
    g_hookFg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
        WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_hookMin = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
        WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    g_displayNotify = RegisterPowerSettingNotification(g_hwnd, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
}

static void RemoveHooks()
{
    if (g_hookFg) UnhookWinEvent(g_hookFg);
    if (g_hookMin) UnhookWinEvent(g_hookMin);
    WTSUnRegisterSessionNotification(g_hwnd);
    if (g_displayNotify) UnregisterPowerSettingNotification(g_displayNotify);
}

// ---------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------
static bool ChooseVideo()
{
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
        return false;
    COMDLG_FILTERSPEC types[] = {
        { L"Videos", L"*.mp4;*.m4v;*.mov;*.wmv;*.mkv;*.webm;*.avi" },
        { L"All files", L"*.*" },
    };
    dlg->SetFileTypes(ARRAYSIZE(types), types);
    dlg->SetTitle(L"Choose a video for your wallpaper");
    bool chosen = false;
    if (SUCCEEDED(dlg->Show(g_hwnd)))
    {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)))
        {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                g_cfg.video = path;
                CoTaskMemFree(path);
                chosen = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return chosen;
}

static void ShowMenu()
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_CHOOSE, L"Choose video...");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.userPaused ? MF_CHECKED : 0), IDM_PAUSE, L"Pause");
    AppendMenuW(m, MF_STRING | (g_cfg.sound ? MF_CHECKED : 0), IDM_SOUND, L"Sound");
    AppendMenuW(m, MF_STRING | (g_cfg.pauseOnBattery ? MF_CHECKED : 0), IDM_PAUSE_BATTERY, L"Pause on battery");
    AppendMenuW(m, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, (std::wstring(L"Status: ") + StateName(g_state)).c_str());
    AppendMenuW(m, MF_STRING, IDM_OPEN_FOLDER, L"Open settings folder");
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"Exit");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static void OnCommand(UINT id)
{
    switch (id)
    {
    case IDM_CHOOSE:
        if (ChooseVideo())
        {
            DestroyEngine();
            g_resumeAt = 0.0;
            g_errorShown = false;
            g_cfg.userPaused = false;
            SaveConfig();
            Evaluate();
        }
        break;
    case IDM_PAUSE:
        g_cfg.userPaused = !g_cfg.userPaused;
        SaveConfig();
        Evaluate();
        break;
    case IDM_SOUND:
        g_cfg.sound = !g_cfg.sound;
        if (g_engine) g_engine->SetMuted(!g_cfg.sound);
        SaveConfig();
        break;
    case IDM_PAUSE_BATTERY:
        g_cfg.pauseOnBattery = !g_cfg.pauseOnBattery;
        SaveConfig();
        Evaluate();
        break;
    case IDM_AUTOSTART:
        SetAutoStart(!IsAutoStartEnabled());
        break;
    case IDM_OPEN_FOLDER:
        ShellExecuteW(nullptr, L"open", g_dataDir, nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case IDM_EXIT:
        DestroyWindow(g_hwnd);
        break;
    }
}

// ---------------------------------------------------------------------------
// Window procedures
// ---------------------------------------------------------------------------
static LRESULT CALLBACK VideoWndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
        return 1;   // the video covers everything; avoids a white flash
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (!g_engine) FillRect(dc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        ApplyVideoCrop();
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

static LRESULT CALLBACK MainWndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == g_wmTaskbarCreated && g_wmTaskbarCreated)
    {
        // Explorer restarted: our window went with the old desktop. Rebuild everything.
        AddTrayIcon();
        DestroyEngine();
        if (g_videoWnd) { DestroyWindow(g_videoWnd); g_videoWnd = nullptr; }
        g_state = PlayState::Unloaded;
        Evaluate();
        return 0;
    }

    switch (msg)
    {
    case WM_TRAYICON:
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU || LOWORD(l) == WM_LBUTTONUP)
            ShowMenu();
        return 0;

    case WM_COMMAND:
        OnCommand(LOWORD(w));
        return 0;

    case WM_TIMER:
        if (w == TIMER_RECHECK) Evaluate();
        return 0;

    case WM_LULL_EVAL:
        Evaluate();
        return 0;

    case WM_LULL_FORMAT:
        if (g_engine)
        {
            DWORD vw = 0, vh = 0;
            if (SUCCEEDED(g_engine->GetNativeVideoSize(&vw, &vh)) && vw && vh)
            {
                g_videoW = vw;
                g_videoH = vh;
                ApplyVideoCrop();
            }
        }
        return 0;

    case WM_LULL_ERROR:
        if (!g_errorShown)
        {
            g_errorShown = true;
            wchar_t text[256];
            _snwprintf_s(text, _countof(text), _TRUNCATE,
                L"Windows couldn't play this video (error 0x%08X). Try an MP4 (H.264 or H.265) file.",
                static_cast<unsigned>(w));
            ShowBalloon(L"Lull can't play that video", text);
        }
        DestroyEngine();
        g_resumeAt = 0.0;
        g_cfg.userPaused = true;   // stop retrying until the user picks another file
        Evaluate();
        return 0;

    case WM_POWERBROADCAST:
        if (w == PBT_APMPOWERSTATUSCHANGE)
        {
            Evaluate();
        }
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
    case WM_DPICHANGED:
        if (g_videoWnd) AttachVideoWindow();
        Evaluate();
        return 0;

    case WM_SETTINGCHANGE:
        if (w == SPI_SETWORKAREA && g_videoWnd) AttachVideoWindow();
        return 0;

    case WM_CLOSE:
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        KillTimer(h, TIMER_RECHECK);
        RemoveHooks();
        DestroyEngine();
        if (g_videoWnd) { DestroyWindow(g_videoWnd); g_videoWnd = nullptr; }
        RepaintDesktop();
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

// ---------------------------------------------------------------------------
// Command-line helpers for the installer
// ---------------------------------------------------------------------------
static int CloseRunningLull()
{
    HWND running = FindWindowW(MAIN_CLASS, nullptr);
    if (!running) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(running, &pid);
    HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    PostMessageW(running, WM_CLOSE, 0, 0);
    if (proc) { WaitForSingleObject(proc, 5000); CloseHandle(proc); }
    return 0;
}

// Be a good neighbour to games: below-normal priority and Windows "Efficiency mode".
static void LowerOurPriority()
{
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE pt = {};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof(pt));
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmdLine, int)
{
    if (cmdLine && wcsstr(cmdLine, L"--exit")) return CloseRunningLull();
    if (cmdLine && wcsstr(cmdLine, L"--cleanup"))
    {
        CloseRunningLull();
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Lull");
        return 0;
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, APP_MUTEX);
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        // Already running: open its menu so the user can find it.
        HWND running = FindWindowW(MAIN_CLASS, nullptr);
        if (running) PostMessageW(running, WM_TRAYICON, 0, WM_LBUTTONUP);
        return 0;
    }
    bool startMinimized = cmdLine && wcsstr(cmdLine, L"--minimized");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    LowerOurPriority();
    g_hInst = hInst;

    GetModuleFileNameW(nullptr, g_exePath, MAX_PATH);
    wchar_t local[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
    _snwprintf_s(g_dataDir, MAX_PATH, _TRUNCATE, L"%s\\Lull", local);
    CreateDirectoryW(g_dataDir, nullptr);
    _snwprintf_s(g_iniPath, MAX_PATH, _TRUNCATE, L"%s\\Lull.ini", g_dataDir);
    LoadConfig();

    // "Lull.exe <video>" or "Lull.exe --video <video>" (also used by "Open with").
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i)
    {
        const wchar_t* candidate = nullptr;
        if (!_wcsicmp(argv[i], L"--video") && i + 1 < argc) candidate = argv[++i];
        else if (argv[i][0] != L'-') candidate = argv[i];
        if (candidate && GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES)
        {
            wchar_t full[MAX_PATH];
            if (GetFullPathNameW(candidate, MAX_PATH, full, nullptr))
            {
                g_cfg.video = full;
                g_cfg.userPaused = false;
                SaveConfig();
            }
        }
    }
    if (argv) LocalFree(argv);

    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_icon = CreateLullIcon(GetSystemMetrics(SM_CXSMICON) * 2);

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

    g_hwnd = CreateWindowExW(0, MAIN_CLASS, L"Lull", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    AddTrayIcon();
    InstallHooks();

    if (g_cfg.video.empty() && !startMinimized)
    {
        if (ChooseVideo())
            SaveConfig();
        else
            ShowBalloon(L"Lull is running", L"Click the moon icon in the tray to choose a video.");
    }
    Evaluate();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopRenderThread();
    ReleaseD3D();
    if (g_icon) DestroyIcon(g_icon);
    MFShutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
