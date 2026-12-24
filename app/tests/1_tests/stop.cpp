#include "../../src/repository.cpp"
#include <cassert>
#include <iostream>
using namespace std;
int mode;
LRESULT CALLBACK handler(HWND w,UINT m,WPARAM p,LPARAM l){
 if(m==WM_QUERYENDSESSION)return mode!=2;
 if(m==WM_ENDSESSION && p && mode==0)PostQuitMessage(0);
 return DefWindowProcW(w,m,p,l);
}
int main(int argc,char** argv){
 if(argc>1 && isdigit(argv[1][0])){
  mode=atoi(argv[1]);
  WNDCLASSW c{};c.lpfnWndProc=handler;c.lpszClassName=L"Dummy";c.hInstance=GetModuleHandle(nullptr);
  assert(RegisterClassW(&c));auto h=CreateWindowW(c.lpszClassName,L"",WS_POPUP,0,0,1,1,nullptr,nullptr,c.hInstance,nullptr);assert(h);
  if(mode==3){Sleep(10000);return 3;}
  SetTimer(h,1,9000,nullptr);MSG m;
  while(GetMessage(&m,nullptr,0,0)>0){if(m.message==WM_TIMER)return 4;DispatchMessage(&m);}return 0;
 }
 auto file=filesystem::current_path()/L"Dummy.exe";
 filesystem::copy_file(L"StopTests.exe",file,filesystem::copy_options::overwrite_existing);
 if(argc!=2)return 99;
 string name=argv[1];
 bool matched=false;
 #define CASE(id) if(name==#id && (matched=true))
 auto checkStop=[&](int i){
  PROCESS_INFORMATION pi{};STARTUPINFOW si{sizeof(si)};
  auto cmd=L"dummy "+to_wstring(i);
  assert(CreateProcessW(file.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
  Sleep(300);
  if(i==0){
   auto absent=file.parent_path()/L"absent"/file.filename();
   github::Running tools{{absent,false},{file,false}};
   github::scan(tools);
   assert(!tools.at(absent) && tools.at(file));
  }
  assert(github::running(file));
  auto t=GetTickCount64();
  bool stopped=github::stop(file);auto dt=GetTickCount64()-t;
  DWORD code;GetExitCodeProcess(pi.hProcess,&code);cerr<<i<<" stopped="<<stopped<<" ms="<<dt<<" exit="<<code<<endl;
  if(i==2)TerminateProcess(pi.hProcess,0);
  assert(stopped==(i!=2)&&dt<4000&&code==(i==2?STILL_ACTIVE:i==0?0:1));
  WaitForSingleObject(pi.hProcess,1000);CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
 };
 CASE(stop_normal){
  checkStop(0);
  assert(github::stop(file));
 }
 CASE(stop_veto) checkStop(2);
 CASE(stop_unresponsive){
  checkStop(1);
  checkStop(3);
 }
 if(!matched)return 99;
 cout<<"PASS "<<name<<endl;
 return 0;
}

