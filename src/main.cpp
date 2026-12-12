#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <objbase.h>
#include <wrl.h>
#include <WebView2.h>
#include "studio.hpp"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
static HWND window;
static ComPtr<ICoreWebView2Controller> controller;
static ComPtr<ICoreWebView2> view;
static std::unique_ptr<Studio> studio;
static constexpr wchar_t url[] = L"https://glua.local/index.html";
static bool ready = false;

static void send(const wstring& op,const wstring& arg=L"",const wstring& data=L"") {
    if (view) view->PostWebMessageAsString((op+L"\n"+arg+L"\n"+data).c_str());
}

static void resize() {
    if (!controller) return;
    RECT rect{};
    GetClientRect(window,&rect);
    controller->put_Bounds(rect);
}

static void fail(HRESULT hr) {
    auto message = std::format(L"Не удалось открыть интерфейс. Проверь WebView2 Runtime и папку ui.\nHRESULT 0x{:08X}",DWORD(hr));
    MessageBoxW(window,message.c_str(),L"GLua Studio",MB_ICONERROR);
    DestroyWindow(window);
}

static void dispatch(wstring message) {
    size_t i = message.find('\n');
    if (i==wstring::npos) return;
    size_t j = message.find('\n',i+1);
    if (j==wstring::npos) return;
    auto op = message.substr(0,i);
    auto key = message.substr(i+1,j-i-1);
    auto body = message.substr(j+1);
    if (op==L"min") ShowWindow(window,SW_MINIMIZE);
    else if (op==L"max") ShowWindow(window,IsZoomed(window)?SW_RESTORE:SW_MAXIMIZE);
    else if (op==L"drag") { ReleaseCapture(); PostMessageW(window,WM_NCLBUTTONDOWN,HTCAPTION,GetMessagePos()); }
    else if (op==L"quit") DestroyWindow(window);
    else {
        if (op==L"init") ready=true;
        try { studio->command(op,key,body); }
        catch (const std::exception& e) {
            send(L"warn",L"",string(e.what())=="UTF-8"?L"Файл не в UTF-8.":L"Ошибка файла. Проверь путь и доступ на запись.");
            if (op==L"connect" || op==L"run") studio->pause(L"Сеанс прерван.");
        }
    }
}

static HRESULT setup(HRESULT hr,ICoreWebView2Controller* ctrl) {
    if (FAILED(hr) || !ctrl) {fail(hr);return S_OK;}
    controller=ctrl;
    ctrl->get_CoreWebView2(&view);
    ComPtr<ICoreWebView2_3> host;
    if (!view || FAILED(view.As(&host))) {fail(E_NOINTERFACE);return S_OK;}
    ComPtr<ICoreWebView2Settings> settings;
    view->get_Settings(&settings);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    ComPtr<ICoreWebView2Settings3> settings3;
    if (SUCCEEDED(settings.As(&settings3))) settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    ComPtr<ICoreWebView2Controller2> ctrl2;
    if (SUCCEEDED(controller.As(&ctrl2))) ctrl2->put_DefaultBackgroundColor({255,20,23,28});
    EventRegistrationToken t{};
    view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* e) -> HRESULT {
            LPWSTR dest=nullptr;
            e->get_Uri(&dest);
            e->put_Cancel(!dest || wcscmp(dest,url)!=0);
            CoTaskMemFree(dest);
            return S_OK;
        }).Get(),&t);
    view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* e)->HRESULT{return e->put_Handled(TRUE);}).Get(),&t);
    view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* e)->HRESULT {
            LPWSTR src=nullptr,raw=nullptr;
            e->get_Source(&src);
            if (src && !wcscmp(src,url) && SUCCEEDED(e->TryGetWebMessageAsString(&raw)) && raw) dispatch(raw);
            CoTaskMemFree(raw);
            CoTaskMemFree(src);
            return S_OK;
        }).Get(),&t);
    hr=host->SetVirtualHostNameToFolderMapping(L"glua.local",(studio->base/"ui").c_str(),COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY);
    resize();
    if (SUCCEEDED(hr)) hr=view->Navigate(url);
    if (FAILED(hr)) fail(hr);
    return S_OK;
}

