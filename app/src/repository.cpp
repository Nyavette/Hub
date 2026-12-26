#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <restartmanager.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <string_view>
#include <set>
#include <algorithm>
#include <sstream>
#include <ctime>
#include "repository.h"
#include "language.h"
#include "edition.h"

namespace github {
using namespace std;
using filesystem::path;
static path root(){
 PWSTR dir=nullptr;
 if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&dir)))return {};
 path base(dir);
 CoTaskMemFree(dir);
 return base/L"Nyavette"/edition::folder;
}
static bool validId(wstring_view id){
 constexpr wstring_view owner=L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-";
 constexpr wstring_view repo=L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
 auto slash=id.find(L'/');
 if(!slash || slash>39 || id.substr(0,slash).find_first_not_of(owner)!=wstring_view::npos)return false;
 auto name=id.substr(slash+1);
 return !name.empty() && name.size()<=100 && !name.ends_with(L'.') && !name.ends_with(L".git") &&
        name.find_first_not_of(repo)==wstring_view::npos;
}
path location(const wstring& id){
 auto base=root();
 if(base.empty() || !validId(id))return {};
 auto slash=id.find(L'/');
 auto owner=id.substr(0,slash),name=id.substr(slash+1);
 auto exe=base/(L"gh-"+owner)/(L"repo-"+name)/L"app.exe";
 if(!_wcsicmp(owner.c_str(),L"Nyavette") && GetFileAttributesW(exe.c_str())==INVALID_FILE_ATTRIBUTES){
  auto legacy=base/name/(name+L".exe");
  if(!installed(legacy).empty())return legacy;
 }
 return exe;
}
vector<wstring> installedRepositories(){
 vector<wstring> ids;
 auto base=root();
 if(base.empty())return ids;
 error_code ec;
 for(auto& entry:filesystem::directory_iterator(base,ec)){
  if(!entry.is_directory(ec))continue;
  auto dir=entry.path().filename().wstring();
  if(!dir.starts_with(L"gh-"))continue;
  for(auto& repo:filesystem::directory_iterator(entry.path(),ec)){
   auto folder=repo.path().filename().wstring();
   if(!folder.starts_with(L"repo-"))continue;
   auto id=dir.substr(3)+L"/"+folder.substr(5);
   if(validId(id) && !installed(repo.path()/L"app.exe").empty())ids.push_back(move(id));
  }
 }
 return ids;
}

