#include "WindowsSplash.hpp"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <gdiplus.h>
#include <shlwapi.h>
#include <atomic>
#include <thread>
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shlwapi.lib")
namespace {
constexpr wchar_t SPLASH_CLASS_NAME[] = L"NecromancerSplashWindow";
constexpr UINT_PTR SPLASH_TIMER_ID = 1;
// Inner channel of the loading bar painted on the splash picture (1672x941 source).
constexpr float ART_W = 1672.0f, ART_H = 941.0f;
constexpr float BAR_X = 420.0f, BAR_Y = 884.0f, BAR_W = 828.0f, BAR_H = 21.0f;
std::atomic<HWND> g_splash_hwnd{nullptr};
std::atomic<bool> g_splash_ready{false};
std::atomic<int> g_progress_target{0}; // 0..1000
std::thread g_splash_thread;
Gdiplus::Image* g_splash_image = nullptr;
IStream* g_splash_stream = nullptr; // must live as long as the image
constexpr DWORD SPLASH_STYLE = WS_OVERLAPPEDWINDOW; // same frame as the game window

// The picture is built into the exe (resource 102), so no file name or folder can break it.
void load_splash_image() {
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC res = FindResourceW(module, MAKEINTRESOURCEW(102), MAKEINTRESOURCEW(10));
    if (!res) return;
    const HGLOBAL data = LoadResource(module, res);
    const void* bytes = data ? LockResource(data) : nullptr;
    if (!bytes) return;
    g_splash_stream = SHCreateMemStream(static_cast<const BYTE*>(bytes), SizeofResource(module, res));
    if (!g_splash_stream) return;
    g_splash_image = new Gdiplus::Image(g_splash_stream);
    if (g_splash_image->GetLastStatus() != Gdiplus::Ok) { delete g_splash_image; g_splash_image = nullptr; }
}
ULONG_PTR g_gdiplus_token = 0;
float g_progress_shown = 0.0f; // 0..1000
HDC g_back_dc = nullptr, g_art_dc = nullptr;
HBITMAP g_back_bmp = nullptr, g_art_bmp = nullptr;
HGDIOBJ g_back_old = nullptr, g_art_old = nullptr;
RECT g_picture{}; // where the picture sits on screen

// Scales the picture once; every later frame only redraws the bar.
void create_buffers(HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    HDC screen = GetDC(hwnd);
    g_art_dc = CreateCompatibleDC(screen);
    g_back_dc = CreateCompatibleDC(screen);
    g_art_bmp = CreateCompatibleBitmap(screen, rc.right, rc.bottom);
    g_back_bmp = CreateCompatibleBitmap(screen, rc.right, rc.bottom);
    g_art_old = SelectObject(g_art_dc, g_art_bmp);
    g_back_old = SelectObject(g_back_dc, g_back_bmp);
    ReleaseDC(hwnd, screen);

    // Whole picture, as large as the screen allows, without cropping.
    const float scale = std::min(rc.right / ART_W, rc.bottom / ART_H);
    int w = static_cast<int>(ART_W * scale + 0.5f);
    int h = static_cast<int>(ART_H * scale + 0.5f);
    // Do not leave 1-2 px borders on 16:9 screens.
    if (rc.right - w <= 2) w = rc.right;
    if (rc.bottom - h <= 2) h = rc.bottom;
    g_picture = { (rc.right - w) / 2, (rc.bottom - h) / 2, (rc.right - w) / 2 + w, (rc.bottom - h) / 2 + h };

    Gdiplus::Graphics graphics(g_art_dc);
    graphics.Clear(Gdiplus::Color(255, 8, 6, 18));
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    if (g_splash_image) {
        graphics.DrawImage(g_splash_image, Gdiplus::Rect(g_picture.left, g_picture.top, w, h));
    }
}

void destroy_buffers() {
    if (g_art_dc) { SelectObject(g_art_dc, g_art_old); DeleteDC(g_art_dc); g_art_dc = nullptr; }
    if (g_back_dc) { SelectObject(g_back_dc, g_back_old); DeleteDC(g_back_dc); g_back_dc = nullptr; }
    if (g_art_bmp) { DeleteObject(g_art_bmp); g_art_bmp = nullptr; }
    if (g_back_bmp) { DeleteObject(g_back_bmp); g_back_bmp = nullptr; }
}

void paint_frame(HDC hdc, const RECT& rc) {
    BitBlt(g_back_dc, 0, 0, rc.right, rc.bottom, g_art_dc, 0, 0, SRCCOPY);
    {
        Gdiplus::Graphics graphics(g_back_dc);
        const float sx = (g_picture.right - g_picture.left) / ART_W;
        const float sy = (g_picture.bottom - g_picture.top) / ART_H;
        const float x = g_picture.left + BAR_X * sx, y = g_picture.top + BAR_Y * sy;
        const float w = BAR_W * sx, h = BAR_H * sy;
        // Cover the static half-filled bar of the picture, then draw the real one.
        Gdiplus::SolidBrush empty(Gdiplus::Color(255, 10, 7, 20));
        graphics.FillRectangle(&empty, x, y, w, h);
        const float filled = w * g_progress_shown / 1000.0f;
        if (filled >= 1.0f) {
            Gdiplus::LinearGradientBrush fill(Gdiplus::RectF(x, y - 1.0f, w, h + 2.0f),
                Gdiplus::Color(255, 176, 92, 255), Gdiplus::Color(255, 78, 14, 160),
                Gdiplus::LinearGradientModeVertical);
            graphics.FillRectangle(&fill, x, y, filled, h);
            Gdiplus::SolidBrush shine(Gdiplus::Color(120, 230, 200, 255));
            graphics.FillRectangle(&shine, x, y + h * 0.18f, filled, h * 0.14f);
        }
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, g_back_dc, 0, 0, SRCCOPY);
}

LRESULT CALLBACK splash_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        SetTimer(hwnd, SPLASH_TIMER_ID, 16, nullptr);
        return 0;
    case WM_TIMER: {
        const float target = static_cast<float>(g_progress_target.load());
        if (g_progress_shown < target) {
            g_progress_shown = std::min(target, g_progress_shown + std::max(4.0f, (target - g_progress_shown) * 0.2f));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_SIZE:
        destroy_buffers(); // rebuilt at the new size on the next paint
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_SYSCOMMAND: {
        const WPARAM command = wp & 0xFFF0;
        if (command == SC_CLOSE) ExitProcess(0); // closing during loading quits the game
        if (command == SC_SIZE || command == SC_MOVE || command == SC_MAXIMIZE) return 0;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_ERASEBKGND:
        return 1; // no background clearing: this is what made the window blink
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        if (!g_back_dc) create_buffers(hwnd);
        paint_frame(hdc, rc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY:
        KillTimer(hwnd,SPLASH_TIMER_ID);
        destroy_buffers();
        g_splash_hwnd.store(nullptr);
        PostQuitMessage(0);
        return 0;
    default: return DefWindowProcW(hwnd,msg,wp,lp);
    }
}
void splash_thread_main() {
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&g_gdiplus_token,&input,nullptr)==Gdiplus::Ok) {
        load_splash_image();
    }
    WNDCLASSEXW wc{};
    wc.cbSize=sizeof(wc); wc.hInstance=GetModuleHandleW(nullptr); wc.lpfnWndProc=splash_wnd_proc;
    wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512)); wc.lpszClassName=SPLASH_CLASS_NAME;
    wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(101)); wc.hIconSm=wc.hIcon;
    RegisterClassExW(&wc);
    // 1280x720 client area, centred: the same place the game window opens.
    RECT frame{0,0,1280,720};
    AdjustWindowRect(&frame,SPLASH_STYLE,FALSE);
    const int width=frame.right-frame.left, height=frame.bottom-frame.top;
    const int x=std::max(0,(GetSystemMetrics(SM_CXSCREEN)-width)/2);
    const int y=std::max(0,(GetSystemMetrics(SM_CYSCREEN)-height)/2);
    HWND hwnd=CreateWindowExW(WS_EX_TOPMOST,SPLASH_CLASS_NAME,L"Некромант: Повелитель Плети",SPLASH_STYLE,
        x,y,width,height,nullptr,nullptr,wc.hInstance,nullptr);
    g_splash_hwnd.store(hwnd);
    if(hwnd){ ShowWindow(hwnd,SW_SHOW); SetForegroundWindow(hwnd); UpdateWindow(hwnd); }
    g_splash_ready.store(true);
    MSG msg{};
    while(hwnd && GetMessageW(&msg,nullptr,0,0)>0){ TranslateMessage(&msg); DispatchMessageW(&msg); }
    delete g_splash_image; g_splash_image=nullptr;
    if(g_splash_stream){ g_splash_stream->Release(); g_splash_stream=nullptr; }
    if(g_gdiplus_token) Gdiplus::GdiplusShutdown(g_gdiplus_token);
    g_gdiplus_token=0;
    UnregisterClassW(SPLASH_CLASS_NAME,wc.hInstance);
}
}
namespace necro {
void set_splash_progress(float value){ g_progress_target.store(static_cast<int>(std::max(0.0f,std::min(1.0f,value))*1000.0f)); }
void align_windows_splash(void* game_window){
    HWND hwnd=g_splash_hwnd.load(); RECT r{};
    if(hwnd && game_window && GetWindowRect(static_cast<HWND>(game_window),&r))
        SetWindowPos(hwnd,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE);
}
void start_windows_splash(){ g_splash_ready.store(false); g_progress_target.store(0); g_progress_shown=0.0f; g_splash_thread=std::thread(splash_thread_main); while(!g_splash_ready.load()) Sleep(5); }
void stop_windows_splash(){ HWND hwnd=g_splash_hwnd.load(); if(hwnd) PostMessageW(hwnd,WM_CLOSE,0,0); if(g_splash_thread.joinable()) g_splash_thread.join(); }
}
#else
namespace necro { void start_windows_splash(){} void stop_windows_splash(){} void set_splash_progress(float){} void align_windows_splash(void*){} }
#endif
