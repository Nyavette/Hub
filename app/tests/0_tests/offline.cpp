#include <windows.h>
#include <shlobj.h>
#include <filesystem>
static auto fixtureRoot(){
 return std::filesystem::temp_directory_path()/(L"HubTest-"+std::to_wstring(GetCurrentProcessId()));
}
// Redirect the legacy installation lookup to this run's private temporary directory.
static HRESULT testLocalAppData(REFKNOWNFOLDERID, DWORD, HANDLE, PWSTR* result){
 auto dir=fixtureRoot().wstring();
 auto bytes=(dir.size()+1)*sizeof(wchar_t);
 *result=static_cast<PWSTR>(CoTaskMemAlloc(bytes));
 if(!*result)return E_OUTOFMEMORY;
 memcpy(*result,dir.c_str(),bytes);
 return S_OK;
}
#define SHGetKnownFolderPath testLocalAppData
#include "../../src/repository.cpp"
#undef SHGetKnownFolderPath
#include <cassert>
#include <iostream>
using namespace github;
#define CASE(id) if(name==#id && (matched=true))

int main(int argc,char** argv){
 if(argc==1 && filesystem::current_path().filename()==L"repo-Folder"){
  TOKEN_ELEVATION elevation{};
  DWORD bytes=0;
  if(!GetTokenInformation(GetCurrentProcessToken(),TokenElevation,&elevation,sizeof(elevation),&bytes))return 1;
  ofstream("permission.txt")<<elevation.TokenIsElevated;
  return 0;
 }
 if(argc!=2)return 99;
 currentLanguage=Language::English;
 winrt::init_apartment(winrt::apartment_type::single_threaded);
 string name=argv[1];
 bool matched=false;
 CASE(release_channel){
  auto check=[](const wchar_t* json,Channel expected){
   if(readChannel(JsonObject::Parse(json))!=expected){
    wcerr<<L"Unexpected release channel for "<<json<<endl;
    return false;
   }
   return true;
  };
  assert(RepositoryInfo{}.channel==Channel::Beta);
  assert(check(LR"({"channel":"Dev"})",Channel::Dev));
  assert(check(LR"({"channel":"Beta"})",Channel::Beta));
  assert(check(LR"({"channel":"Stable"})",Channel::Stable));
  assert(check(LR"({"channel":"stable"})",Channel::Stable));
  assert(check(LR"({"channel":"unknown"})",Channel::Beta));
  assert(check(LR"({"channel":42})",Channel::Beta));
  assert(check(L"{}",Channel::Beta));
 }
 CASE(repository_url){
  assert(repositoryId(L"https://github.com/Nyavette/Capture.git/")==L"Nyavette/Capture");
  assert(repositoryId(L"https://github.com/A/../B").empty());
  assert(repositoryId(L"https://github.com.example/A/Test").empty());
 }
 CASE(install_location){
  auto legacy=fixtureRoot()/L"Nyavette/Hub/Capture/Capture.exe";
  filesystem::create_directories(legacy.parent_path());
  ofstream(legacy).close();
  wofstream(legacy.wstring()+L":HubVersion")<<L"1.0";
  assert(location(L"Nyavette/Capture")==legacy);
  assert(location(L"Other/Capture")==fixtureRoot()/L"Nyavette/Hub/gh-Other/repo-Capture/app.exe");
 }
 CASE(folder_standard_launch){
  auto exe=location(L"Nyavette/Folder");
  filesystem::create_directories(exe.parent_path());
  filesystem::copy_file(filesystem::absolute(argv[0]),exe,filesystem::copy_options::overwrite_existing);
  auto report=exe.parent_path()/L"permission.txt";
  filesystem::remove(report);
  TOKEN_ELEVATION parent{};
  TOKEN_ELEVATION_TYPE type{};
  DWORD bytes=0;
  auto token=GetCurrentProcessToken();
  if(!GetTokenInformation(token,TokenElevation,&parent,sizeof(parent),&bytes) ||
     !GetTokenInformation(token,TokenElevationType,&type,sizeof(type),&bytes)){
   cerr<<"Could not query parent token: "<<GetLastError()<<endl;
   return 1;
  }
  // An elevated account without a linked token (UAC disabled) must fail closed.
  const bool mustRefuse=parent.TokenIsElevated && type==TokenElevationTypeDefault;
  bool refused=false;
  try{github::launch(nullptr,exe);}
  catch(const wchar_t* error){
   wcerr<<error<<L" (elevated="<<parent.TokenIsElevated<<L", type="<<type<<L")"<<endl;
   assert(wstring_view(error)==L"Could not start Folder as a standard user");
   refused=true;
  }
  assert(refused==mustRefuse);
  if(!refused){
   int elevated=-1;
   for(int i=0;i<100 && elevated<0;i++){
    Sleep(50);
    ifstream(report)>>elevated;
   }
   assert(elevated==0);
  }
  for(int i=0;i<100 && running(exe);i++)Sleep(50);
  if(refused)assert(!filesystem::exists(report));
  filesystem::remove_all(fixtureRoot());
 }
 CASE(version_order){
  assert(newer(L"1.2.3.4.1",L"1.2.3.4"));
  assert(!newer(L"1.02.00",L"1.2"));
  assert(newer(L"1.100000000000000000000",L"1.99999999999999999999"));
  assert(newer(L"1.10",L"1.9"));
  for(auto invalid:{L"1..2",L"1.",L".1",L"1.a",L""}){
   try{parts(invalid);}
   catch(const wchar_t*){continue;}
   wcerr<<L"Accepted invalid version ["<<invalid<<L"]"<<endl;
   return 8;
  }
 }
 CASE(release_asset){
  auto json=JsonObject::Parse(LR"({"tag_name":"v1","assets":[{"name":"other-x64.exe"},{"name":"Test.exe","size":268435456,"digest":"sha256:0000000000000000000000000000000000000000000000000000000000000000","browser_download_url":"https://github.com/A/Test/releases/download/v1/Test.exe"}]})");
  Release r;
  readRelease(L"A/Test",json,r);
  assert(r.size==268435456 && r.asset==L"Test.exe");
  json.GetNamedArray(L"assets").RemoveAtEnd();
  try{readRelease(L"A/Test",json,r);return 7;}catch(const wstring&){}
 }
 if(!matched)return 99;
 cout<<"PASS "<<name<<endl;
 return 0;
}