static LRESULT CALLBACK windowProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp && IsZoomed(h)) {
                MONITORINFO m{sizeof(m)};
                GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&m);
                reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0]=m.rcWork;
            }
            return 0;
        case WM_NCHITTEST: {
            if (IsZoomed(h)) break;
            RECT r{}; GetWindowRect(h,&r);
            int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp),pad=6;
            bool left=x<r.left+pad,right=x>=r.right-pad;
            if (y<r.top+pad) return left?HTTOPLEFT:right?HTTOPRIGHT:HTTOP;
            if (y>=r.bottom-pad) return left?HTBOTTOMLEFT:right?HTBOTTOMRIGHT:HTBOTTOM;
            if (left || right) return left?HTLEFT:HTRIGHT;
            break;
        }
        case WM_GETMINMAXINFO: {
            auto m=reinterpret_cast<MINMAXINFO*>(lp);
            int dpi=GetDpiForWindow(h);
            m->ptMinTrackSize={MulDiv(880,dpi,96),MulDiv(550,dpi,96)};
            return 0;
        }
        case WM_DPICHANGED: {
            RECT r=*reinterpret_cast<RECT*>(lp);
            SetWindowPos(h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER);
            return 0;
        }
        case WM_SIZE: resize(); return 0;
        case WM_MOVE: if (controller) controller->NotifyParentWindowPositionChanged(); return 0;
        case WM_SETFOCUS: if (controller) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); return 0;
        case WM_TIMER:
            if (ready && studio) {
                try { studio->poll(); }
                catch (...) { studio->pause(L"Ошибка доступа к файлам сессии. Проверь права на папку игры."); }
            }
            return 0;
        case WM_CLOSE: if (ready) send(L"closing"); else DestroyWindow(h); return 0;
        case WM_DESTROY: KillTimer(h,1);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr,exe,DWORD(std::size(exe)));
    auto dir=fs::path(exe).parent_path();
    try {
        if (!fs::exists(dir/"ui"/"index.html")) throw std::runtime_error("ui");
        studio=std::make_unique<Studio>(dir,send);
    } catch (...) {
        MessageBoxW(nullptr,L"Проверь папки ui и samples и права на запись рядом с GLuaStudio.exe.",L"GLua Studio",MB_ICONERROR);
        return 2;
    }
    WNDCLASSW cls{};
    cls.hInstance=instance;
    cls.lpszClassName=L"GLuaStudio";
    cls.lpfnWndProc=windowProc;
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hbrBackground=static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    RegisterClassW(&cls);
    auto dpi=GetDpiForSystem();
    RECT r{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0);
    int w=std::min<int>(r.right-r.left,MulDiv(1087,dpi,96)),h=std::min<int>(r.bottom-r.top,MulDiv(679,dpi,96));
    window=CreateWindowExW(0,cls.lpszClassName,L"GLua Studio",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        (r.right+r.left-w)/2,(r.bottom+r.top-h)/2,w,h,nullptr,nullptr,instance,nullptr);
    if (!window) return 3;
    DWORD corner=2;
    DwmSetWindowAttribute(window,33,&corner,sizeof(corner));
    ShowWindow(window,show);
    SetTimer(window,1,180,nullptr);
    auto hr=CreateCoreWebView2EnvironmentWithOptions(nullptr,(dir/"profile").c_str(),nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT result,ICoreWebView2Environment* env)->HRESULT {
                if (FAILED(result) || !env) {fail(result);return S_OK;}
                result=env->CreateCoreWebView2Controller(window,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(setup).Get());
                if (FAILED(result)) fail(result);
                return S_OK;
            }).Get());
    if (FAILED(hr)) {fail(hr);return 4;}
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) { TranslateMessage(&msg);DispatchMessageW(&msg); }
    if (controller) controller->Close();
    view.Reset();
    controller.Reset();
    if (!studio->session.empty()) studio->stop(L"");
    studio.reset();
    CoUninitialize();
    return 0;
}
