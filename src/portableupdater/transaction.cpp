#include "transaction.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <map>
#include <fstream>
#include <iomanip>
#include <limits>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace zzlogg::portable {
namespace {
std::string folded(std::string value) {
    std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){ return char(std::tolower(c)); });
    return value;
}
void require(bool value, const std::string& error) { if(!value) throw std::runtime_error(error); }
bool pathExists(const fs::path& path) { return fs::symlink_status(path).type()!=fs::file_type::not_found; }
void placeFile(const fs::path& source,const fs::path& destination) {
#ifdef _WIN32
    // Image teardown and scanners can briefly hold a verified executable.
    // Retry placement only; persistent locks still take the rollback path.
    const auto deadline=GetTickCount64()+5000;
    for(;;) {
        if(MoveFileExW(source.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return;
        const auto error=GetLastError();
        if((error!=ERROR_SHARING_VIOLATION && error!=ERROR_LOCK_VIOLATION)
            || GetTickCount64()>=deadline)
            throw fs::filesystem_error("Cannot place updated file",source,destination,
                std::error_code(static_cast<int>(error),std::system_category()));
        Sleep(50);
    }
#else
    fs::rename(source,destination);
#endif
}
void noLink(const fs::path& path) {
    require(!fs::is_symlink(fs::symlink_status(path)),"Symbolic link in update path: " + path.u8string());
#ifdef _WIN32
    const auto flags=GetFileAttributesW(path.c_str());
    require(flags==INVALID_FILE_ATTRIBUTES || !(flags&FILE_ATTRIBUTE_REPARSE_POINT),
            "Reparse point in update path: " + path.u8string());
#endif
}
void checkSet(const std::vector<std::string>& paths) {
    std::set<std::string> names;
    for(const auto& path:paths) {
        require(safePath(path),"Unsafe package path: " + path);
        require(names.insert(folded(path)).second,"Duplicate package path: " + path);
    }
    for(const auto& path:names) {
        auto slash=path.find('/');
        while(slash!=std::string::npos) {
            require(!names.count(path.substr(0,slash)),"File/directory alias in package: " + path);
            slash=path.find('/',slash+1);
        }
    }
}
}
bool safePath(const std::string& path) {
    if(path.empty() || path.size()>220 || path.front()=='/' || path.back()=='/') return false;
    for(char value:path) {
        const auto c=static_cast<unsigned char>(value);
        if(c<32 || c>=127 || c=='\\' || c==':' || c=='<' || c=='>' || c=='"' || c=='|' || c=='?' || c=='*' || c=='~') return false;
    }
    const auto lower=folded(path);
    const auto first=lower.substr(0,lower.find('/'));
    static const std::set<std::string> reserved={"data","config","settings","session","sessions","logs",
        "zzlogg.conf","zzlogg_session.conf","zzlogg.ini","zzlogg_session.ini","klogg.conf",
        "klogg_session.conf","storage-manifest.ini",".zzlogg-update.lock"};
    if(reserved.count(first)) return false;
    std::size_t start=0;
    while(start<lower.size()) {
        const auto end=lower.find('/',start);
        const auto component=lower.substr(start,end==std::string::npos?end:end-start);
        if(component.empty() || component.back()=='.' || component.back()==' ') return false;
        const auto stem=component.substr(0,component.find('.'));
        if(stem=="con" || stem=="prn" || stem=="aux" || stem=="nul" || stem=="conin$" || stem=="conout$") return false;
        if(stem.size()==4 && (stem.substr(0,3)=="com" || stem.substr(0,3)=="lpt") && stem[3]>='0' && stem[3]<='9') return false;
        if(component.find(".zzlogg-update-")==0) return false;
        if(end==std::string::npos) break;
        start=end+1;
    }
    return true;
}
void validateTreePath(const fs::path& root, const std::string& relative) {
    require(safePath(relative),"Unsafe update path: " + relative);
    require(root.is_absolute(),"Update root must be absolute");
    fs::path cursor;
    for(const auto& component:root.lexically_normal()) { cursor/=component; noLink(cursor); }
    require(fs::is_directory(root),"Update directory is missing");
    cursor=root;
    const auto rel=fs::u8path(relative);
    for(auto it=rel.begin();it!=rel.end();++it) {
        cursor/=*it; noLink(cursor);
        auto next=it; ++next;
        if(next!=rel.end() && pathExists(cursor)) require(fs::is_directory(cursor),"File blocks package directory: " + cursor.u8string());
    }
}
void validateTransaction(const fs::path& root, const fs::path& payload,
                         const std::vector<std::string>& oldFiles,
                         const std::vector<File>& newFiles, const Hasher& hash) {
    require(!newFiles.empty() && newFiles.size()<=20000 && oldFiles.size()<=20000,"Invalid package file count");
    checkSet(oldFiles);
    std::vector<std::string> paths; std::set<std::string> oldNames;
    for(const auto& name:oldFiles) {oldNames.insert(folded(name)); validateTreePath(root,name);
        require(!pathExists(root/fs::u8path(name)) || fs::is_regular_file(root/fs::u8path(name)),"Owned target is not a regular file: " + name);}
    for(const auto& file:newFiles) paths.push_back(file.path);
    checkSet(paths);
    for(const auto& file:newFiles) {
        validateTreePath(root,file.path); validateTreePath(payload,file.path);
        const auto target=root/fs::u8path(file.path), source=payload/fs::u8path(file.path);
        require(!pathExists(target) || (oldNames.count(folded(file.path)) && fs::is_regular_file(target)),"An unknown file blocks the update: " + file.path);
        require(fs::is_regular_file(source) && fs::file_size(source)==file.size,"Staged file size mismatch: " + file.path);
        require(hash(source)==file.sha256,"Staged file hash mismatch: " + file.path);
    }
}
namespace {
std::uintmax_t addBytes(std::uintmax_t a,std::uintmax_t b) {
    require(b<=std::numeric_limits<std::uintmax_t>::max()-a,"Update space requirement overflow"); return a+b;
}
VolumeSpace volumeSpace(const fs::path& path) {
    const auto available=fs::space(path).available;
#ifdef _WIN32
    wchar_t mount[MAX_PATH]{},volume[MAX_PATH]{};
    require(GetVolumePathNameW(path.c_str(),mount,MAX_PATH) && GetVolumeNameForVolumeMountPointW(mount,volume,MAX_PATH),"Cannot identify update volume");
    return {available,fs::path(volume).u8string()};
#else
    struct stat info{}; require(::stat(path.c_str(),&info)==0,"Cannot identify update volume");
    return {available,std::to_string(info.st_dev)};
#endif
}
void flushFile(const fs::path& path) {
#ifdef _WIN32
    const auto file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(file!=INVALID_HANDLE_VALUE,"Cannot open durable update file");
    const bool ok=FlushFileBuffers(file); CloseHandle(file); require(ok,"Cannot flush update file");
#else
    const int file=::open(path.c_str(),O_RDONLY); require(file>=0,"Cannot open durable update file");
    const bool ok=::fsync(file)==0; ::close(file); require(ok,"Cannot flush update file");
#endif
}
void flushDirectory(const fs::path& path) {
#ifndef _WIN32
    const int directory=::open(path.c_str(),O_RDONLY|O_DIRECTORY); require(directory>=0,"Cannot open durable update directory");
    const bool ok=::fsync(directory)==0; ::close(directory); require(ok,"Cannot flush update directory");
#else
    (void)path; // File flush + write-through MoveFileExW provide the Windows boundary.
#endif
}
struct RecoveryJournal {
    std::string state,root;
    std::vector<File> oldFiles,newFiles;
};
const char* journalName=".zzlogg-update-state";
void saveJournal(const fs::path& backup,const RecoveryJournal& journal) {
    const auto temporary=backup/".zzlogg-update-state.tmp";
    noLink(temporary); noLink(backup/journalName);
    {
        std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
        output<<"ZZLOGG_RECOVERY_1\n"<<journal.state<<'\n'<<std::quoted(journal.root)<<'\n';
        for(const auto* files:{&journal.oldFiles,&journal.newFiles}) {
            output<<files->size()<<'\n';
            for(const auto& file:*files) output<<std::quoted(file.path)<<' '<<file.size<<' '<<std::quoted(file.sha256)<<'\n';
        }
        output.flush(); require(bool(output),"Cannot write recovery journal");
    }
    flushFile(temporary);placeFile(temporary,backup/journalName);flushDirectory(backup);
}
RecoveryJournal readJournal(const fs::path& backup) {
    noLink(backup/journalName);
    require(fs::is_regular_file(backup/journalName) && fs::file_size(backup/journalName)<=8*1024*1024,"Recovery journal missing or too large");
    std::ifstream input(backup/journalName,std::ios::binary);
    std::string magic; std::getline(input,magic);require(magic=="ZZLOGG_RECOVERY_1","Invalid recovery journal");
    RecoveryJournal journal; input>>journal.state>>std::quoted(journal.root);
    require(journal.root.size()<=32768 && (journal.state=="ready" || journal.state=="complete" || journal.state=="restored"),"Invalid recovery state");
    for(auto* files:{&journal.oldFiles,&journal.newFiles}) {
        std::size_t count=0;input>>count;require(bool(input) && count<=20000,"Invalid recovery file count");
        std::vector<std::string> paths;
        for(std::size_t i=0;i<count;++i) {
            File file; input>>std::quoted(file.path)>>file.size>>std::quoted(file.sha256);
            require(bool(input) && file.sha256.size()<=1024,"Invalid recovery metadata");
            paths.push_back(file.path);files->push_back(std::move(file));
        }
        checkSet(paths);
    }
    input>>std::ws;require(input.eof() && !journal.newFiles.empty(),"Unexpected recovery journal data");
    return journal;
}
}
void checkUpdateSpace(const fs::path& root,const fs::path& stage,
                      const std::vector<std::string>& oldFiles,const std::vector<File>& newFiles,
                      std::uintmax_t extraStageBytes,const SpaceQuery& query) {
    constexpr std::uintmax_t margin=64ULL*1024*1024;
    std::uintmax_t backups=0,incoming=0,largestOld=0;
    for(const auto& name:oldFiles) {
        validateTreePath(root,name);const auto path=root/fs::u8path(name);
        if(!pathExists(path)) continue;
        require(fs::is_regular_file(path),"Invalid backup source");
        const auto size=fs::file_size(path);backups=addBytes(backups,size);largestOld=std::max(largestOld,size);
    }
    for(const auto& file:newFiles) incoming=addBytes(incoming,file.size);
    const auto get=query?query:SpaceQuery(volumeSpace);
    const auto target=get(root),staging=get(stage);
    require(!target.volume.empty() && !staging.volume.empty(),"Cannot identify update volumes");
    const auto stageBytes=addBytes(backups,extraStageBytes),targetBytes=addBytes(incoming,largestOld);
    if(target.volume==staging.volume)
        require(std::min(target.available,staging.available)>=addBytes(addBytes(stageBytes,targetBytes),margin),"Insufficient shared volume space for portable update and recovery");
    else {
        require(staging.available>=addBytes(stageBytes,margin),"Insufficient staging volume space for portable backup");
        require(target.available>=addBytes(targetBytes,margin),"Insufficient target volume space for portable update and recovery");
    }
}
bool recoveryCompleted(const fs::path& root,const fs::path& backup,const Hasher& hash) {
    validateTreePath(root,"ZzLogg.exe");validateTreePath(backup,"ZzLogg.exe");
    const auto journal=readJournal(backup);
    if(journal.state!="restored" || fs::u8path(journal.root)!=fs::canonical(root)) return false;
    std::set<std::string> old;
    for(const auto& file:journal.oldFiles) {
        validateTreePath(root,file.path);const auto path=root/fs::u8path(file.path);
        if(!fs::is_regular_file(path) || fs::file_size(path)!=file.size || hash(path)!=file.sha256) return false;
        old.insert(folded(file.path));
    }
    for(const auto& file:journal.newFiles) {
        validateTreePath(root,file.path);
        if(!old.count(folded(file.path)) && pathExists(root/fs::u8path(file.path))) return false;
    }
    return true;
}
bool recoverFiles(const fs::path& root,const fs::path& backup,const Hasher& hash) {
    validateTreePath(root,"ZzLogg.exe");validateTreePath(backup,"ZzLogg.exe");
    auto journal=readJournal(backup);
    require(fs::u8path(journal.root)==fs::canonical(root),"Recovery installation does not match journal");
    if(journal.state=="complete") return false;
    // Validate the entire scene first. Never overwrite an unrelated edit or
    // use a damaged backup; leave both the journal and evidence intact.
    std::map<std::string,File> oldFiles,newFiles;
    for(const auto& file:journal.oldFiles) {
        validateTreePath(backup,file.path);
        const auto source=backup/fs::u8path(file.path);
        require(fs::is_regular_file(source) && fs::file_size(source)==file.size && hash(source)==file.sha256,"Recovery backup verification failed: "+file.path);
        oldFiles.emplace(folded(file.path),file);
    }
    for(const auto& file:journal.newFiles) newFiles.emplace(folded(file.path),file);
    auto all=oldFiles;for(const auto& file:newFiles) all.emplace(file);
    for(const auto& pair:all) {
        const auto& name=pair.second.path;validateTreePath(root,name);
        const auto path=root/fs::u8path(name);if(!pathExists(path)) continue;
        require(fs::is_regular_file(path),"Recovery target changed type");
        const auto bytes=fs::file_size(path);const auto digest=hash(path);
        const auto matches=[&](const auto& files) {auto it=files.find(pair.first);return it!=files.end() && bytes==it->second.size && digest==it->second.sha256;};
        require(matches(oldFiles) || matches(newFiles),"Recovery target was modified: "+name);
    }
    for(const auto& pair:all) {
        const auto& name=pair.second.path;const auto target=root/fs::u8path(name);
        if(const auto old=oldFiles.find(pair.first);old!=oldFiles.end()) {
            fs::create_directories(target.parent_path());
            const auto temporary=target.parent_path()/".zzlogg-update-restore";
            noLink(temporary);if(pathExists(temporary)) {require(fs::is_regular_file(temporary),"Invalid recovery temporary file");fs::remove(temporary);}
            fs::copy_file(backup/fs::u8path(old->second.path),temporary);
            require(fs::file_size(temporary)==old->second.size && hash(temporary)==old->second.sha256,"Restored file verification failed");
            flushFile(temporary);placeFile(temporary,target);
        } else fs::remove(target);
        if(!fs::exists(target.parent_path())) continue;
        flushDirectory(target.parent_path());
        const auto pending=target.parent_path()/".zzlogg-update-new";
        noLink(pending); if(pathExists(pending)) {
            require(fs::is_regular_file(pending),"Invalid pending file");
            // A scanner may still hold the rejected temporary image. Restored
            // originals are safe to launch; retain that residue for later retry.
            std::error_code ignored;fs::remove(pending,ignored);
        }
    }
    journal.state="restored";saveJournal(backup,journal);return true;
}
void replaceFiles(const fs::path& root, const fs::path& payload, const fs::path& backup,
                  const std::vector<std::string>& oldFiles,
                  const std::vector<File>& newFiles, const Hasher& hash,
                  const std::function<void()>& validateInstalled,const FaultPoint& faultPoint) {
    validateTransaction(root,payload,oldFiles,newFiles,hash);
    require(!pathExists(backup),"Backup directory already exists; preserve it for recovery");
    validateTreePath(backup.parent_path(),backup.filename().u8string());
    for(const auto& file:newFiles) {
        const auto parent=(root/fs::u8path(file.path)).parent_path();
        require(!pathExists(parent/".zzlogg-update-new") && !pathExists(parent/".zzlogg-update-restore"),
                "An unfinished update file blocks replacement");
    }
    checkUpdateSpace(root,backup.parent_path(),oldFiles,newFiles);
    fs::create_directories(backup);
    RecoveryJournal journal{"ready",fs::canonical(root).u8string(),{},newFiles};
    std::set<std::string> newNames;
    // Finish every backup before touching any installed byte.
    for(const auto& name:oldFiles) {
        const auto source=root/fs::u8path(name);
        if(!pathExists(source)) continue;
        const auto destination=backup/fs::u8path(name);
        fs::create_directories(destination.parent_path());
        fs::copy_file(source,destination);
        const auto size=fs::file_size(source),copiedSize=fs::file_size(destination);
        const auto digest=hash(source);
        require(size==copiedSize && hash(destination)==digest,"Backup verification failed: "+name);
        flushFile(destination);flushDirectory(destination.parent_path());
        journal.oldFiles.push_back({name,size,digest});
    }
    saveJournal(backup,journal);flushDirectory(backup.parent_path());
    if(faultPoint) faultPoint("journal");
    fs::path temporary;
    try {
        for(const auto& file:newFiles) {
            validateTreePath(root,file.path);
            const auto destination=root/fs::u8path(file.path);
            fs::create_directories(destination.parent_path());
            const auto temporaryName=destination.parent_path()/".zzlogg-update-new";
            require(!pathExists(temporaryName),"An unfinished update file blocks replacement");
            temporary=temporaryName;
            fs::copy_file(payload/fs::u8path(file.path),temporary);
            require(fs::file_size(temporary)==file.size && hash(temporary)==file.sha256,"Copied file verification failed: " + file.path);
            flushFile(temporary);
            placeFile(temporary,destination);flushDirectory(destination.parent_path());
            if(faultPoint) faultPoint("replace");
            temporary.clear(); newNames.insert(folded(file.path));
        }
        for(const auto& name:oldFiles) if(!newNames.count(folded(name))) {
            validateTreePath(root,name); fs::remove(root/fs::u8path(name));
            flushDirectory((root/fs::u8path(name)).parent_path());
            if(faultPoint) faultPoint("delete");
        }
        if(validateInstalled) validateInstalled();
        journal.state="complete";saveJournal(backup,journal);
    } catch(const RollbackBlocked&) {
        throw;
    } catch(const std::exception& original) {
        std::string recoveryError;
        if(!temporary.empty()) { std::error_code ec; fs::remove(temporary,ec); }
        try {recoverFiles(root,backup,hash);}
        catch(const std::exception& error) {recoveryError=error.what();}
        if(!recoveryError.empty()) throw std::runtime_error(std::string(original.what()) + "; rollback incomplete: " + recoveryError + "Backup: " + backup.u8string());
        throw;
    }
}
}
