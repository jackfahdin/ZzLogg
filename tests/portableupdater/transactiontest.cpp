#include "transaction.h"
#include "retention.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <cstdlib>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <future>
#include <thread>
#endif
using namespace zzlogg::portable;
static void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
static void put(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << data;
}
static std::string get(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
template<class F> static void rejects(F f, const char* what) {
    bool caught=false; try { f(); } catch(const std::exception&) { caught=true; }
    check(caught, what);
}
static void crashChild(const char* executable,const fs::path& fixture,const char* fault) {
#ifdef _WIN32
    (void)executable;
    wchar_t image[32768]{};check(GetModuleFileNameW(nullptr,image,32768)>0,"Cannot locate crash fixture");
    std::wstring command=L"\""+std::wstring(image)+L"\" --crash \""+fixture.wstring()+L"\" "+std::wstring(fault,fault+std::char_traits<char>::length(fault));
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
    check(CreateProcessW(image,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process),"Cannot launch crash fixture");
    CloseHandle(process.hThread);
    const auto wait=WaitForSingleObject(process.hProcess,10000);
    if(wait!=WAIT_OBJECT_0) TerminateProcess(process.hProcess,1);
    DWORD code=0;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);
    check(wait==WAIT_OBJECT_0 && code==77,"Injected process death did not occur");
#else
    const auto child=fork();check(child>=0,"Cannot fork crash fixture");
    if(child==0) {execl(executable,executable,"--crash",fixture.c_str(),fault,nullptr);std::_Exit(78);}
    int status=0;check(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==77,"Injected process death did not occur");
#endif
}
int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "--crash") {
        const auto fixture=fs::path(argv[2]);
        replaceFiles(fixture/"app",fixture/"payload",fixture/"backup",{"ZzLogg.exe","obsolete.dll"},
                     {{"ZzLogg.exe",3,"new"},{"plugins/added.dll",3,"add"}},get,{},[&](const char* point) {
            if (std::string(point)==argv[3]) std::_Exit(77);
        });
        return 3;
    }
    // Resolve system aliases such as macOS /var before testing unsafe payload links.
    const auto base=fs::canonical(fs::temp_directory_path())/ ("zzlogg-portable-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        for (const auto* fault : {"journal", "replace", "delete"}) {
            const auto fixture=base/(std::string("crash-")+fault);
            put(fixture/"app/ZzLogg.exe","old"); put(fixture/"app/obsolete.dll","oldlib");
            put(fixture/"app/user.log","untouched");
            put(fixture/"payload/ZzLogg.exe","new"); put(fixture/"payload/plugins/added.dll","add");
            crashChild(argv[0],fixture,fault);
            if(std::string(fault)=="replace") {
                put(fixture/"backup/obsolete.dll","corrupt");
                rejects([&] {recoverFiles(fixture/"app",fixture/"backup",get);},"Corrupt backup accepted");
                check(get(fixture/"app/ZzLogg.exe")=="new","Recovery mutated installation before checking every backup");
                put(fixture/"backup/obsolete.dll","oldlib");
                put(fixture/"app/ZzLogg.exe","user edit");
                rejects([&] {recoverFiles(fixture/"app",fixture/"backup",get);},"Recovery overwrote an external edit");
                check(get(fixture/"app/ZzLogg.exe")=="user edit","External edit lost");
                fs::remove(fixture/"app/ZzLogg.exe");
            }
            check(recoverFiles(fixture/"app",fixture/"backup",get),"Interrupted transaction was not recovered");
            check(get(fixture/"app/ZzLogg.exe")=="old","Recovery did not restore executable");
            check(get(fixture/"app/obsolete.dll")=="oldlib","Recovery did not restore deleted library");
            check(!fs::exists(fixture/"app/plugins/added.dll"),"Recovery retained a new file");
            check(get(fixture/"app/user.log")=="untouched","Recovery changed user file");
            check(recoverFiles(fixture/"app",fixture/"backup",get),"Repeated recovery is not idempotent");
        }
        const auto spaceRoot=base/"space-app", spaceStage=base/"space-stage";
        put(spaceRoot/"old.dll",std::string(4096,'x')); fs::create_directories(spaceStage);
        const std::uintmax_t margin=64ULL*1024*1024;
        const std::vector<File> planned={{"new.dll",8192,"digest"}};
        const auto separate=[&](const fs::path& path) {return VolumeSpace{margin+8192,path.u8string()};};
        rejects([&] {checkUpdateSpace(spaceRoot,spaceStage,{"old.dll"},planned,8192,separate);},
                "Old backup size was ignored on staging volume");
        const auto fullTarget=[&](const fs::path& path) {return VolumeSpace{path==spaceRoot?margin:margin*4,path.u8string()};};
        rejects([&] {checkUpdateSpace(spaceRoot,spaceStage,{"old.dll"},planned,0,fullTarget);},
                "Full target volume was ignored");
        const auto shared=[&](const fs::path&) {return VolumeSpace{margin+16384,"shared"};};
        rejects([&] {checkUpdateSpace(spaceRoot,spaceStage,{"old.dll"},planned,8192,shared);},
                "Shared volume requirements were not combined");
        checkUpdateSpace(spaceRoot,spaceStage,{"old.dll"},planned,8192,
            [&](const fs::path&) {return VolumeSpace{margin*4,"shared"};});
        const auto cache = base/"retention";
        for (const auto* name : {"old", "recent", "failed", "pending", "unknown", "other-install"})
            put(cache/name/"backup", "recoverable");
        put(cache/"old"/"complete", "app");
        put(cache/"recent"/"complete", "app");
        put(cache/"other-install"/"complete", "other");
        fs::last_write_time(cache/"old", fs::file_time_type::clock::now()-std::chrono::hours(24));
        const auto completed = [](const fs::path& path) -> std::optional<std::string> {
            if (!fs::is_regular_file(path/"complete")) return std::nullopt;
            return get(path/"complete");
        };
        std::error_code retentionLinkError;
        fs::create_directory_symlink(cache/"recent", cache/"linked", retentionLinkError);
        zzlogg::maintenance::pruneCompleted(cache, completed);
        check(!fs::exists(cache/"old"), "Old completed transaction retained");
        for (const auto* name : {"recent", "failed", "pending", "unknown", "other-install"})
            check(fs::exists(cache/name/"backup"), "Recovery or unknown files deleted");
        if (!retentionLinkError) check(fs::is_symlink(cache/"linked"), "Linked transaction deleted");
        // These catch traversal/Windows aliases and attempts to claim user storage.
        for(const auto* bad : {"../a", "a/../b", "/a", "C:a", "a\\b", "a.", "a ",
             "CON", "foo/NUL.txt", "data/file", "config/x", "session/x", "logs/x",
             "ZzLogg.conf", "ZzLogg_session.conf", "a//b", "a:stream", "a\nfile", "PROGRA~1/file", "file~1.dll"})
            check(!safePath(bad), bad);
        check(safePath("platforms/qwindows.dll"), "regular payload path rejected");
        const auto root=base/"app", payload=base/"payload";
        put(root/"ZzLogg.exe", "old"); put(root/"obsolete.dll", "oldlib");
        put(root/"data/config/ZzLogg.ini", "settings"); put(root/"notes.txt", "notes");
        put(payload/"ZzLogg.exe", "new"); put(payload/"plugins/new.dll", "newlib");
        const std::vector<std::string> old={"ZzLogg.exe", "obsolete.dll"};
        // The transaction treats hashes as opaque; the executable supplies BCrypt SHA-256.
        const std::vector<File> files={{"ZzLogg.exe",3,"new"},{"plugins/new.dll",6,"newlib"}};
        const Hasher hash=[](const fs::path& p){return get(p);};
        // A new binary can pass its hash check but fail to load a DLL. The
        // validation must run after placement, while rollback is still possible.
        bool probed=false;
        rejects([&]{replaceFiles(root,payload,base/"probe-backup",old,files,hash,[&] {
            probed=true;
            check(get(root/"ZzLogg.exe")=="new", "probe ran before executable placement");
            check(!fs::exists(root/"obsolete.dll"), "probe ran before obsolete removal");
            throw std::runtime_error("new executable cannot start");
        });}, "failed startup committed transaction");
        check(probed,"startup validation was skipped");
        check(get(root/"ZzLogg.exe")=="old", "startup failure did not restore executable");
        check(get(root/"obsolete.dll")=="oldlib", "startup failure did not restore deleted file");
        check(!fs::exists(root/"plugins/new.dll"), "startup failure retained new file");
        check(get(root/"data/config/ZzLogg.ini")=="settings", "probe rollback changed settings");
        bool accepted=false;
        replaceFiles(root,payload,base/"backup",old,files,hash,[&] {
            check(get(root/"plugins/new.dll")=="newlib","startup validation missed new files");
            accepted=true;
        });
        check(accepted,"successful startup validation was skipped");
        check(get(root/"ZzLogg.exe")=="new", "new executable not installed");
        check(!fs::exists(root/"obsolete.dll"), "obsolete package file not removed");
        check(get(root/"data/config/ZzLogg.ini")=="settings", "settings changed");
        check(get(root/"notes.txt")=="notes", "unknown file changed");
        check(get(base/"backup/ZzLogg.exe")=="old", "backup not retained");
        const auto blockedRoot=base/"blocked-app";
        put(blockedRoot/"ZzLogg.exe","old");
        rejects([&]{replaceFiles(blockedRoot,payload,base/"blocked-backup",{"ZzLogg.exe"},
            {{"ZzLogg.exe",3,"new"}},hash,[] {throw RollbackBlocked("probe cannot be stopped");});},
            "stuck probe reported success");
        check(get(blockedRoot/"ZzLogg.exe")=="new","rollback replaced an image still in use");
        check(get(base/"blocked-backup/ZzLogg.exe")=="old","stuck probe lost recovery backup");
