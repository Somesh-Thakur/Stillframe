// StillframeWeb.exe - hosts one web wallpaper (WebView2) inside a Stillframe screen window.
//
//   StillframeWeb.exe --parent <hwnd> --muted 0|1 --url <url>
//
// The player starts it only while a web wallpaper is on screen and ends the process to free
// everything (for example when a game goes fullscreen). While paused, the page is hidden and
// suspended, and its memory target is lowered.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl.h>
#include <string>
#include "WebView2.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "WebView2LoaderStatic.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

static HWND g_parent = nullptr, g_wnd = nullptr;
static std::wstring g_url;
static bool g_muted = true;
static UINT g_wmPause = 0, g_wmMute = 0;
static ComPtr<ICoreWebView2Controller> g_controller;
static ComPtr<ICoreWebView2> g_view;

static void FitToParent()
{
    RECT rc;
    if (!GetClientRect(g_parent, &rc)) return;
    RECT mine;
    GetClientRect(g_wnd, &mine);
    if (mine.right != rc.right || mine.bottom != rc.bottom)
        SetWindowPos(g_wnd, nullptr, 0, 0, rc.right, rc.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
    if (g_controller) g_controller->put_Bounds(rc);
}

static void SetMuted(bool muted)
{
    g_muted = muted;
    ComPtr<ICoreWebView2_8> v8;
    if (g_view && SUCCEEDED(g_view.As(&v8))) v8->put_IsMuted(muted);
}

static void SetPaused(bool paused)
{
    if (!g_controller || !g_view) return;
    ComPtr<ICoreWebView2_19> v19;
    if (SUCCEEDED(g_view.As(&v19)))
        v19->put_MemoryUsageTargetLevel(paused ? COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW : COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
    g_controller->put_IsVisible(paused ? FALSE : TRUE);
    ComPtr<ICoreWebView2_3> v3;
    if (paused && SUCCEEDED(g_view.As(&v3)))
        v3->TrySuspend(Callback<ICoreWebView2TrySuspendCompletedHandler>([](HRESULT, BOOL) { return S_OK; }).Get());
}

static void CreateWebView()
{
    wchar_t local[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local);
    std::wstring data = std::wstring(local) + L"\\Stillframe\\webview";

    HRESULT started = CreateCoreWebView2EnvironmentWithOptions(nullptr, data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(hr) || !env) { PostQuitMessage(1); return S_OK; }
                env->CreateCoreWebView2Controller(g_wnd,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [](HRESULT hr2, ICoreWebView2Controller* controller) -> HRESULT {
                            if (FAILED(hr2) || !controller) { PostQuitMessage(1); return S_OK; }
                            g_controller = controller;
                            g_controller->get_CoreWebView2(&g_view);

                            ComPtr<ICoreWebView2Controller2> c2;
                            if (SUCCEEDED(g_controller.As(&c2))) c2->put_DefaultBackgroundColor({ 255, 0, 0, 0 });

                            // A wallpaper is not a browser: no menus, dev tools, zoom or pop-ups.
                            ComPtr<ICoreWebView2Settings> st;
                            if (SUCCEEDED(g_view->get_Settings(&st)))
                            {
                                st->put_AreDefaultContextMenusEnabled(FALSE);
                                st->put_AreDevToolsEnabled(FALSE);
                                st->put_IsStatusBarEnabled(FALSE);
                                st->put_IsZoomControlEnabled(FALSE);
                                st->put_AreDefaultScriptDialogsEnabled(FALSE);
                            }
                            EventRegistrationToken tok;
                            g_view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) { a->put_Handled(TRUE); return S_OK; }).Get(), &tok);
                            // Nobody can see or answer a prompt on the desktop: refuse camera, microphone,
                            // location, notifications and the like outright.
                            g_view->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) {
                                    a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY); return S_OK; }).Get(), &tok);
                            // No downloads, and no links that open other apps (mailto:, ms-settings:, ...).
                            ComPtr<ICoreWebView2_4> v4;
                            if (SUCCEEDED(g_view.As(&v4)))
                                v4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) {
                                        a->put_Cancel(TRUE); a->put_Handled(TRUE); return S_OK; }).Get(), &tok);
                            ComPtr<ICoreWebView2_18> v18;
                            if (SUCCEEDED(g_view.As(&v18)))
                                v18->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* a) {
                                        a->put_Cancel(TRUE); return S_OK; }).Get(), &tok);

                            // A crashed page reloads; a crashed browser ends this host, and the player says so.
                            g_view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
                                [](ICoreWebView2* view, ICoreWebView2ProcessFailedEventArgs* a) {
                                    COREWEBVIEW2_PROCESS_FAILED_KIND kind = COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
                                    a->get_ProcessFailedKind(&kind);
                                    if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) PostQuitMessage(1);
                                    else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) view->Reload();
                                    return S_OK; }).Get(), &tok);

                            SetMuted(g_muted);
                            FitToParent();
                            g_view->Navigate(g_url.c_str());
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get());
    if (FAILED(started)) PostQuitMessage(1);   // no WebView2 Runtime: the callback never comes
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == g_wmPause && g_wmPause) { SetPaused(w != 0); return 0; }
    if (msg == g_wmMute && g_wmMute) { SetMuted(w != 0); return 0; }
    switch (msg)
    {
    case WM_SIZE:
        if (g_controller) { RECT rc; GetClientRect(h, &rc); g_controller->put_Bounds(rc); }
        return 0;
    case WM_TIMER:
        if (!IsWindow(g_parent)) { DestroyWindow(h); return 0; }   // the player went away
        FitToParent();
        return 0;
    case WM_DESTROY:
        g_controller.Reset();
        g_view.Reset();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

int WINAPI wWinMain(_In_ HINSTANCE hInst, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i + 1 < argc; ++i)
    {
        if (!_wcsicmp(argv[i], L"--parent")) g_parent = reinterpret_cast<HWND>(static_cast<UINT_PTR>(_wcstoui64(argv[++i], nullptr, 10)));
        else if (!_wcsicmp(argv[i], L"--url")) g_url = argv[++i];
        else if (!_wcsicmp(argv[i], L"--muted")) g_muted = _wtoi(argv[++i]) != 0;
    }
    if (argv) LocalFree(argv);
    if (!g_parent || !IsWindow(g_parent) || g_url.empty()) return 2;
    // Only web addresses and local files.
    if (g_url.rfind(L"https://", 0) != 0 && g_url.rfind(L"http://", 0) != 0 && g_url.rfind(L"file://", 0) != 0) return 2;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    g_wmPause = RegisterWindowMessageW(L"Stillframe.WebPause");
    g_wmMute = RegisterWindowMessageW(L"Stillframe.WebMute");

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = L"StillframeWebHost";
    RegisterClassExW(&wc);
    RECT rc;
    GetClientRect(g_parent, &rc);
    g_wnd = CreateWindowExW(WS_EX_NOACTIVATE, L"StillframeWebHost", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
        0, 0, rc.right, rc.bottom, g_parent, nullptr, hInst, nullptr);
    if (!g_wnd) return 3;
    ChangeWindowMessageFilterEx(g_wnd, g_wmPause, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_wnd, g_wmMute, MSGFLT_ALLOW, nullptr);
    SetTimer(g_wnd, 1, 2000, nullptr);
    CreateWebView();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
