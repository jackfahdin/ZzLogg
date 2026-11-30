#include "updateprogress_win.h"
#include <windows.h>
#include <chrono>
#include <future>
#include <iostream>
#include <string>
using namespace zzlogg::updater::detail;
namespace {
int failures=0;
void check(bool ok,const char* text){if(!ok){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
HWND progressWindow() {
    HWND found=nullptr;
    EnumWindows([](HWND window,LPARAM data)->BOOL {
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        wchar_t name[80]{};GetClassNameW(window,name,80);
        if(pid==GetCurrentProcessId() && std::wstring(name)==L"ZzLogg.UpdateProgress") {
            *reinterpret_cast<HWND*>(data)=window;return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&found));
    return found;
}
template<class Predicate> bool until(Predicate predicate) {
    const auto deadline=GetTickCount64()+5000;
    do {if(predicate())return true;Sleep(20);}while(GetTickCount64()<deadline);
    return false;
}
bool visible(HWND window,int id){return IsWindowVisible(GetDlgItem(window,id))!=FALSE;}
std::wstring label(HWND window,int id) {
    wchar_t text[512]{};GetWindowTextW(GetDlgItem(window,id),text,512);return text;
}
}
UpdateAction awaitChoice(UpdateProgressWindow& ui,bool installed,bool retry,unsigned error) {
    UpdateAction action;
    do {action=ui.failure(installed,retry,error);}while(action==UpdateAction::Refresh);
    return action;
}
int main() {
    {
        UpdateProgressWindow ui(L"C:\\update-last.log");
        ui.stage(UpdateStage::Closing);
        check(until([]{return progressWindow()!=nullptr;}),"progress window created");
        const auto window=progressWindow();
        const auto closing=label(window,104);
        check(!closing.empty(),"waiting stage is visible");
        check(!visible(window,101) && !visible(window,103),"no restart or cancel during installation");
        SendMessageW(window,WM_CLOSE,0,0);
        check(IsWindow(window),"close cannot terminate active installation feedback");
        ui.stage(UpdateStage::Installing);
        check(until([&]{return label(window,104)!=closing;}),"installation stage replaces waiting stage");
        const auto installing=label(window,104);
        ui.stage(UpdateStage::Restarting);
        check(until([&]{return label(window,104)!=installing;}),"startup stage replaces installation stage");
        auto action=std::async(std::launch::async,[&]{return awaitChoice(ui,true,true,5);});
        check(until([&]{return visible(window,101) && visible(window,102) && visible(window,103);}),
            "startup failure exposes retry, log and close");
        const auto startupFailure=label(window,104);
        SendMessageW(window,WM_COMMAND,101,0);
        check(action.get()==UpdateAction::Retry,"retry delivered to worker");
        check(until([&]{return !visible(window,101);}),"retry disables repeated clicks");
        auto live=std::async(std::launch::async,[&]{return awaitChoice(ui,true,false,258);});
        check(until([&]{return visible(window,103);}),"live candidate failure remains visible");
        check(!visible(window,101),"no duplicate launch while candidate is alive");
        SendMessageW(window,WM_COMMAND,103,0);
        check(live.get()==UpdateAction::Close,"terminal close delivered");
        ui.complete();
        check(!IsWindow(window),"terminal window closes without affecting worker");
        UpdateProgressWindow failed(L"C:\\update-last.log");
        auto failure=std::async(std::launch::async,[&]{return awaitChoice(failed,false,false,63);});
        check(until([]{auto w=progressWindow();return w && visible(w,103);}),"install failure can open directly");
        const auto failureWindow=progressWindow();
        check(label(failureWindow,104)!=startupFailure,"installation failure is distinguished from restart failure");
        check(!visible(failureWindow,101),"failed installation cannot request a restart");
        SendMessageW(failureWindow,WM_CLOSE,0,0);
        check(failure.get()==UpdateAction::Close,"failure closes");
    }
    {
        UpdateProgressWindow ui(L"C:\\update-last.log");
        ui.stage(UpdateStage::Restarting);
        const auto window=progressWindow();
        check(ui.failure(true,false,258)==UpdateAction::Refresh,
            "failure wait yields so relay can observe late readiness or exit");
        check(!visible(window,101),"live candidate initially prevents retry");
        check(ui.failure(true,true,1067)==UpdateAction::Refresh,
            "candidate exit refreshes terminal feedback without a new window");
        check(visible(window,101),"candidate exit enables retry on the existing window");
        ui.complete();
    }
    {
        UpdateProgressWindow ui(L"C:\\update-last.log");
        ui.stage(UpdateStage::Restarting);
        check(progressWindow()!=nullptr,"success test has visible progress");
        ui.complete();
        check(progressWindow()==nullptr,"successful startup closes automatically");
    }
    std::cout<<(failures?"progress FAILED":"progress ok")<<'\n';
    return failures?1:0;
}
