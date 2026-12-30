// Reads the game window's picture and writes PNG files, both with what Windows brings along.
#pragma once
#include "hires.h"
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#ifdef __MINGW32__
// This header is missing there. Both come from the Windows SDK's version of it.
namespace Windows::Graphics::DirectX::Direct3D11 {
struct IDirect3DDxgiInterfaceAccess:IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid,void** p)=0;
};
}
__CRT_UUID_DECL(::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess,0xA9B3D012,0x3DF2,0x4EE3,0xB8,0xD1,0x86,0x95,0xF4,0x57,0xD3,0xC1)
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice* device,IInspectable** out);
#else
#include <windows.graphics.directx.direct3d11.interop.h>
#endif
#include <string>
#pragma comment(lib,"windowsapp.lib")
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"dwmapi.lib")
#pragma comment(lib,"gdiplus.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"user32.lib")

namespace shot {
namespace capture=winrt::Windows::Graphics::Capture;
namespace d3d=winrt::Windows::Graphics::DirectX::Direct3D11;
using winrt::check_hresult;
using winrt::com_ptr;

// This process's largest visible window. Overlays (VISE's menu, for one) lie over the game at the
// same size and would come first: they let clicks through or stay off the taskbar. One of those
// only counts when there is nothing else.
inline HWND gameWindow() {
    struct Best {HWND window=nullptr;LONGLONG area=0;bool overlay=true;} best;
    EnumWindows([](HWND w,LPARAM p)->BOOL {
        DWORD pid=0;GetWindowThreadProcessId(w,&pid);
        RECT r{};
        if(pid!=GetCurrentProcessId()||!IsWindowVisible(w)||IsIconic(w)||!GetClientRect(w,&r)) return TRUE;
        const bool overlay=GetWindowLongPtrW(w,GWL_EXSTYLE)&(WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE);
        auto& b=*reinterpret_cast<Best*>(p);
        const LONGLONG area=LONGLONG(r.right)*r.bottom;
        if(area>0 && (overlay==b.overlay?area>b.area:b.overlay)) b={w,area,overlay};
        return TRUE;
    },reinterpret_cast<LPARAM>(&best));
    return best.window;
}

// Windows unloads its capture libraries when the last COM user leaves, while their own threads
// may still be finishing: a crash a moment after the photo. So neither ever leaves.
inline void keepLoaded() {
    static const bool once=[] {
        CO_MTA_USAGE_COOKIE cookie;
        check_hresult(CoIncrementMTAUsage(&cookie));
        for(auto name:{L"GraphicsCapture.dll",L"d3d11.dll",L"dxgi.dll"})
            if(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)) {
                HMODULE pinned;GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,name,&pinned);
            }
        return true;
    }();
    (void)once;
}

// Throws winrt::hresult_error when Windows refuses.
class Window {
    HWND window;
    com_ptr<ID3D11Device> gpu;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> staging;
    D3D11_TEXTURE2D_DESC stagingSize{};
    capture::Direct3D11CaptureFramePool pool{nullptr};
    capture::GraphicsCaptureSession session{nullptr};
public:
    explicit Window(HWND w):window(w) {
        const auto factory=winrt::get_activation_factory<capture::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
        capture::GraphicsCaptureItem item{nullptr};
        check_hresult(factory->CreateForWindow(window,winrt::guid_of<capture::GraphicsCaptureItem>(),winrt::put_abi(item)));
        check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,gpu.put(),nullptr,context.put()));
        com_ptr<IInspectable> wrapped;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(gpu.as<IDXGIDevice>().get(),wrapped.put()));
        pool=capture::Direct3D11CaptureFramePool::CreateFreeThreaded(wrapped.as<d3d::IDirect3DDevice>(),
            winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
        session=pool.CreateCaptureSession(item);
        try {session.IsCursorCaptureEnabled(false);} catch(const winrt::hresult_error&) {}   // older Windows
        try {session.IsBorderRequired(false);} catch(const winrt::hresult_error&) {}
        session.StartCapture();
    }
    ~Window() {
        try {if(session) session.Close();if(pool) pool.Close();} catch(...) {}
    }
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;

    // The next picture shown after this call, without the window's frame.
    bool read(hires::Image& out,ULONGLONG timeout=1500) {
        while(pool.TryGetNextFrame()) {}                              // shown before
        for(const auto from=GetTickCount64();GetTickCount64()-from<timeout;Sleep(4)) {
            const auto frame=pool.TryGetNextFrame();
            if(!frame) continue;
            const auto access=frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            com_ptr<ID3D11Texture2D> source;
            check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D),source.put_void()));
            D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);
            RECT client{},bounds{};POINT origin{};
            if(!GetClientRect(window,&client)||!ClientToScreen(window,&origin)||client.right<=0||client.bottom<=0) return false;
            const auto size=frame.ContentSize();
            int x=0,y=0,w=size.Width,h=size.Height;
            if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&bounds,sizeof bounds)) &&
               bounds.right-bounds.left==w && bounds.bottom-bounds.top==h) {
                x=origin.x-bounds.left;y=origin.y-bounds.top;w=client.right;h=client.bottom;
            }
            if(x<0||y<0||w<=0||h<=0||UINT(x+w)>desc.Width||UINT(y+h)>desc.Height) return false;
            if(!staging||stagingSize.Width!=UINT(w)||stagingSize.Height!=UINT(h)) {
                desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=1;
                desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                staging=nullptr;check_hresult(gpu->CreateTexture2D(&desc,nullptr,staging.put()));
                stagingSize=desc;
            }
            const D3D11_BOX region{UINT(x),UINT(y),0,UINT(x+w),UINT(y+h),1};
            context->CopySubresourceRegion(staging.get(),0,0,0,0,source.get(),0,&region);
            D3D11_MAPPED_SUBRESOURCE map{};
            check_hresult(context->Map(staging.get(),0,D3D11_MAP_READ,0,&map));
            out.size(w,h);
            for(int row=0;row<h;row++) memcpy(out.at(0,row),static_cast<const uint8_t*>(map.pData)+size_t(row)*map.RowPitch,size_t(w)*4);
            context->Unmap(staging.get(),0);
            return true;
        }
        return false;
    }
};

