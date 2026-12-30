// The progress card while the parts of a photo are taken. The overlay cannot show it then: it would
// be in the picture. This is a small window of its own, which a capture of the game's window leaves out.
#pragma once
#include "window_shot.h"
#include <atomic>
#include <cmath>
#include <string>
#include <thread>

namespace progress {
inline constexpr float cardWide=600,cardHigh=172;                    // for a screen 1440 high
struct Card {float unit=1,done=0;const wchar_t* cancel=L"B";};       // cancel: B, R, or O for Sony's circle
inline void paint(Gdiplus::Graphics& g,const Card& card) {
    using namespace Gdiplus;
    const float u=card.unit,w=cardWide*u,h=cardHigh*u,left=28*u;
    g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    g.Clear(Color(0,0,0,0));
    const Color solid(247,32,33,44),thin(140,32,33,44);
    SolidBrush flat(solid);g.SetSmoothingMode(SmoothingModeNone);
    const float half=std::floor(w/2);
    g.FillRectangle(&flat,0.f,0.f,half,h);
    LinearGradientBrush fade(PointF(half-1,0),PointF(w+1,0),solid,thin);g.FillRectangle(&fade,half,0.f,w-half,h);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    FontFamily family(L"Segoe UI");
    Font bold(&family,28*u,FontStyleBold,UnitPixel),plain(&family,23*u,FontStyleRegular,UnitPixel),tiny(&family,19*u,FontStyleBold,UnitPixel);
    SolidBrush white(Color(255,249,249,249)),dark(Color(255,32,33,44)),pink(Color(255,252,138,179));
    StringFormat right,middle;right.SetAlignment(StringAlignmentFar);middle.SetAlignment(StringAlignmentCenter);middle.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(L"RENDERING PHOTO",-1,&bold,PointF(left-5*u,18*u),&white);
    const auto percent=std::to_wstring(int(std::lround(card.done*100)))+L"%";
    g.DrawString(percent.c_str(),-1,&bold,PointF(w-left+5*u,18*u),&right,&white);
    const float by=72*u,bh=14*u,bw=w-2*left,knob=5*u;
    SolidBrush track(Color(70,249,249,249));g.FillRectangle(&track,left,by,bw,bh);
    g.FillRectangle(&pink,left,by,bw*card.done,bh);
    g.FillRectangle(&dark,left+(bw-knob)*card.done-2*u,by-5*u,knob+4*u,bh+10*u);
    g.FillRectangle(&pink,left+(bw-knob)*card.done,by-3*u,knob,bh+6*u);
    const float s=32*u,cy=110*u;
    if(card.cancel[0]==L'R') g.FillRectangle(&white,left,cy,s,s);else g.FillEllipse(&white,left,cy,s,s);
    if(card.cancel[0]==L'O') {Pen ring(Color(255,0,0,0),3*u);g.DrawEllipse(&ring,left+s*.27f,cy+s*.27f,s*.46f,s*.46f);}
    else g.DrawString(card.cancel,-1,&tiny,RectF(left-s*.5f,cy,s*2,s*1.04f),&middle,&dark);
    g.DrawString(L"Cancel",-1,&plain,PointF(left+s+8*u,cy-.5f*u),&white);
}
// Lives as long as this object. Failing to show it is no reason to lose the photo.
class Window {
    std::atomic<bool> stop{false};
    std::thread thread;
    static void run(HWND game,const std::atomic<float>& done,const wchar_t* cancel,const std::atomic<bool>& stop) {
        RECT client{};POINT origin{};
        if(!GetClientRect(game,&client)||!ClientToScreen(game,&origin)) return;
        Card card;card.unit=std::max(float(client.bottom)/1440,.5f);card.cancel=cancel;
        const int w=int(cardWide*card.unit),h=int(cardHigh*card.unit);
        WNDCLASSW kind{};kind.lpfnWndProc=DefWindowProcW;kind.hInstance=GetModuleHandleW(nullptr);kind.lpszClassName=L"PhotoModeProgress";
        RegisterClassW(&kind);                                        // there already the second time
        const HWND window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,kind.lpszClassName,L"",WS_POPUP,
            origin.x+(client.right-w)/2,origin.y+(client.bottom-h)/2,w,h,nullptr,nullptr,kind.hInstance,nullptr);
        if(!window) return;
        Gdiplus::GdiplusStartupInput input;ULONG_PTR token=0;
        BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB,0,0,0,0,0};
        void* bits=nullptr;const HDC dc=CreateCompatibleDC(nullptr);const HBITMAP bitmap=dc?CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
        if(bitmap && Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok) {
            const HGDIOBJ before=SelectObject(dc,bitmap);
            float drawn=-1;bool shown=false;
            while(!stop) {
                MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
                card.done+=(std::clamp(done.load(),0.f,1.f)-card.done)*.12f;
                if(std::fabs(card.done-drawn)>.0015f) {
                    drawn=card.done;
                    {Gdiplus::Bitmap surface(w,h,w*4,PixelFormat32bppPARGB,static_cast<BYTE*>(bits));Gdiplus::Graphics g(&surface);paint(g,card);g.Flush(Gdiplus::FlushIntentionSync);}
                    POINT zero{};SIZE size{w,h};BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
                    UpdateLayeredWindow(window,nullptr,nullptr,&size,dc,&zero,0,&blend,ULW_ALPHA);
                }
                DWORD owner=0;GetWindowThreadProcessId(GetForegroundWindow(),&owner);
                const bool front=owner==GetCurrentProcessId();         // not over another program
                if(front!=shown) {ShowWindow(window,front?SW_SHOWNOACTIVATE:SW_HIDE);shown=front;}
                Sleep(25);
            }
            SelectObject(dc,before);Gdiplus::GdiplusShutdown(token);
        }
        if(bitmap) DeleteObject(bitmap);
        if(dc) DeleteDC(dc);
        DestroyWindow(window);
    }
public:
    Window(HWND game,const std::atomic<float>& done,const wchar_t* cancel) {
        try {thread=std::thread([this,game,&done,cancel]{run(game,done,cancel,stop);});} catch(const std::exception&) {}
    }
    void close() {stop=true;if(thread.joinable()) thread.join();}
    ~Window() {close();}
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;
};
}
