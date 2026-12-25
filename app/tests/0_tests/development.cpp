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
  assert(wstring_view(windowTitle())==L"喵薇特 · 開發版");
  currentLanguage=Language::English;
  assert(wstring_view(windowTitle())==L"Nyavette Hub · Development");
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