// A PNG in memory, as red, green, blue, alpha.
inline bool readPng(const unsigned char* data,size_t size,std::vector<uint8_t>& out,int& w,int& h) {
    Gdiplus::GdiplusStartupInput input;ULONG_PTR token=0;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return false;
    bool done=false;
    IStream* stream=nullptr;
    if(const HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,size)) {
        if(void* to=GlobalLock(memory)) {memcpy(to,data,size);GlobalUnlock(memory);}
        if(FAILED(CreateStreamOnHGlobal(memory,TRUE,&stream))) {GlobalFree(memory);stream=nullptr;}
    }
    if(stream) {
        {
            Gdiplus::Bitmap picture(stream);Gdiplus::BitmapData bits;
            w=int(picture.GetWidth());h=int(picture.GetHeight());
            Gdiplus::Rect all(0,0,w,h);
            if(w>0&&h>0&&picture.LockBits(&all,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&bits)==Gdiplus::Ok) {
                out.resize(size_t(w)*h*4);
                for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
                    const auto from=static_cast<const uint8_t*>(bits.Scan0)+ptrdiff_t(y)*bits.Stride+x*4;auto to=&out[(size_t(y)*w+x)*4];
                    to[0]=from[2];to[1]=from[1];to[2]=from[0];to[3]=from[3];
                }
                picture.UnlockBits(&bits);done=true;
            }
        }
        stream->Release();
    }
    Gdiplus::GdiplusShutdown(token);
    return done;
}

inline bool writePng(const std::wstring& path,hires::Image& image) {
    Gdiplus::GdiplusStartupInput input;ULONG_PTR token=0;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return false;
    bool saved=false;
    {
        Gdiplus::Bitmap bitmap(image.w,image.h,image.w*4,PixelFormat32bppRGB,image.data.data());
        const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
        saved=bitmap.Save(path.c_str(),&png,nullptr)==Gdiplus::Ok;
    }
    Gdiplus::GdiplusShutdown(token);
    return saved;
}
// Pictures\Photo Mode Recontinued\Photo 2026-12-23 14-05-09 4x.png, or empty.
inline std::wstring newFile(int scale) {
    PWSTR pictures=nullptr;std::wstring folder;
    wchar_t given[1024];
    if(const auto n=GetEnvironmentVariableW(L"PHOTO_MODE_EXTENDED_FOLDER",given,1024);n&&n<1024) folder=given;
    else {
        if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures,0,nullptr,&pictures))) folder=std::wstring(pictures)+L"\\Photo Mode Recontinued";
        CoTaskMemFree(pictures);
    }
    if(folder.empty()||(!CreateDirectoryW(folder.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)) return {};
    SYSTEMTIME t;GetLocalTime(&t);
    wchar_t name[96];swprintf_s(name,L"\\Photo %04d-%02d-%02d %02d-%02d-%02d %dx.png",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,scale);
    return folder+name;
}
}