#ifdef _WIN32
        // A scanner can open a freshly copied executable after verification.
        // Reproduce that sharing violation until the scanner releases its handle.
        const auto scannedRoot=base/"scanned-app";
        put(scannedRoot/"ZzLogg.exe","old");
        std::future<void> scanner;
        bool scanned=false;
        const Hasher scanning=[&](const fs::path& path) {
            auto bytes=get(path);
            if(!scanned && path.filename()==".zzlogg-update-new") {
                const auto handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                    nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                check(handle!=INVALID_HANDLE_VALUE,"Cannot open scanner fixture handle");
                scanned=true;
                scanner=std::async(std::launch::async,[handle] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    CloseHandle(handle);
                });
            }
            return bytes;
        };
        replaceFiles(scannedRoot,payload,base/"scanned-backup",{"ZzLogg.exe"},
                     {{"ZzLogg.exe",3,"new"}},scanning);
        scanner.get();
        check(scanned && get(scannedRoot/"ZzLogg.exe")=="new","Transient scanner lock prevented replacement");
        check(get(base/"scanned-backup/ZzLogg.exe")=="old","Scanner retry lost original backup");
        HANDLE locked=INVALID_HANDLE_VALUE;
        const Hasher persistentLock=[&](const fs::path& path) {
            auto bytes=get(path);
            if(path.filename()==".zzlogg-update-new") {
                locked=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                    nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                check(locked!=INVALID_HANDLE_VALUE,"Cannot open persistent lock fixture handle");
            }
            return bytes;
        };
        put(scannedRoot/"ZzLogg.exe","old");
        bool rejected=false;
        const auto started=GetTickCount64();
        try {
            replaceFiles(scannedRoot,payload,base/"locked-backup",{"ZzLogg.exe"},
                         {{"ZzLogg.exe",3,"new"}},persistentLock);
        } catch(const fs::filesystem_error& error) {
            rejected=error.code().value()==ERROR_SHARING_VIOLATION || error.code().value()==ERROR_LOCK_VIOLATION;
        }
        if(locked!=INVALID_HANDLE_VALUE) CloseHandle(locked);
        check(rejected,"Persistent scanner lock was ignored");
        check(GetTickCount64()-started<10000,"Persistent scanner lock did not stop promptly");
        check(get(scannedRoot/"ZzLogg.exe")=="old","Persistent lock did not restore original executable");
        check(get(base/"locked-backup/ZzLogg.exe")=="old","Persistent lock lost original backup");
