#pragma once
#include "installer.hpp"
#include <nexus/ui/placement.hpp>
#include <GDIWidgets.hpp>
#include <GDINativeHost.hpp>
#include <GDIRoundedCheckbox.hpp>
#include <GDIAction.hpp>
#include <GDIWindow.hpp>
#include <thread>
#include <atomic>
#include <objbase.h>

namespace setup {
// Una sola operación. El hilo de trabajo publica progreso y nunca manipula los controles.
class Wizard {
    Manifest product;
    std::filesystem::path package;
    std::wstring action, result;
    HWND window{}, shortcuts{}, startup{}, progress{}, status{}, accept{}, cancel{};
    HFONT font{};
    std::thread worker;
    std::atomic<bool> done{false};
    bool ok=false;
    int scale(int v) const { return MulDiv(v,GetDpiForWindow(window),96); }
    HWND place(HWND c,int x,int y,int width,int height) {
        if(!c) throw std::runtime_error("control");
        gdi_engine::place(c,scale(x),scale(y),scale(width),scale(height));
        SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
        return c;
    }
    HWND control(const wchar_t *cls,const wchar_t *text,int y,DWORD style=0) {
        return place(CreateWindowW(cls,text,WS_CHILD|WS_VISIBLE|style,0,0,0,0,window,nullptr,
            GetModuleHandleW(nullptr),nullptr),20,y,560,26);
    }
    HWND check(const wchar_t* text,int y,bool enabled,bool value) {
        auto c=control(L"BUTTON",text,y,WS_TABSTOP|BS_AUTOCHECKBOX);
        gdi_engine::rounded_checkbox::attach(c);
        SendMessageW(c,BM_SETCHECK,value?BST_CHECKED:BST_UNCHECKED,0);
        if(!enabled) ShowWindow(c,SW_HIDE);
        return c;
    }
    void build() {
        gdi_engine::set_window_theme(window,gdi_engine::system_prefers_dark());
        font=gdi_engine::create_font(GetDpiForWindow(window),13);
        if(!font) throw std::runtime_error("font");
        control(L"STATIC",(widen(product.name)+L"   "+widen(product.version)+L"   ·   "+widen(product.publisher)).c_str(),20,SS_ENDELLIPSIS);
        control(L"STATIC",install_directory(product.id).c_str(),51,SS_PATHELLIPSIS);
        shortcuts=check(L"Crear accesos directos",91,!product.shortcuts.empty(),true);
        bool elevated=false;
        for(const auto &item:product.autostarts) elevated|=item.elevated;
        startup=check(elevated?L"Iniciar con Windows con permisos de administrador":L"Iniciar con Windows",
                      123,!product.autostarts.empty(),false);
        status=control(L"STATIC",L"Revisa las opciones antes de continuar.",168);
        progress=place(gdi_engine::create_progress(window,203,0,100,0),20,200,560,22);
        gdi_engine::ActionPresentation p;
        p.glyph=gdi_engine::Action::Accept;
        p.role=gdi_engine::ActionRole::Primary;
        accept=place(gdi_engine::create_action_button(window,IDOK,action.c_str(),p),20,250,175,32);
        p.glyph=gdi_engine::Action::Close;
        p.role=gdi_engine::ActionRole::Secondary;
        cancel=place(gdi_engine::create_action_button(window,IDCANCEL,L"Cerrar",p),450,250,130,32);
    }
    void begin() {
        if(worker.joinable() || done.load()) return;
        Manifest selected=product;
        if(SendMessageW(shortcuts,BM_GETCHECK,0,0)!=BST_CHECKED) selected.shortcuts.clear();
        if(SendMessageW(startup,BM_GETCHECK,0,0)!=BST_CHECKED) selected.autostarts.clear();
        if(!SetTimer(window,1,100,nullptr)) throw std::runtime_error("timer");
        worker=std::thread([this,m=std::move(selected)] {
            HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
            try {
                if(SUCCEEDED(hr)) ok=install(m,package,result,window);
            } catch(...) { ok=false; }
            if(SUCCEEDED(hr)) CoUninitialize();
            done.store(true);
        });
        for(HWND h:{shortcuts,startup,accept,cancel}) EnableWindow(h,FALSE);
        SetWindowTextW(status,L"Verificando los archivos del paquete…");
    }
    static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l) {
        auto *s=reinterpret_cast<Wizard*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if(m==WM_NCCREATE) {
            s=static_cast<Wizard*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            s->window=h;
            SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(s));
        }
        if(!s) return DefWindowProcW(h,m,w,l);
        try {
            switch(m) {
            case WM_CREATE: s->build(); return 0;
            case WM_ERASEBKGND:
                return gdi_engine::erase_host_background(h,reinterpret_cast<HDC>(w),gdi_engine::theme_for_window(h).background);
            case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
                return gdi_engine::native_control_colors(m,reinterpret_cast<HDC>(w),reinterpret_cast<HWND>(l));
            case WM_COMMAND:
                if(LOWORD(w)==IDOK && HIWORD(w)==BN_CLICKED) s->begin();
                if(LOWORD(w)==IDCANCEL) SendMessageW(h,WM_CLOSE,0,0);
                return 0;
            case WM_APP+41:
                if(!s->worker.joinable()) return 0;
                SendMessageW(s->progress,PBM_SETPOS,w,0);
                if(w>=75) SetWindowTextW(s->status,w>=90?L"Registrando el producto…":L"Instalando archivos…");
                return 0;
            case WM_TIMER:
                if(w==1 && s->done.load() && s->worker.joinable()) {
                    KillTimer(h,1);
                    s->worker.join();
                    EnableWindow(s->cancel,TRUE);
                    SetFocus(s->cancel);
                    if(s->ok) SendMessageW(s->progress,PBM_SETPOS,100,0);
                    SetWindowTextW(s->status,s->ok?L"Operación completada.":L"No se completó la instalación.");
                    if(!s->ok) MessageBoxW(h,s->result.empty()?L"Error de instalación.":s->result.c_str(),L"NexusSetup",MB_ICONERROR);
                }
                return 0;
            case WM_CLOSE: if(!s->worker.joinable()) DestroyWindow(h); return 0;
            case WM_DESTROY: PostQuitMessage(0); return 0;
            }
        } catch(...) {
            if(m==WM_CREATE) return -1;
            MessageBoxW(h,L"No se pudo iniciar la operación.",L"NexusSetup",MB_ICONERROR);
            return 0;
        }
        return DefWindowProcW(h,m,w,l);
    }
public:
    ~Wizard() {
        if(worker.joinable()) worker.join();
        if(IsWindow(window)) DestroyWindow(window);
        if(font) DeleteObject(font);
    }
    int run(const Manifest &m,const std::filesystem::path &path,const wchar_t *verb) {
        product=m; package=path; action=verb;
        WNDCLASSW wc{};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=proc;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.lpszClassName=L"NexusSetup.Package";
        if(!RegisterClassW(&wc)) return 2;
        DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
        RECT r{0,0,MulDiv(600,GetDpiForSystem(),96),MulDiv(305,GetDpiForSystem(),96)};
        AdjustWindowRectEx(&r,style,FALSE,0);
        if(!CreateWindowW(wc.lpszClassName,L"NexusSetup · Instalación y mantenimiento",style,
            0,0,r.right-r.left,r.bottom-r.top,nullptr,nullptr,wc.hInstance,this)) return 2;
        nexus::ui::center_on_cursor(window);
        ShowWindow(window,SW_SHOW);
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0) if(!IsDialogMessageW(window,&msg)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if(worker.joinable()) worker.join();
        return ok?0:done.load()?2:1;
    }
};
}
