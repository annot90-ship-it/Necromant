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
#include <atomic>
#include <thread>
#pragma comment(lib, "gdiplus.lib")
namespace {
constexpr wchar_t SPLASH_CLASS_NAME[] = L"NecromancerSplashWindow";
constexpr int SPLASH_WIDTH = 960;
constexpr int SPLASH_HEIGHT = 540;
constexpr UINT_PTR SPLASH_TIMER_ID = 1;
std::atomic<HWND> g_splash_hwnd{nullptr};
std::atomic<bool> g_splash_ready{false};
std::thread g_splash_thread;
Gdiplus::Image* g_splash_image = nullptr;
ULONG_PTR g_gdiplus_token = 0;
int g_progress_phase = 0;
LRESULT CALLBACK splash_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        SetTimer(hwnd, SPLASH_TIMER_ID, 33, nullptr);
        HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        if (icon) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        }
        return 0;
    }
    case WM_TIMER:
        g_progress_phase = (g_progress_phase + 3) % 100;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        Gdiplus::Graphics graphics(hdc);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        if (g_splash_image && g_splash_image->GetLastStatus() == Gdiplus::Ok) {
            const float iw = static_cast<float>(g_splash_image->GetWidth());
            const float ih = static_cast<float>(g_splash_image->GetHeight());
            const float scale = (iw > 0.0f && ih > 0.0f)
                ? std::min(static_cast<float>(rc.right) / iw, static_cast<float>(rc.bottom) / ih) : 1.0f;
            const int dw = static_cast<int>(iw * scale);
            const int dh = static_cast<int>(ih * scale);
            graphics.DrawImage(g_splash_image, Gdiplus::Rect((rc.right-dw)/2, (rc.bottom-dh)/2, dw, dh));
        } else {
            Gdiplus::SolidBrush bg(Gdiplus::Color(255, 10, 14, 24));
            graphics.FillRectangle(&bg, 0, 0, rc.right, rc.bottom);
        }
        const int track_w=420, track_h=8, track_x=(rc.right-track_w)/2, track_y=rc.bottom-40;
        Gdiplus::SolidBrush shade(Gdiplus::Color(185,5,9,17));
        graphics.FillRectangle(&shade,track_x-18,track_y-34,track_w+36,54);
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font font(&family,15.0f,Gdiplus::FontStyleBold,Gdiplus::UnitPixel);
        Gdiplus::SolidBrush text_brush(Gdiplus::Color(235,225,232,242));
        graphics.DrawString(L"Загрузка...",-1,&font,Gdiplus::PointF(static_cast<Gdiplus::REAL>(track_x),static_cast<Gdiplus::REAL>(track_y-25)),&text_brush);
        Gdiplus::SolidBrush track(Gdiplus::Color(170,42,51,65));
        graphics.FillRectangle(&track,track_x,track_y,track_w,track_h);
        const int segment_w=track_w/4;
        const int segment_x=track_x+(track_w-segment_w)*g_progress_phase/100;
        Gdiplus::SolidBrush fill(Gdiplus::Color(245,105,177,222));
        graphics.FillRectangle(&fill,segment_x,track_y,segment_w,track_h);
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY:
        KillTimer(hwnd,SPLASH_TIMER_ID);
        g_splash_hwnd.store(nullptr);
        PostQuitMessage(0);
        return 0;
    default: return DefWindowProcW(hwnd,msg,wp,lp);
    }
}
void splash_thread_main() {
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&g_gdiplus_token,&input,nullptr)==Gdiplus::Ok) {
        g_splash_image=new Gdiplus::Image(L"Заставка Окна.png");
        if (g_splash_image->GetLastStatus()!=Gdiplus::Ok) { delete g_splash_image; g_splash_image=nullptr; }
    }
    WNDCLASSEXW wc{};
    wc.cbSize=sizeof(wc); wc.hInstance=GetModuleHandleW(nullptr); wc.lpfnWndProc=splash_wnd_proc;
    wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512)); wc.lpszClassName=SPLASH_CLASS_NAME;
    RegisterClassExW(&wc);
    const int x=(GetSystemMetrics(SM_CXSCREEN)-SPLASH_WIDTH)/2;
    const int y=(GetSystemMetrics(SM_CYSCREEN)-SPLASH_HEIGHT)/2;
    HWND hwnd=CreateWindowExW(WS_EX_TOPMOST,SPLASH_CLASS_NAME,L"Necromant",WS_POPUP,x,y,SPLASH_WIDTH,SPLASH_HEIGHT,nullptr,nullptr,wc.hInstance,nullptr);
    g_splash_hwnd.store(hwnd);
    if(hwnd){ ShowWindow(hwnd,SW_SHOWNOACTIVATE); UpdateWindow(hwnd); }
    g_splash_ready.store(true);
    MSG msg{};
    while(hwnd && GetMessageW(&msg,nullptr,0,0)>0){ TranslateMessage(&msg); DispatchMessageW(&msg); }
    delete g_splash_image; g_splash_image=nullptr;
    if(g_gdiplus_token) Gdiplus::GdiplusShutdown(g_gdiplus_token);
    g_gdiplus_token=0;
    UnregisterClassW(SPLASH_CLASS_NAME,wc.hInstance);
}
}
namespace necro {
void start_windows_splash(){ g_splash_ready.store(false); g_splash_thread=std::thread(splash_thread_main); while(!g_splash_ready.load()) Sleep(5); }
void stop_windows_splash(){ HWND hwnd=g_splash_hwnd.load(); if(hwnd) PostMessageW(hwnd,WM_CLOSE,0,0); if(g_splash_thread.joinable()) g_splash_thread.join(); }
}
#else
namespace necro { void start_windows_splash(){} void stop_windows_splash(){} }
#endif
