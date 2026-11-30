#include "updateprogress_win.h"
#include "startupcheck_win.h"
#include <windows.h>
#include <shellapi.h>
#include <condition_variable>
#include <chrono>
#include <mutex>
#include <thread>

namespace zzlogg::updater::detail {
namespace {
constexpr wchar_t WindowClass[]=L"ZzLogg.UpdateProgress";
constexpr int RetryId=101,LogId=102,CloseId=103,StatusId=104,DetailId=105;
struct Text {
    const wchar_t *title,*closing,*installing,*restarting,*installFailed,*restartFailed,
        *busy,*failed,*running,*retry,*log,*close;
};
Text localizedText() {
    const auto language=GetUserDefaultUILanguage();
    if(PRIMARYLANGID(language)==LANG_CHINESE) {
        if(SUBLANGID(language)==SUBLANG_CHINESE_TRADITIONAL
            || SUBLANGID(language)==SUBLANG_CHINESE_HONGKONG
            || SUBLANGID(language)==SUBLANG_CHINESE_MACAU)
            return {L"ZzLogg 更新",L"正在關閉 ZzLogg…",L"正在安裝更新…",L"正在啟動 ZzLogg…",
                L"更新未完成",L"已更新成功，但自動啟動失敗",L"請稍候，完成後將自動開啟 ZzLogg。",
                L"請查看日誌了解失敗原因。",L"新程式仍在執行，但尚未確認就緒；為避免重複啟動，請先檢查程式視窗。",
                L"重新啟動",L"查看日誌",L"關閉"};
        return {L"ZzLogg 更新",L"正在关闭 ZzLogg…",L"正在安装更新…",L"正在启动 ZzLogg…",
            L"更新未完成",L"已更新成功，但自动启动失败",L"请稍候，完成后将自动打开 ZzLogg。",
            L"请查看日志了解失败原因。",L"新程序仍在运行，但尚未确认就绪；为避免重复启动，请先检查程序窗口。",
            L"重新启动",L"查看日志",L"关闭"};
    }
    return {L"ZzLogg update",L"Closing ZzLogg…",L"Installing the update…",L"Starting ZzLogg…",
        L"The update did not finish",L"Update installed, but automatic startup failed",
        L"Please wait. ZzLogg will open automatically when ready.",L"See the log for details.",
        L"The new process is still running but is not ready. Check its window before starting another instance.",
        L"Retry startup",L"View log",L"Close"};
}
}
struct UpdateProgressWindow::Impl {
    explicit Impl(std::wstring path):logPath(std::move(path)),text(localizedText()){}
    struct State {
        UpdateStage stage=UpdateStage::Closing;
        bool terminal=false,installed=false,retry=false,stop=false;
    } state;
    std::wstring logPath;
    Text text;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread thread;
    bool started=false,available=false,chosen=false;
    UpdateAction action=UpdateAction::Close;
    HWND window=nullptr,status=nullptr,detail=nullptr,retry=nullptr,log=nullptr,close=nullptr;
    HFONT font=nullptr,headline=nullptr;
    State displayed;
    bool firstPaint=true;
    int scale=96;
    int px(int value) const {return MulDiv(value,scale,96);}
    static LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam) {
        auto* self=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self)return DefWindowProcW(hwnd,message,wParam,lParam);
        if(message==WM_TIMER){self->render();return 0;}
        if(message==WM_COMMAND) {
            const auto id=LOWORD(wParam);
            if(id==LogId) {
                wchar_t system[MAX_PATH]{};
                const auto size=GetSystemDirectoryW(system,MAX_PATH);
                if(size && size<MAX_PATH) {
                    const auto editor=std::wstring(system)+L"\\notepad.exe";
                    const auto args=quoteWindowsArgument(self->logPath);
                    ShellExecuteW(hwnd,L"open",editor.c_str(),args.c_str(),system,SW_SHOWNORMAL);
                }
                return 0;
            }
            if(id==CloseId || id==IDCANCEL){SendMessageW(hwnd,WM_CLOSE,0,0);return 0;}
            if(id==RetryId) {
                {
                    std::lock_guard<std::mutex> lock(self->mutex);
                    if(!self->state.terminal || !self->state.retry || self->chosen)return 0;
                    self->action=UpdateAction::Retry;self->chosen=true;
                    self->state.terminal=false;self->state.retry=false;
                    self->state.stage=UpdateStage::Restarting;
                }
                self->changed.notify_all();self->render();return 0;
            }
        }
        if(message==WM_CLOSE) {
            {
                std::lock_guard<std::mutex> lock(self->mutex);
                if(!self->state.terminal)return 0;
                self->action=UpdateAction::Close;self->chosen=true;
            }
            self->changed.notify_all();DestroyWindow(hwnd);return 0;
        }
        if(message==WM_DESTROY) {PostQuitMessage(0);return 0;}
        return DefWindowProcW(hwnd,message,wParam,lParam);
    }
    HWND control(const wchar_t* cls,const wchar_t* label,DWORD style,int x,int y,int w,int h,int id) {
        const auto handle=CreateWindowExW(0,cls,label,WS_CHILD|WS_VISIBLE|style,
            px(x),px(y),px(w),px(h),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(handle,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
        return handle;
    }
    void render() {
        State current;
        {std::lock_guard<std::mutex> lock(mutex);current=state;}
        if(current.stop){DestroyWindow(window);return;}
        if(!firstPaint && current.terminal==displayed.terminal && current.stage==displayed.stage
            && current.installed==displayed.installed && current.retry==displayed.retry)return;
        firstPaint=false;displayed=current;
        const wchar_t* heading=current.terminal?(current.installed?text.restartFailed:text.installFailed)
            :current.stage==UpdateStage::Closing?text.closing
            :current.stage==UpdateStage::Installing?text.installing:text.restarting;
        SetWindowTextW(status,heading);
        SetWindowTextW(detail,current.terminal
            ?(current.installed && !current.retry?text.running:text.failed):text.busy);
        ShowWindow(retry,current.terminal && current.retry?SW_SHOW:SW_HIDE);
        ShowWindow(log,current.terminal?SW_SHOW:SW_HIDE);
        ShowWindow(close,current.terminal?SW_SHOW:SW_HIDE);
        EnableMenuItem(GetSystemMenu(window,FALSE),SC_CLOSE,
            MF_BYCOMMAND|(current.terminal?MF_ENABLED:MF_GRAYED));
        if(current.terminal)SetFocus(current.retry?retry:close);
    }
    void run() {
        scale=GetDpiForSystem();
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.lpfnWndProc=procedure;cls.hInstance=instance;
        cls.lpszClassName=WindowClass;cls.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        cls.hIcon=LoadIconW(nullptr,MAKEINTRESOURCEW(32516));cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
        RegisterClassW(&cls);
        const DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
        RECT rect{0,0,px(520),px(215)};AdjustWindowRectEx(&rect,style,FALSE,0);
        RECT area{};SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
        const auto width=rect.right-rect.left,height=rect.bottom-rect.top;
        window=CreateWindowExW(WS_EX_APPWINDOW,WindowClass,text.title,style,
            area.left+(area.right-area.left-width)/2,area.top+(area.bottom-area.top-height)/2,
            width,height,nullptr,nullptr,instance,this);
        if(window) {
            font=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
            headline=CreateFontW(-px(20),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
            status=control(L"STATIC",L"",SS_LEFT,24,22,472,52,StatusId);
            SendMessageW(status,WM_SETFONT,reinterpret_cast<WPARAM>(headline),TRUE);
            detail=control(L"STATIC",L"",SS_LEFT,24,82,472,62,DetailId);
            retry=control(L"BUTTON",text.retry,WS_TABSTOP|BS_PUSHBUTTON,136,166,116,30,RetryId);
            log=control(L"BUTTON",text.log,WS_TABSTOP|BS_PUSHBUTTON,260,166,116,30,LogId);
            close=control(L"BUTTON",text.close,WS_TABSTOP|BS_PUSHBUTTON,384,166,112,30,CloseId);
            if(!status || !detail || !retry || !log || !close || !SetTimer(window,1,100,nullptr)) {
                DestroyWindow(window);window=nullptr;
            } else {
                render();ShowWindow(window,SW_SHOWNORMAL);
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex);started=true;available=window!=nullptr;
        }
        changed.notify_all();
        if(window) {
            MSG message{};
            while(GetMessageW(&message,nullptr,0,0)>0) {
                if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
            }
        }
        if(headline)DeleteObject(headline);
        if(font)DeleteObject(font);
        {std::lock_guard<std::mutex> lock(mutex);available=false;}
        changed.notify_all();
    }
    void ensureStarted() {
        std::unique_lock<std::mutex> lock(mutex);
        if(!thread.joinable()) {
            try {thread=std::thread([this]{
                try {run();}
                catch(...) {
                    if(window && IsWindow(window))DestroyWindow(window);
                    {std::lock_guard<std::mutex> guard(mutex);started=true;available=false;}
                    changed.notify_all();
                }
            });}
            catch(...) {started=true;available=false;return;}
        }
        changed.wait(lock,[this]{return started;});
    }
};
UpdateProgressWindow::UpdateProgressWindow(std::wstring logPath):impl_(std::make_unique<Impl>(std::move(logPath))){}
UpdateProgressWindow::~UpdateProgressWindow(){complete();}
void UpdateProgressWindow::stage(UpdateStage stage) {
    {std::lock_guard<std::mutex> lock(impl_->mutex);impl_->state.stage=stage;impl_->state.terminal=false;impl_->state.retry=false;}
    impl_->ensureStarted();
}
UpdateAction UpdateProgressWindow::failure(bool installed,bool retryAllowed,std::uint32_t) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->state.terminal=true;impl_->state.installed=installed;impl_->state.retry=retryAllowed;
    }
    impl_->ensureStarted();
    std::unique_lock<std::mutex> lock(impl_->mutex);
    if(!impl_->changed.wait_for(lock,std::chrono::milliseconds(250),
        [this]{return impl_->chosen || !impl_->available;}))return UpdateAction::Refresh;
    const auto action=impl_->chosen?impl_->action:UpdateAction::Close;
    impl_->chosen=false;
    return action;
}
void UpdateProgressWindow::complete() {
    {std::lock_guard<std::mutex> lock(impl_->mutex);impl_->state.stop=true;}
    if(impl_->thread.joinable())impl_->thread.join();
}
}