static auto parts(wstring_view s){
 // Compare significant digit counts first, so even long components cannot overflow.
 vector<pair<size_t,wstring_view>> result;
 for(;;){
  auto dot=s.find(L'.');
  auto n=s.substr(0,dot);
  if(n.empty() || n.find_first_not_of(L"0123456789")!=wstring_view::npos)
   throw tr(L"版本格式錯誤",L"Invalid version format");
  while(n.starts_with(L'0'))n.remove_prefix(1);
  result.emplace_back(n.size(),n);
  if(dot==wstring_view::npos)break;
  s.remove_prefix(dot+1);
 }
 while(!result.empty() && !result.back().first)result.pop_back();
 return result;
}
bool newer(const wstring& latest,const wstring& local){
 return !latest.empty() && (local.empty() || parts(latest)>parts(local));
}
// Store the tag on the file so replacing the executable commits both together.
wstring installed(const path& exe){
 if(exe.empty())return {};
 wifstream file(path(exe.wstring()+L":HubVersion"));
 wstring v;
 if(file>>v){
  try{parts(v);return v;}catch(...){}
 }
 return {};
}
struct Internet {
 HINTERNET h;
 Internet(HINTERNET handle):h(handle){if(!h)throw tr(L"無法連線到 GitHub",L"Cannot connect to GitHub");}
 ~Internet(){WinHttpCloseHandle(h);}
 Internet(const Internet&)=delete;
};
static void checkpoint(Control* c){
 if(!c)return;
 while(c->paused && !c->waiting && !c->cancel)Sleep(80);
 if(c->cancel)throw tr(L"已取消下載",L"Download canceled");
}
struct Session:Internet {
 Session():Internet(WinHttpOpen(L"NyavetteHub/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)){
  WinHttpSetTimeouts(h,8000,8000,10000,15000);
 }
};
static Session& http(){static Session session;return session;}
static constexpr wchar_t apiHost[]=L"api.github.com";
static atomic<time_t> apiReset{0};
static wstring quotaMessage(time_t reset){
 tm local{};
 wchar_t when[16]{};
 if(reset<=time(nullptr) || localtime_s(&local,&reset) || !wcsftime(when,size(when),L"%H:%M:%S",&local))
  return tr(L"GitHub 查詢已達上限，請稍後再試",L"GitHub rate limit reached. Try again later.");
 return wstring(tr(L"GitHub 查詢已達上限，",L"GitHub rate limit. Retry after "))+when+tr(L" 後再試",L".");
}
static void receive(const wchar_t* host,const wstring& url,unsigned long long limit,Control* c,auto write){
 const bool api=wstring_view(host)==apiHost;
 if(api){
  auto reset=apiReset.load();
  if(reset>time(nullptr))throw quotaMessage(reset);
 }
 Internet server(WinHttpConnect(http().h,host,443,0));
 Internet req(WinHttpOpenRequest(server.h,L"GET",url.c_str(),nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH));
 if(!WinHttpSendRequest(req.h,nullptr,0,nullptr,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr))
  throw tr(L"連線失敗，請檢查網路",L"Check your internet connection");
 DWORD code=0,len=sizeof(code);
 if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&len,nullptr))
  throw tr(L"無法讀取 GitHub 回應",L"Could not read GitHub response");
 if(api && (code==403 || code==429)){
  auto header=[&](const wchar_t* name){
   wchar_t value[32]{};
   DWORD bytes=sizeof(value);
   return WinHttpQueryHeaders(req.h,WINHTTP_QUERY_CUSTOM,name,value,&bytes,nullptr)?wstring(value):wstring();
  };
  if(header(L"X-RateLimit-Remaining")==L"0"){
   auto reset=_wtoi64(header(L"X-RateLimit-Reset").c_str());
   if(reset>time(nullptr) && reset<=time(nullptr)+86400)apiReset=reset;
   throw quotaMessage(apiReset.load());
  }
  if(code==429)throw quotaMessage(0);
 }
 if(code!=200)
  throw wstring(tr(L"GitHub 回應錯誤 ",L"GitHub error "))+to_wstring(code);
 unsigned long long total=0;
 char buf[65536];
 for(;;){
  checkpoint(c);
  DWORD n=0;
  if(!WinHttpReadData(req.h,buf,sizeof(buf),&n))throw tr(L"下載中斷",L"Download interrupted");
  if(!n)break;
  total+=n;
  if(total>limit)throw tr(L"檔案大小異常",L"Unexpected file size");
  write(buf,n);
  if(c)c->progress=int(total*99/limit);
 }
 if(c && total!=limit)throw tr(L"下載檔案不完整",L"Incomplete download");
}
static string get(const wchar_t* host,const wstring& url,unsigned limit){
 string data;
 receive(host,url,limit,nullptr,[&](char* buf,DWORD n){data.append(buf,n);});
 return data;
}
wstring repositoryId(wstring url){
 constexpr wchar_t prefix[]=L"https://github.com/";
 if(_wcsnicmp(url.c_str(),prefix,size(prefix)-1))return {};
 auto id=url.substr(size(prefix)-1);
 if(id.ends_with(L'/'))id.pop_back();
 if(id.ends_with(L".git"))id.resize(id.size()-4);
 return validId(id)?id:L"";
}
static wstring lower(wstring value){
 for(auto& ch:value)if(ch>=L'A' && ch<=L'Z')ch+=L'a'-L'A';
 return value;
}
using namespace winrt::Windows::Data::Json;
static void readRelease(const wstring& id,const JsonObject& json,Release& result){
 Release r;
 result.tag=r.tag=json.GetNamedString(L"tag_name").c_str();
 r.version=r.tag.substr(r.tag.starts_with(L"v") || r.tag.starts_with(L"V") ? 1:0);
 parts(r.version);
 auto expected=lower(id.substr(id.find(L'/')+1))+L".exe";
 JsonObject selected{nullptr};
 for(auto item:json.GetNamedArray(L"assets")){
  auto asset=item.GetObject();
  if(lower(asset.GetNamedString(L"name").c_str())!=expected)continue;
  if(selected)throw tr(L"同名執行檔不只一個",L"Duplicate executable");
  selected=asset;
 }
 if(!selected)throw wstring(tr(L"找不到發布檔案 ",L"Missing release asset "))+expected;
 r.asset=selected.GetNamedString(L"name").c_str();
 r.download=L"/"+id+L"/releases/download/"+r.tag+L"/"+r.asset;
 auto url=selected.GetNamedString(L"browser_download_url");
 auto expectedUrl=L"https://github.com"+r.download;
 if(url.size()!=expectedUrl.size() || _wcsicmp(url.c_str(),expectedUrl.c_str()))
  throw tr(L"下載位置不符",L"Release URL mismatch");
 double size=selected.GetNamedNumber(L"size");
 if(selected.HasKey(L"digest") && selected.GetNamedValue(L"digest").ValueType()==JsonValueType::String)
  r.digest=selected.GetNamedString(L"digest").c_str();
 if(!(size>0 && size<0x1p53 && size==uint64_t(size)) || !r.digest.starts_with(L"sha256:") ||
    r.digest.size()!=71 || r.digest.find_first_not_of(L"0123456789abcdef",7)!=wstring::npos)
  throw tr(L"檔案大小無效或缺少 SHA-256 驗證資訊",L"Invalid size or missing SHA-256");
 r.size=uint64_t(size);
 result=std::move(r);
}
const wstring& LocalizedText::current() const{
 if(zh.empty())return en;
 if(en.empty())return zh;
 return currentLanguage==Language::English?en:zh;
}
static LocalizedText localized(const JsonObject& manifest,const wchar_t* key){
 if(!manifest.HasKey(key) || manifest.GetNamedValue(key).ValueType()!=JsonValueType::Object)return {};
 auto text=manifest.GetNamedObject(key);
 auto read=[&](const wchar_t* locale)->wstring{
  if(!text.HasKey(locale) || text.GetNamedValue(locale).ValueType()!=JsonValueType::String)return {};
  return text.GetNamedString(locale).c_str();
 };
 return {read(L"zh-TW"),read(L"en-US")};
}
static Channel readChannel(const JsonObject& manifest){
 if(!manifest.HasKey(L"channel") || manifest.GetNamedValue(L"channel").ValueType()!=JsonValueType::String)return Channel::Beta;
 auto value=manifest.GetNamedString(L"channel");
 if(value.size()==3 && !_wcsicmp(value.c_str(),L"Dev"))return Channel::Dev;
 if(value.size()==6 && !_wcsicmp(value.c_str(),L"Stable"))return Channel::Stable;
 return Channel::Beta;
}
static bool relativeIcon(const wstring& file){
 if(file.empty() || file.size()>512 || file.front()==L'/' || file.back()==L'/')return false;
 if(file.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_./-")!=wstring::npos)return false;
 wistringstream path(file);
 wstring part;
 while(getline(path,part,L'/'))if(part.empty() || part==L"." || part==L"..")return false;
 return true;
}
RepositoryInfo repositoryInfo(const wstring& id,bool details){
 using namespace winrt::Windows::Data::Json;
 if(!validId(id))throw L"Invalid repository";
 winrt::init_apartment();
 struct Cleanup{~Cleanup(){winrt::uninit_apartment();}} cleanup;
 RepositoryInfo info;
 const auto base=L"/"+id+L"/HEAD/app/";
 if(details)try{
  auto manifest=JsonObject::Parse(winrt::to_hstring(get(L"raw.githubusercontent.com",base+L"hub.json",65536)));
  info.channel=readChannel(manifest);
  info.name=localized(manifest,L"name");
  info.description=localized(manifest,L"description");
  wstring file=manifest.GetNamedString(L"icon",L"").c_str();
  if(relativeIcon(file))info.icon=get(L"raw.githubusercontent.com",base+file,2097152);
  info.loaded=true;
 }catch(...){ /* Retry missing metadata on the next check. */ }
 try{
  auto data=get(apiHost,L"/repos/"+id+L"/releases/latest",2097152);
  readRelease(id,JsonObject::Parse(winrt::to_hstring(data)),info.release);
 }catch(const wchar_t* error){info.problem=error;}
 catch(const wstring& error){
  info.problem=error.ends_with(L" 404")?tr(L"尚未發布正式版本",L"No published release"):error;
 }catch(...){info.problem=tr(L"無法讀取版本",L"Could not read release");}
 return info;
}
static vector<RM_UNIQUE_PROCESS> instances(Running& tools){
 vector<RM_UNIQUE_PROCESS> result;
 if(tools.empty())return result;
 set<wstring> names;
 for(auto& [exe,active]:tools)names.insert(lower(exe.filename()));
 HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
 if(snapshot==INVALID_HANDLE_VALUE)return result;
 PROCESSENTRY32W p{sizeof(p)};
 DWORD session=0;
 ProcessIdToSessionId(GetCurrentProcessId(),&session);
 for(BOOL ok=Process32FirstW(snapshot,&p);ok;ok=Process32NextW(snapshot,&p)){
  DWORD other=0;
  if(p.th32ProcessID==GetCurrentProcessId() || !names.contains(lower(p.szExeFile)) ||
     !ProcessIdToSessionId(p.th32ProcessID,&other) || session!=other)continue;
  HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,p.th32ProcessID);
  if(!process)continue;
  wchar_t file[32768];DWORD length=size(file);
  RM_UNIQUE_PROCESS app{p.th32ProcessID};
  FILETIME end,kernel,user;
  if(QueryFullProcessImageNameW(process,0,file,&length) && GetProcessTimes(process,&app.ProcessStartTime,&end,&kernel,&user))
   for(auto& [exe,active]:tools)if(!_wcsicmp(file,exe.c_str())){
    active=true;
    result.push_back(app);
    break;
   }
  CloseHandle(process);
 }
 CloseHandle(snapshot);
 return result;
}
void scan(Running& tools){instances(tools);}
static vector<RM_UNIQUE_PROCESS> instances(const path& exe){
 Running tools{{exe,false}};
 return instances(tools);
}
bool running(const path& exe){return !instances(exe).empty();}
static bool requestExit(vector<RM_UNIQUE_PROCESS>& apps){
 DWORD session=0;
 wchar_t key[CCH_RM_SESSION_KEY+1]{};
 if(RmStartSession(&session,0,key)!=ERROR_SUCCESS)return false;
 bool closed=RmRegisterResources(session,0,nullptr,UINT(apps.size()),apps.data(),0,nullptr)==ERROR_SUCCESS &&
             RmShutdown(session,0,nullptr)==ERROR_SUCCESS;
 RmEndSession(session);
 return closed;
}
// Manual Stop only. Updates must never force an application to quit.
static bool stopInstance(HANDLE process,const RM_UNIQUE_PROCESS& app,bool capture){
 FILETIME created,end,kernel,user;
 if(!GetProcessTimes(process,&created,&end,&kernel,&user) ||
    CompareFileTime(&created,&app.ProcessStartTime)!=0)return false;
 struct Windows { DWORD pid; vector<HWND> list; } windows{app.dwProcessId};
 if(!EnumWindows([](HWND hwnd,LPARAM data)->BOOL{
  auto& windows=*reinterpret_cast<Windows*>(data);
  DWORD pid=0;
  GetWindowThreadProcessId(hwnd,&pid);
  if(pid==windows.pid)windows.list.push_back(hwnd);
  return TRUE;
 },reinterpret_cast<LPARAM>(&windows)))return false;
 // Give hidden tray windows a chance to save, with one deadline per process.
 auto deadline=GetTickCount64()+2000;
 vector<HWND> accepted;
 bool veto=false;
 for(UINT message:{WM_QUERYENDSESSION,WM_ENDSESSION}){
  for(HWND hwnd:message==WM_QUERYENDSESSION?windows.list:accepted){
   DWORD pid=0;
   GetWindowThreadProcessId(hwnd,&pid);
   if(pid!=app.dwProcessId)continue;
   if(WaitForSingleObject(process,0)==WAIT_OBJECT_0)return true;
   auto now=GetTickCount64();
   DWORD_PTR reply=0;
   if(now>=deadline || !SendMessageTimeoutW(hwnd,message,message==WM_ENDSESSION && !veto,
       ENDSESSION_CLOSEAPP,SMTO_ABORTIFHUNG|SMTO_BLOCK,DWORD(deadline-now),&reply))continue;
   if(message==WM_QUERYENDSESSION){
    accepted.push_back(hwnd);
    if(!reply){veto=true;break;}
   }
  }
 }
 if(veto)return false;
 auto now=GetTickCount64();
 // Capture ignores WM_QUIT in its main loop. Once the synchronous save
 // handlers have returned, waiting longer cannot make that loop exit.
 DWORD grace=!capture && now<deadline?DWORD(deadline-now):0;
 if(WaitForSingleObject(process,grace)==WAIT_OBJECT_0)return true;
 // A tray application may remove its icon but leave its message loop running.
 TerminateProcess(process,1);
 return WaitForSingleObject(process,1000)==WAIT_OBJECT_0;
}
bool stop(const path& exe){
 for(auto& app:instances(exe)){
  HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE|PROCESS_TERMINATE,
                             FALSE,app.dwProcessId);
  if(!process)continue;
  stopInstance(process,app,exe==location(L"Nyavette/Capture"));
  CloseHandle(process);
 }
 return !running(exe);
}
static bool waitForExit(const path& exe,Control& c,bool closeRunning){
 auto apps=instances(exe);
 if(apps.empty())return false;
 checkpoint(&c);
 // Capture can lose its tray icon without exiting on Restart Manager shutdown.
 bool reopen=closeRunning && exe!=location(L"Nyavette/Capture") && requestExit(apps);
 c.waiting=true;
 while(running(exe)){
  checkpoint(&c);
  if(c.stopRequested){
   if(c.cancel)checkpoint(&c);
   if(!stop(exe))throw tr(L"無法結束，請從工具內退出",L"Please exit from the app");
   reopen=true;
   break;
  }
  Sleep(100);
 }
 checkpoint(&c);
 return reopen;
}
bool install(const path& exe,const Release& r,Control& c,bool closeRunning){
 if(exe.empty())throw tr(L"找不到安裝目錄",L"Installation folder not found");
 if(!r.size || r.download.empty())throw tr(L"沒有可安裝的版本",L"No installable release");
 filesystem::create_directories(exe.parent_path());
 GUID nonce{};
 wchar_t suffix[40];
 if(FAILED(CoCreateGuid(&nonce)) || !StringFromGUID2(nonce,suffix,40))throw L"Temporary name unavailable";
 path tmp=exe.wstring()+L"."+suffix+L".tmp";
 try{
  ofstream out(tmp,ios::binary);
  if(!out)throw tr(L"無法寫入檔案",L"Could not write file");
  struct Hash{
   BCRYPT_HASH_HANDLE h{};
   ~Hash(){if(h)BCryptDestroyHash(h);}
  } sha;
  auto error=tr(L"檔案驗證失敗",L"File verification failed");
  if(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&sha.h,nullptr,0,nullptr,0,0)<0)throw error;
  string header;
  receive(L"github.com",r.download,r.size,&c,[&](char* buf,DWORD n){
   header.append(buf,min<size_t>(2-header.size(),n));
   if(!out.write(buf,n))throw tr(L"無法寫入檔案",L"Could not write file");
   if(BCryptHashData(sha.h,(BYTE*)buf,n,0)<0)throw error;
  });
  out.close();
  if(!out)throw tr(L"無法寫入檔案",L"Could not write file");
  BYTE hash[32];
  if(header!="MZ" || BCryptFinishHash(sha.h,hash,sizeof(hash),0)<0)throw error;
  wstring digest=L"sha256:";
  constexpr wchar_t hex[]=L"0123456789abcdef";
  for(auto b:hash){digest+=hex[b>>4];digest+=hex[b&15];}
  if(digest!=r.digest)throw error;
  ofstream zone(path(tmp.wstring()+L":Zone.Identifier"),ios::binary);
  zone<<"[ZoneTransfer]\r\nZoneId=3\r\n";
  zone.close();
  if(!zone)throw tr(L"無法保存下載來源",L"Could not save download origin");
  wofstream version(path(tmp.wstring()+L":HubVersion"));
  version<<r.version;
  version.close();
  if(!version || installed(tmp)!=r.version)throw tr(L"無法儲存版本",L"Could not save version");
  checkpoint(&c);
  auto local=installed(exe);
  if(local.empty() && filesystem::exists(exe))throw tr(L"目的地已有其他檔案",L"Destination already occupied");
  if(!newer(r.version,local))throw tr(L"已是最新版本",L"Up to date");
  bool reopen=waitForExit(exe,c,closeRunning);
  checkpoint(&c);
  if(installed(exe)!=local)throw tr(L"版本已變更，請重新檢查",L"Version changed, check again");
  if(!MoveFileExW(tmp.c_str(),exe.c_str(),(local.empty()?0:MOVEFILE_REPLACE_EXISTING)|MOVEFILE_WRITE_THROUGH))
   throw tr(L"無法安裝，請先關閉程式",L"Close the app before installing");
  return reopen;
 }catch(...){DeleteFileW(tmp.c_str());throw;}
}
// Primary token of the desktop shell, or null when the shell is missing or elevated itself.
static HANDLE standardShellToken(){
 DWORD pid=0;
 GetWindowThreadProcessId(GetShellWindow(),&pid);
 HANDLE shell=pid?OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid):nullptr;
 if(!shell)return nullptr;
 HANDLE token=nullptr,primary=nullptr;
 TOKEN_ELEVATION elevation{};
 DWORD size=0;
 if(OpenProcessToken(shell,TOKEN_QUERY|TOKEN_DUPLICATE,&token)){
  if(GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size) && !elevation.TokenIsElevated &&
     !DuplicateTokenEx(token,TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_ASSIGN_PRIMARY|TOKEN_ADJUST_DEFAULT|TOKEN_ADJUST_SESSIONID,
                       nullptr,SecurityImpersonation,TokenPrimary,&primary))primary=nullptr;
  CloseHandle(token);
 }
 CloseHandle(shell);
 return primary;
}
// Folder receives WM_COPYDATA from desktop apps. Never start it above their integrity level.
static bool launchFolder(const path& exe,wstring& command,const path& dir,STARTUPINFOW& startup,PROCESS_INFORMATION& process){
 TOKEN_ELEVATION elevation{};
 TOKEN_ELEVATION_TYPE type{};
 DWORD size=0;
 auto token=GetCurrentProcessToken();
 if(!GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size) ||
    !GetTokenInformation(token,TokenElevationType,&type,sizeof(type),&size))return false;
 if(elevation.TokenIsElevated){
  if(HANDLE shell=standardShellToken()){
   bool ok=CreateProcessWithTokenW(shell,0,exe.c_str(),command.data(),0,nullptr,dir.c_str(),&startup,&process);
   CloseHandle(shell);
   return ok;
  }
  // Without UAC or as the built-in Administrator, desktop apps are elevated too, so no lower level exists.
  if(type!=TokenElevationTypeDefault)return false;
 }
 return CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,dir.c_str(),&startup,&process);
}
void launch(HWND owner,const path& exe){
 auto dir=exe.parent_path();
 wstring command=L"\""+exe.wstring()+L"\"";
 STARTUPINFOW startup{sizeof(startup)};
 PROCESS_INFORMATION process{};
 const bool folder=!exe.empty() && !_wcsicmp(exe.c_str(),location(L"Nyavette/Folder").c_str());
 if(folder ? launchFolder(exe,command,dir,startup,process)
           : CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,dir.c_str(),&startup,&process)){
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return;
 }
 if(folder)throw tr(L"無法以一般權限啟動 Folder",L"Could not start Folder as a standard user");
 if(GetLastError()!=ERROR_ELEVATION_REQUIRED)throw tr(L"啟動失敗",L"Launch failed");
 SHELLEXECUTEINFOW info{sizeof(info)};
 info.hwnd=owner;
 info.lpVerb=L"open";
 info.lpFile=exe.c_str();
 info.lpDirectory=dir.c_str();
 info.nShow=SW_SHOWNORMAL;
 info.fMask=SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
 HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 BOOL launched=ShellExecuteExW(&info);
 DWORD error=GetLastError();
 if(SUCCEEDED(com))CoUninitialize();
 if(!launched)throw error==ERROR_CANCELLED?tr(L"已取消啟動",L"Launch canceled"):tr(L"啟動失敗",L"Launch failed");
}
}
