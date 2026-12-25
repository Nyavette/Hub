#include "../../src/main.cpp"
#include "../../src/repository.cpp"
#include <cassert>
#include <iostream>

#define CASE(id) if(name==#id)
int main(int argc,char** argv){
 if(argc!=2)return 99;
 string name=argv[1];
 CASE(development_isolation){
  static_assert(edition::development);
  assert(wstring_view(edition::windowClass)!=L"NyavetteHubPreview");
  assert(wstring_view(edition::startup)!=L"Local\\Nyavette.Hub.Startup");
  assert(wstring_view(settingsKey)==L"Software\\Nyavette\\HubDev");
  const auto root=github::root();
  assert(root.filename()==L"HubDev");
  assert(wstring_view(windowTitle())==L"喵薇特 - " HUB_VERSION L" · 開發版");
  github::apiReset=time(nullptr)+600;
  auto limited=github::repositoryInfo(L"Nyavette/Hub",false);
  assert(limited.problem.starts_with(L"GitHub 查詢已達上限，") && limited.problem.ends_with(L"後再試"));
  github::apiReset=0;
  currentLanguage=Language::English;
  assert(wstring_view(windowTitle())==L"Nyavette Hub - " HUB_VERSION L" · Development");
  checkUpdates(true);
  assert(!hubUpdate.pending.valid());
  for(auto id:{L"Nyavette/Folder",L"Nyavette/Capture"}){
   App app(id);
   assert(app.exe.parent_path().parent_path().parent_path()==root);
   launchApp(app);
   assert(!app.launching.valid());
  }
  cout<<"PASS "<<name<<endl;
  return 0;
 }
 return 99;
}
