#include "bootstrap_win_p.h"
#include "stablepackage_p.h"
#include <sddl.h>
#include <aclapi.h>
#include <algorithm>
#include <cstring>
#include <limits>
namespace zzlogg::updater::detail {
namespace {
// A bootstrap path is restart or locator context, never installation
// authority: it must be an absolute local or UNC path without control
// characters.
bool absolutePathPlausibleImpl(const wchar_t* text,std::size_t length) {
    if(!length)return true;
    for(std::size_t i=0;i<length;++i)if(static_cast<uint16_t>(text[i])<0x20)return false;
    const bool drive=length>=3 && ((text[0]>=L'A' && text[0]<=L'Z') || (text[0]>=L'a' && text[0]<=L'z'))
        && text[1]==L':' && (text[2]==L'\\' || text[2]==L'/');
    const bool unc=length>=2 && text[0]==L'\\' && text[1]==L'\\';
    return drive || unc;
}
// Exactly 16 lowercase hexadecimal digits, nonzero: the locator shape shared
// by the credential path, the Inno Setup restricted entry and the engine parser.
bool locatorPlausible(const std::wstring& locator) {
    if(locator.size()!=16)return false;
    bool nonzero=false;
    for(const auto c:locator) {
        const bool digit=c>=L'0' && c<=L'9',lower=c>=L'a' && c<=L'f';
        if(!digit && !lower)return false;
        nonzero=nonzero || c!=L'0';
    }
    return nonzero;
}
// NUL-terminated length inside a fixed-capacity array; PathCapacity when unterminated.
std::size_t boundedLength(const wchar_t* text) {
    std::size_t length=0;
    while(length<PathCapacity && text[length])++length;
    return length;
}
// Package lease ceiling: the largest expected size the coordinator accepts.
inline constexpr uint64_t PackageSizeLimit=512ull*1024*1024;
// The installer-chain fields are either all absent, or all present and
// individually valid; half a set is always rejected. Both the mapping parser
// and the launch path answer this question here, so a request can never be
// silently degraded into a plain handshake by one side's weaker test.
bool installerFieldsConsistent(const wchar_t* installer,std::size_t installerLength,
    const wchar_t* root,std::size_t rootLength,uint64_t packageSize,const uint8_t* digest) {
    const bool digestSet=std::any_of(digest,digest+32,[](auto byte){return byte!=0;});
    if(!installerLength && !rootLength && !packageSize && !digestSet)return true;
    return installerLength && installerLength<PathCapacity
        && absolutePathPlausibleImpl(installer,installerLength)
        && rootLength && rootLength<PathCapacity
        && absolutePathPlausibleImpl(root,rootLength)
        && packageSize && packageSize<=PackageSizeLimit && digestSet;
}
}
bool absolutePathPlausible(const wchar_t* text,std::size_t length) {
    return absolutePathPlausibleImpl(text,length);
}
struct ChildBootstrap::Impl {
    update::detail::StablePackage self;
    // Observer handle on the reserved directory mutex, opened with SYNCHRONIZE
    // before Hello. Never waited on or owned: the handle keeps the named
    // object alive until the transaction finishes or this child ends. It must
    // close before restarting the application, whose startup checks existence.
    Handle directoryObserver;
};
ChildBootstrap::ChildBootstrap()=default;ChildBootstrap::~ChildBootstrap()=default;
bool ChildBootstrap::directoryReserved() const { return impl_ && static_cast<bool>(impl_->directoryObserver); }
void ChildBootstrap::releaseDirectoryObserver() {
    if(impl_)impl_->directoryObserver.reset();
}
bool ChildBootstrap::open(int argc,wchar_t** argv){
    if(argc!=2 || impl_)return false;
    uint64_t value=0;const std::wstring text=argv[1];if(text.empty() || text.size()>20)return false;
    for(auto c:text){if(c<L'0' || c>L'9' || value>((std::numeric_limits<uint64_t>::max)()-9)/10)return false;value=value*10+c-L'0';}
    if(!value)return false;Handle mapping(reinterpret_cast<HANDLE>(value));
    const auto view=MapViewOfFile(mapping.get(),FILE_MAP_READ,0,0,sizeof(BootstrapData));if(!view)return false;
    BootstrapData data{};std::memcpy(&data,view,sizeof(data));UnmapViewOfFile(view);
    // Retired mapping versions are never adopted; the data directory must be
    // NUL-terminated inside its fixed capacity and pass the plausibility scan.
    const auto directoryLength=boundedLength(data.dataDirectory);
    const bool installerConsistent=installerFieldsConsistent(
        data.installerPath,boundedLength(data.installerPath),
        data.installRoot,boundedLength(data.installRoot),data.packageSize,data.packageSha256);
    if(data.magic!=0x42555a5a || data.version!=4 || (data.flags&~DirectoryReserved) || !data.parentHandle
        || directoryLength==PathCapacity || !absolutePathPlausible(data.dataDirectory,directoryLength)
        || !installerConsistent
        || endpointName(data.transaction).empty()
        || !encodeMessage({MessageKind::Hello,data.transaction,data.token}))return false;
    ProcessIdentity parent,self;
    if(!parent.adopt(reinterpret_cast<HANDLE>(data.parentHandle),data.parent) || !parent.alive()
        || !self.open(GetCurrentProcessId()) || !self.samePrincipal(parent)
        || self.elevated()!=parent.elevated())return false;
    wchar_t executable[32768]{};auto length=GetModuleFileNameW(nullptr,executable,32768);
    auto lease=std::make_unique<Impl>();
    if(!length || length>=32768 || lease->self.open(executable)!=update::PackageVerificationError::None)return false;
    if(data.flags&DirectoryReserved) {
        // The parent still owns and holds the gate while this observer opens
        // the computed existing object; a missing object means the reservation
        // is gone and the handshake must never start.
        if(!data.directory.volumeSerial)return false;
        const auto name=InstallLock::mutexName(data.directory);
        if(name.empty())return false;
        Handle observer(OpenMutexW(SYNCHRONIZE,FALSE,name.c_str()));
        if(!observer)return false;
        lease->directoryObserver=std::move(observer);
    }
    data_=data;parent_=std::move(parent);impl_=std::move(lease);return true;
}
bool launchCopy(const RuntimeCopy& copy,const ChildLaunchRequest& request,ProcessIdentity& child){
    if(!copy.unchanged() || request.dataDirectory.size()>=PathCapacity
        || !absolutePathPlausible(request.dataDirectory.data(),request.dataDirectory.size()))return false;
    // Exactly the parser's acceptance: a half set fails the launch here
    // instead of reaching the child as a plain handshake with the fields
    // dropped.
    if(!installerFieldsConsistent(request.installerPath.data(),request.installerPath.size(),
        request.installRoot.data(),request.installRoot.size(),
        request.packageSize,request.packageSha256.data()))return false;
    const bool installerPresent=!request.installerPath.empty();
    ProcessIdentity parent;if(!parent.open(GetCurrentProcessId()))return false;
    HANDLE raw=nullptr;
    if(!DuplicateHandle(GetCurrentProcess(),parent.handle(),GetCurrentProcess(),&raw,PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,TRUE,0))return false;
    Handle inheritedParent(raw);
    Handle writable(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(BootstrapData),nullptr));if(!writable)return false;
    auto view=MapViewOfFile(writable.get(),FILE_MAP_WRITE,0,0,sizeof(BootstrapData));if(!view)return false;
    BootstrapData data;data.parentHandle=reinterpret_cast<uint64_t>(inheritedParent.get());
    data.parent=parent.stamp();data.transaction=request.transaction;data.token=request.token;
    if(request.reservedIdentity){data.flags=DirectoryReserved;data.directory=*request.reservedIdentity;}
    std::copy(request.dataDirectory.begin(),request.dataDirectory.end(),data.dataDirectory);
    if(installerPresent) {
        std::copy(request.installerPath.begin(),request.installerPath.end(),data.installerPath);
        std::copy(request.installRoot.begin(),request.installRoot.end(),data.installRoot);
        data.packageSize=request.packageSize;
        std::copy(request.packageSha256.begin(),request.packageSha256.end(),data.packageSha256);
    }
    std::memcpy(view,&data,sizeof(data));UnmapViewOfFile(view);
    if(!DuplicateHandle(GetCurrentProcess(),writable.get(),GetCurrentProcess(),&raw,FILE_MAP_READ,TRUE,0))return false;
    Handle inheritedMapping(raw);writable.reset();
    SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);if(!size)return false;
    std::vector<BYTE> storage(size);auto attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(attributes,1,0,&size))return false;
    HANDLE allowlist[]={inheritedParent.get(),inheritedMapping.get()};
    bool prepared=UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allowlist,sizeof(allowlist),nullptr,nullptr)!=FALSE;
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=attributes;
    std::wstring command=L"\""+copy.path()+L"\" "+std::to_wstring(reinterpret_cast<uint64_t>(inheritedMapping.get()));
    PROCESS_INFORMATION process{};
    // Invalid images must return an error, never wait on a loader dialog.
    // Restrict this change to the calling thread and restore the caller's mode.
    DWORD oldMode=0;
    const bool modeSet=SetThreadErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX,&oldMode)!=FALSE;
    const bool started=prepared && modeSet && copy.unchanged() && CreateProcessW(copy.path().c_str(),command.data(),nullptr,nullptr,TRUE,
        EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,copy.directory().c_str(),&startup.StartupInfo,&process);
    if(modeSet)SetThreadErrorMode(oldMode,nullptr);
    DeleteProcThreadAttributeList(attributes);
    if(!started)return false;
    Handle thread(process.hThread),launched(process.hProcess);FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(launched.get(),&created,&exited,&kernel,&user)){
        child.adopt(launched.release(),{});return false;
    }
    const uint64_t stamp=(uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
    HANDLE limited=nullptr;
    if(!DuplicateHandle(GetCurrentProcess(),launched.get(),GetCurrentProcess(),&limited,PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,0)){
        child.adopt(launched.release(),{});return false;
    }
    // Failure still transfers process ownership to the coordinator's reaper;
    // no post-launch identity failure can turn start() into an unbounded wait.
    return child.adopt(limited,{process.dwProcessId,stamp});
}
std::wstring credentialLocator(const TransactionId& id){
    bool nonzero=false;for(std::size_t i=0;i<8;++i)nonzero=nonzero || id[i]!=0;
    if(!nonzero)return {};
    std::wstring locator;constexpr wchar_t hex[]=L"0123456789abcdef";
    for(std::size_t i=0;i<8;++i){locator+=hex[id[i]>>4];locator+=hex[id[i]&15];}
    return locator;
}
std::wstring credentialPath(const std::wstring& locator){
    if(!locatorPlausible(locator))return {};
    wchar_t temp[32768]{};const auto length=GetTempPathW(32768,temp);
    if(!length || length>=32768)return {};
    return std::wstring(temp,temp+length)+L"ZzLoggTx-"+locator+L".cred";
}
bool writeCredentialFile(const CredentialData& data){
    const auto path=credentialPath(credentialLocator(data.transaction));if(path.empty())return false;
    const auto sddl=userSecurityDescriptor();if(sddl.empty())return false;
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))return false;
    SECURITY_ATTRIBUTES attributes{sizeof(attributes),descriptor,FALSE};
    Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,&attributes,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    LocalFree(descriptor);
    if(!file)return false;
    DWORD written=0;
    return WriteFile(file.get(),&data,sizeof(data),&written,nullptr) && written==sizeof(data);
}
bool readCredentialFile(const std::wstring& locator,CredentialData& data){
    const auto path=credentialPath(locator);if(path.empty())return false;
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,0,nullptr));
    if(!file)return false;
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(file.get(),&size) || size.QuadPart!=static_cast<LONGLONG>(sizeof(CredentialData)))return false;
    DWORD read=0;
    if(!ReadFile(file.get(),&data,sizeof(data),&read,nullptr) || read!=sizeof(data))return false;
    // The file must belong to the current user: an over-the-shoulder elevated
    // engine (different account) never adopts another user's credentials.
    PSID owner=nullptr;PSECURITY_DESCRIPTOR descriptor=nullptr;
    if(GetSecurityInfo(file.get(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,&owner,nullptr,nullptr,nullptr,&descriptor)!=ERROR_SUCCESS)return false;
    HANDLE rawToken=nullptr;bool owned=false;
    if(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&rawToken)) {
        Handle token(rawToken);DWORD sizeNeeded=0;
        GetTokenInformation(token.get(),TokenUser,nullptr,0,&sizeNeeded);
        if(sizeNeeded && sizeNeeded<=4096) {
            std::vector<BYTE> bytes(sizeNeeded);
            if(GetTokenInformation(token.get(),TokenUser,bytes.data(),sizeNeeded,&sizeNeeded))
                owned=EqualSid(owner,reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid)!=FALSE;
        }
    }
    LocalFree(descriptor);
    if(!owned || data.magic!=0x43555a5a || data.version!=1
        || credentialLocator(data.transaction)!=locator
        || std::all_of(data.token.begin(),data.token.end(),[](auto b){return b==0;})
        || !data.coordinatorPid || data.coordinatorPid>0xffffffffull || !data.coordinatorCreated)return false;
    // The issuing coordinator must be the live same-principal process with the
    // exact creation time; a recycled PID never validates.
    ProcessIdentity coordinator,self;
    const ProcessStamp stamp{static_cast<DWORD>(data.coordinatorPid),data.coordinatorCreated};
    return coordinator.open(stamp.pid) && coordinator.matches(stamp) && coordinator.alive()
        && self.open(GetCurrentProcessId()) && self.samePrincipal(coordinator);
}
bool deleteCredentialFile(const std::wstring& locator){
    const auto path=credentialPath(locator);
    return !path.empty() && DeleteFileW(path.c_str())!=FALSE;
}
}