#endif
        put(root/"ZzLogg.exe", "old");
        auto corrupt=files; corrupt[0].sha256="incorrect";
        rejects([&]{replaceFiles(root,payload,base/"badbackup",old,corrupt,hash);}, "bad hash accepted");
        check(get(root/"ZzLogg.exe")=="old", "bad hash modified installation");
        rejects([&]{replaceFiles(root,payload,base/"conflict",old,files,hash);}, "unknown collision overwritten");
        fs::remove(root/"plugins/new.dll");
        auto aliases=files; aliases.push_back({"zzlogg.exe",3,"new"});
        rejects([&]{replaceFiles(root,payload,base/"aliases",old,aliases,hash);}, "case alias accepted");
        std::error_code linkError;
        fs::create_directory_symlink(base,root/"link",linkError);
        if(!linkError) rejects([&]{validateTreePath(root,"link/escape");}, "symlink parent accepted");
#ifndef _WIN32
        else throw std::runtime_error("Cannot create symlink fixture");
#endif
        // A source disappearing after validation forces a real filesystem failure
        // after originals were backed up and exercises restoration of old bytes.
        bool removed=false;
        const Hasher disappearing=[&](const fs::path& p){ auto bytes=get(p);
            if(!removed && p.filename()==".zzlogg-update-new") { fs::remove(payload/"plugins/new.dll"); removed=true; }
            return bytes; };
        rejects([&]{replaceFiles(root,payload,base/"rollback",old,files,disappearing);}, "missing source accepted");
        check(get(root/"ZzLogg.exe")=="old", "rollback did not restore executable");
        check(get(root/"notes.txt")=="notes", "rollback damaged unknown file");
        put(payload/"plugins/new.dll", "newlib");
        put(root/".zzlogg-update-new", "preexisting");
        rejects([&]{replaceFiles(root,payload,base/"unfinished",old,files,hash);}, "unfinished file accepted");
        check(get(root/".zzlogg-update-new")=="preexisting", "preexisting transaction file removed");
        fs::remove_all(base); std::cout << "portable transaction tests passed\n";
        return 0;
    } catch(const std::exception& e) {
        fs::remove_all(base); std::cerr << e.what() << '\n'; return 1;
    }
}
