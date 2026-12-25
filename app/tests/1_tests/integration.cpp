#include "../../src/main.cpp"
#include "../../src/repository.cpp"
#include <cassert>
#include <iostream>
using namespace github;
#define CASE(id) if(name==#id && (matched=true))

int main(int argc,char** argv){
 if(argc==3 && string(argv[1])=="--apply-hub-update")
  return self_update::apply(wstring(self_update::option)+to_wstring(stoul(argv[2])));
 if(argc==2 && string(argv[1])=="prepare-update"){
  auto source=self_update::staged(self_update::image(GetCurrentProcess()));
  Release r;
  r.size=filesystem::file_size(source);
  self_update::Handle lock(CreateFileW(source.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
  r.digest=L"sha256:invalid";
  assert(!self_update::start(source,r));
  r.digest=self_update::fileDigest(lock.value,r.size);
  return self_update::start(source,r)?0:1;
 }
 if(argc==2 && string(argv[1])=="dummy"){
  WNDCLASSW cls{};cls.lpszClassName=L"Dummy";cls.hInstance=GetModuleHandle(nullptr);cls.lpfnWndProc=[](HWND w,UINT m,WPARAM p,LPARAM l)->LRESULT{if(m==WM_ENDSESSION && p)PostQuitMessage(0);return DefWindowProcW(w,m,p,l);}; RegisterClassW(&cls);HWND h=CreateWindowW(L"Dummy",L"Test",WS_POPUP,0,0,1,1,nullptr,nullptr,cls.hInstance,nullptr);
  SetTimer(h,1,20000,nullptr);
  MSG m;
  while(IsWindow(h)&&GetMessage(&m,nullptr,0,0)>0){if(m.message==WM_TIMER)break;DispatchMessage(&m);}
  return 0;
 }
 if(argc!=2)return 99;
 currentLanguage=Language::English;
 winrt::init_apartment(winrt::apartment_type::single_threaded);
 string name=argv[1];
 bool matched=false;
 auto file=filesystem::temp_directory_path()/to_wstring(GetCurrentProcessId())/L"Test.exe";
 try{
 CASE(self_update_exit){
  auto target=file.parent_path()/L"My Hub.exe";
  filesystem::create_directories(target.parent_path());
  auto source=self_update::staged(target);
  filesystem::copy_file(self_update::image(GetCurrentProcess()),target);
  filesystem::copy_file(target,source);
  wofstream(source.wstring()+L":HubVersion")<<HUB_VERSION;
  auto run=[&]{
   wstring cmd=L"\""+target.wstring()+L"\" prepare-update";
   PROCESS_INFORMATION pi{};STARTUPINFOW si{sizeof(si)};
   assert(CreateProcessW(target.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
   self_update::Handle process(pi.hProcess),thread(pi.hThread);
   DWORD code=1;
   assert(WaitForSingleObject(pi.hProcess,10000)==WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess,&code) && !code);
   for(int i=0;i<120 && github::running(source);i++)Sleep(50);
   assert(!github::running(source));
  };
  {
   self_update::Handle lock(CreateFileW(target.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
   assert(lock.value!=INVALID_HANDLE_VALUE);
   run();
   assert(installed(target).empty() && filesystem::exists(source));
  }
  run();
  assert(installed(target)==HUB_VERSION && !filesystem::exists(source));
  filesystem::remove(target);
  filesystem::remove(target.parent_path());
 }
 CASE(hub_release_download){
  auto r=async(launch::async,repositoryInfo,L"Nyavette/Hub",false).get().release;
  assert(r.asset==L"Hub.exe" && !r.version.empty());
  Control control;
  github::install(file,r,control,false);
  {
   self_update::Handle lock(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
   assert(self_update::fileDigest(lock.value,r.size)==r.digest && installed(file)==r.version);
  }
  filesystem::remove(file);
  filesystem::remove(file.parent_path());
 }
 CASE(download_update_digest){
 auto a=async(launch::async,repositoryInfo,L"Nyavette/Capture",true).get();
 auto b=async(launch::async,repositoryInfo,L"Nyavette/Capture",false).get();
 wcerr<<a.problem<<L" "<<a.release.asset<<L" "<<a.release.size<<L" icon "<<a.icon.size()<<endl;
 assert(a.release.asset==L"Capture.exe" && b.release.size==a.release.size && b.icon.empty() && !b.loaded);
 Control c;
 install(file,a.release,c,false);
 assert(installed(file)==a.release.version);
 wofstream(file.wstring()+L":HubVersion")<<L"0";
 install(file,b.release,c,false);
 assert(installed(file)==a.release.version);
 b.release.digest[8]='X';
 bool rejected=false;
 try{install(file,b.release,c,false);}catch(const wchar_t* e){rejected=wstring(e)==L"File verification failed";}
 assert(rejected && installed(file)==a.release.version);
 }
 auto withRunningTool=[&](const filesystem::path& dummy,auto action){
  assert(filesystem::create_directories(dummy.parent_path()));
 filesystem::copy_file(L"HubIntegration.exe",dummy);
 wstring cmd=L"\""+dummy.wstring()+L"\" dummy";
 PROCESS_INFORMATION pi{};STARTUPINFOW si{sizeof(si)};
 assert(CreateProcessW(dummy.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
 Sleep(500);assert(github::running(dummy));
  action();
 assert(WaitForSingleObject(pi.hProcess,3000)==WAIT_OBJECT_0);
 CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
  filesystem::remove(dummy);
  filesystem::remove(dummy.parent_path());
 };
 auto checkUpdate=[&](bool requestStop){
  auto dummy=file.parent_path()/L"Dummy.exe";
  withRunningTool(dummy,[&]{
  Control c;
  auto result=async(launch::async,[&]{return github::waitForExit(dummy,c,false);});
  for(int i=0;i<100 && !c.waiting;i++)Sleep(10);
  assert(c.waiting && github::running(dummy));
  if(requestStop){
   c.stopRequested=true;
   assert(result.get());
  }else{
   c.cancel=true;
   bool canceled=false;
   try{result.get();}catch(const wchar_t* e){canceled=wstring(e)==L"Download canceled";}
   assert(canceled && github::running(dummy));
   assert(github::stop(dummy));
  }
  });
 };
 CASE(update_stop) checkUpdate(true);
 CASE(update_cancel) checkUpdate(false);
 if(name=="settings" || name=="buttons" || name=="idle" || name=="check_updates" || name=="launch_responsive" || name=="install_responsive"){
 wnd=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,1000,700,nullptr,nullptr,nullptr,nullptr);
 D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf());
 DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),(IUnknown**)dw.GetAddressOf());
 factory->CreateHwndRenderTarget(RenderTargetProperties(),HwndRenderTargetProperties(wnd,SizeU(1000,700)),&rt);
 assert(rt);
 rt->CreateSolidColorBrush(ColorF(0u),&brush);
 auto id=L"Test/HubCheck"+to_wstring(GetCurrentProcessId());
 auto tool=make_shared<App>(id);
 CASE(settings){
 static_assert(!edition::development);
 currentLanguage=Language::TraditionalChinese;
 assert(wstring_view(windowTitle())==L"喵薇特 - " HUB_VERSION);
 currentLanguage=Language::English;
 assert(wstring_view(windowTitle())==L"Nyavette Hub - " HUB_VERSION);
 assert(wstring_view(settingsKey)==L"Software\\Nyavette\\Hub");
 assert(!App(L"Nyavette/Folder").installOnly());
 rt->BeginDraw();drawDetails(tool,500,200,400,700);rt->EndDraw();
 hits.back().click();assert(App(id).automatic);
 hits.back().click();assert(!App(id).automatic);
 RegDeleteKeyValueW(HKEY_CURRENT_USER,settingsKey,id.c_str());
 }
 tool->check=false;
 CASE(install_responsive){
  apps={tool};
  tool->version=L"1";
  tool->info.release.version=L"2";
  tool->info.release.size=1;
  updateState(*tool);
  static promise<DWORD> scanStarted,installStarted;
  static promise<void> resumeScan,resumeInstall;
  rescan([](github::Running&){
   scanStarted.set_value(GetCurrentThreadId());
   assert(resumeScan.get_future().wait_for(chrono::seconds(5))==future_status::ready);
  });
  assert(scanStarted.get_future().get()!=GetCurrentThreadId());
  startDownload(*tool,true,[](const filesystem::path&,const Release&,Control&,bool){
   installStarted.set_value(GetCurrentThreadId());
   assert(resumeInstall.get_future().wait_for(chrono::seconds(5))==future_status::ready);
   return false;
  });
  assert(installStarted.get_future().get()!=GetCurrentThreadId());
  for(int i=0;i<5;++i)proc(wnd,WM_TIMER,1,0);
  assert(tool->state==Transfer && scanning.valid());
  resumeInstall.set_value();
  tool->download.wait();
  pollLibrary();
  assert(tool->state==Ready && tool->version==L"2");
  resumeScan.set_value();
  scanning.wait();
  pollScan();
  assert(tool->state==Ready && tool->version==L"2");
 }
 CASE(launch_responsive){
  apps={tool};
  assert(filesystem::create_directories(tool->exe.parent_path()));
  ofstream(tool->exe)<<"test";
  wofstream(tool->exe.wstring()+L":HubVersion")<<L"1";
  tool->version=L"1";
  tool->info.release.version=L"2";
  tool->info.release.size=1;
  updateState(*tool);
  static promise<DWORD> started;
  static promise<void> resume;
  launchApp(*tool,[](HWND,const filesystem::path&){
   started.set_value(GetCurrentThreadId());
   assert(resume.get_future().wait_for(chrono::seconds(5))==future_status::ready);
   throw L"Launch canceled";
  });
  assert(started.get_future().get()!=GetCurrentThreadId());
  launchApp(*tool);
  startDownload(*tool,true);
  for(int i=0;i<5;++i)proc(wnd,WM_TIMER,1,0);
  assert(tool->launching.valid() && !tool->download.valid());
  resume.set_value();
  tool->launching.wait();
  pollLibrary();
  assert(!tool->launching.valid() && note==L"Launch canceled" && tool->state==Update);
  filesystem::remove(tool->exe);
  filesystem::remove(tool->exe.parent_path());
 }
 CASE(check_updates){
  edit=CreateWindowW(L"EDIT",L"no match",WS_CHILD,0,0,100,24,wnd,nullptr,nullptr,nullptr);
  auto absent=make_shared<App>(id+L"Other");
  absent->check=false;
  tool->version=L"1";
  apps={tool,absent};
  promise<RepositoryInfo> result;
  hubUpdate.pending=result.get_future();
  proc(wnd,WM_TIMER,3,0);
  assert(tool->check && !absent->check && !manualCheck);
  tool->check=false;
  draw();
  proc(wnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(370,42));
  assert(manualCheck && tool->check && absent->check);
  tool->check=false;
  draw();
  proc(wnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(370,42));
  assert(!tool->check);
  result.set_value({});
  pollUpdates();
  assert(manualCheck);
  absent->check=false;
  tool->info.release.version=L"2";
  pollUpdates();
  assert(!manualCheck && note.find(L"Tool updates 1")!=wstring::npos);
 }
 CASE(buttons){
  auto click=[&](int x,int y){
   hits.clear();
   rt->BeginDraw();
   drawDetails(tool,500,200,400,700);
   rt->EndDraw();
   proc(wnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
  };
  tool->state=Update;
  tool->version=L"1";
  tool->info.release.size=1;
  tool->running=true;
  withRunningTool(tool->exe,[&]{
   click(800,294);
   assert(tool->stopping.valid());
   tool->stopping.wait();
   apps={tool};
   pollLibrary();
   assert(!tool->stopping.valid() && !tool->running && note.empty());
   assert(!github::running(tool->exe));
  });
  tool->state=Transfer;
  tool->transfer.waiting=true;
  click(620,342);
  assert(tool->transfer.stopRequested && !tool->transfer.cancel);
  tool->transfer.stopRequested=false;
  click(820,342);
  assert(tool->transfer.cancel && !tool->transfer.stopRequested);
 }
 CASE(idle){
  apps.push_back(tool);
  ValidateRect(wnd,nullptr);
  for(int i=0;i<12;i++)proc(wnd,WM_TIMER,1,0);
  assert(!GetUpdateRect(wnd,nullptr,FALSE));
 }
 }
 }catch(const wchar_t* e){wcerr<<e;return 1;}catch(const wstring& e){wcerr<<e;return 2;}
 if(!matched)return 99;
 cout<<"PASS "<<name<<endl;
 return 0;
}
