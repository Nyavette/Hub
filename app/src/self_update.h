#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <future>
#include <tlhelp32.h>
#include "repository.h"
#include "language.h"
#include "edition.h"

namespace self_update {
using namespace std;
using filesystem::path;
inline constexpr wstring_view option=L"--apply-hub-update ";
struct Handle {
 HANDLE value;
 explicit Handle(HANDLE h):value(h){}
 Handle(const Handle&)=delete;
 ~Handle(){if(value && value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
inline path image(HANDLE process){
 wchar_t name[32768];
 DWORD n=size(name);
 if(!QueryFullProcessImageNameW(process,0,name,&n))throw GetLastError();
 return name;
}
inline path staged(const path& target){return target.wstring()+L".update.exe";}
inline wstring eventName(DWORD pid){return L"Local\\Nyavette.Hub.Update."+to_wstring(pid);}

// The candidate runs in helper mode before it can replace the old image.
// Keep the original name intact until a single same-volume rename succeeds.
inline int apply(wstring_view args)try{
 auto pidText=args.substr(option.size());
 DWORD pid=stoul(wstring(pidText));
 if(to_wstring(pid)!=pidText)return 1;
 Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
 PROCESSENTRY32W entry{sizeof(entry)};
 if(!Process32FirstW(snapshot.value,&entry))return 1;
 while(entry.th32ProcessID!=GetCurrentProcessId())
  if(!Process32NextW(snapshot.value,&entry))return 1;
 if(entry.th32ParentProcessID!=pid)return 1;
 Handle parent(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
 Handle ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,eventName(pid).c_str()));
 auto target=image(parent.value),source=image(GetCurrentProcess());
 if(source!=staged(target) || github::installed(source)!=HUB_VERSION)return 1;
 // Pin the verified file while the parent still holds its read lock.
 Handle candidate(CreateFileW(source.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_DELETE,
                              nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(candidate.value==INVALID_HANDLE_VALUE)return 1;
 if(!SetEvent(ready.value) || WaitForSingleObject(parent.value,30000)!=WAIT_OBJECT_0)return 1;
 DWORD code=1;
 if(!GetExitCodeProcess(parent.value,&code) || code)return 1;
 // Reopen by identity so a substituted path cannot be installed.
 Handle rename(ReOpenFile(candidate.value,DELETE,FILE_SHARE_READ|FILE_SHARE_DELETE,0));
 if(rename.value==INVALID_HANDLE_VALUE)return 1;
 DWORD bytes=DWORD(target.native().size()*sizeof(wchar_t));
 vector<BYTE> buffer(sizeof(FILE_RENAME_INFO)+bytes);
 auto info=reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
 info->ReplaceIfExists=TRUE;
 info->FileNameLength=bytes;
 memcpy(info->FileName,target.c_str(),bytes);
 for(int i=0;i<30;i++){
  if(SetFileInformationByHandle(rename.value,FileRenameInfo,info,DWORD(buffer.size())))return 0;
  auto error=GetLastError();
  if(error!=ERROR_ACCESS_DENIED && error!=ERROR_SHARING_VIOLATION)break;
  Sleep(100);
 }
 return 1;
}catch(...){return 1;}

// Recheck the on-disk bytes and deny writes/deletion through CreateProcess,
// including when reusing a download left by a failed replacement.
inline wstring fileDigest(HANDLE file,unsigned long long expected){
 LARGE_INTEGER length{};
 if(!GetFileSizeEx(file,&length) || length.QuadPart!=expected || !expected || expected>128ull*1024*1024)return {};
 Handle mapping(CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr));
 auto data=static_cast<BYTE*>(MapViewOfFile(mapping.value,FILE_MAP_READ,0,0,0));
 if(!data)return {};
 BYTE digest[32];
 auto status=BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,data,ULONG(expected),digest,sizeof(digest));
 UnmapViewOfFile(data);
 if(status<0)return {};
 constexpr wchar_t hex[]=L"0123456789abcdef";
 wstring hash=L"sha256:";
 for(auto b:digest){hash+=hex[b>>4];hash+=hex[b&15];}
 return hash;
}
inline bool start(const path& source,const github::Release& r){
 Handle lock(CreateFileW(source.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(r.digest.empty() || fileDigest(lock.value,r.size)!=r.digest)return false;
 DWORD pid=GetCurrentProcessId();
 Handle ready(CreateEventW(nullptr,TRUE,FALSE,eventName(pid).c_str()));
 if(!ready.value || GetLastError()==ERROR_ALREADY_EXISTS)return false;
 wstring cmd=L"\""+source.wstring()+L"\" "+wstring(option)+to_wstring(pid);
 STARTUPINFOW si{sizeof(si)};
 PROCESS_INFORMATION pi{};
 if(!CreateProcessW(source.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return false;
 Handle process(pi.hProcess),thread(pi.hThread);
 HANDLE waits[]={ready.value,process.value};
 return WaitForMultipleObjects(2,waits,FALSE,5000)==WAIT_OBJECT_0;
}
struct Update {
 github::Control control;
 future<github::RepositoryInfo> pending;
 github::Release ready;
 wstring problem;
 void check(){
  if constexpr(edition::development)return;
  if(pending.valid())return;
  problem.clear();
  try{
   pending=async(launch::async,[this]{
    auto info=github::repositoryInfo(L"Nyavette/Hub",false);
    auto& r=info.release;
    if(!info.problem.empty() || control.cancel || !github::newer(r.version,HUB_VERSION)){
     info.release={};
     return info;
    }
    if(r.size>128ull*1024*1024)throw tr(L"更新檔過大",L"Update too large");
    auto source=staged(image(GetCurrentProcess()));
    if(github::installed(source)!=r.version)github::install(source,r,control,false);
    return info;
   });
  }catch(...){problem=tr(L"無法檢查更新",L"Check failed");}
 }
 void collect(){
  if(!pending.valid())return;
  try{
   auto info=pending.get();
   problem=move(info.problem);
   if(!info.release.version.empty())ready=move(info.release);
  }catch(...){problem=tr(L"更新失敗",L"Update failed");}
 }
 void finish()noexcept{
  if constexpr(edition::development)return;
  try{
   collect();
   auto& r=ready;
   if(r.version.empty())return;
   auto source=staged(image(GetCurrentProcess()));
   if(!start(source,r) && github::installed(source)==r.version)DeleteFileW(source.c_str());
  }catch(...){ /* Offline or unwritable: keep this build and retry next launch. */ }
 }
};
}
