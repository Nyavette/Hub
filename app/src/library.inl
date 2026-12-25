struct App {
 const wstring id;
 const filesystem::path exe;
 github::RepositoryInfo info;
 github::Control transfer;
 struct Installed {wstring version; bool reopen;};
 future<Installed> download;
 future<bool> stopping;
 unsigned revision=0;
 future<wstring> launching;
 ScaledImage icon,hero;
 wstring version;
 Status state=Absent;
 int progress=-1;
 bool automatic=false,running=false,check=true;
 // These tools share desktop state across installations until they support isolated launches.
 bool installOnly()const{
  return edition::development && (!_wcsicmp(id.c_str(),L"Nyavette/Folder") || !_wcsicmp(id.c_str(),L"Nyavette/Capture"));
 }
 bool operationPending()const{
  return download.valid() || stopping.valid() || launching.valid();
 }
 explicit App(const wstring& repo):id(repo),exe(github::location(repo)){
  DWORD value=0,bytes=sizeof(value);
  automatic=RegGetValueW(HKEY_CURRENT_USER,settingsKey,id.c_str(),RRF_RT_REG_DWORD,nullptr,&value,&bytes)==ERROR_SUCCESS && value;
  info.name.en=id.substr(id.find(L'/')+1);
 }
};
using Tool=shared_ptr<App>;
vector<Tool> apps;
Tool selected,checking;
future<github::RepositoryInfo> metadata;
int scrollRow=0;
self_update::Update hubUpdate;
bool manualCheck=false;

void checkUpdates(bool manual){
 if(manualCheck)return;
 manualCheck=manual;
 hubUpdate.check();
 for(auto& a:apps)if(a!=checking && (manual || !a->version.empty()))a->check=true;
}
void pollUpdates(){
 if(hubUpdate.pending.valid()){
  if(hubUpdate.pending.wait_for(chrono::seconds(0))!=future_status::ready)return;
  hubUpdate.collect();
 }
 if(!manualCheck || checking)return;
 int updates=0,failed=0;
 for(auto& a:apps){
  if(a->check)return;
  if(!a->info.problem.empty())++failed;
  else if(!a->version.empty() && github::newer(a->info.release.version,a->version))++updates;
 }
 manualCheck=false;
 wstring message=L"Hub · ";
 if(edition::development)message+=tr(L"開發版不自動更新",L"Development · self-update off");
 else if(!hubUpdate.ready.version.empty())message+=tr(L"關閉後更新",L"Updates on exit");
 else if(!hubUpdate.problem.empty())message+=hubUpdate.problem;
 else message+=tr(L"已是最新版",L"Up to date");
 message+=tr(L"　工具可更新 ",L"  Tool updates ")+to_wstring(updates);
 if(failed)message+=tr(L"　無法檢查 ",L"  Unavailable ")+to_wstring(failed);
 notify(message);
}

void updateState(App& a){
 a.state=a.version.empty()?Absent:github::newer(a.info.release.version,a.version)?Update:a.running?Running:Ready;
}
struct ToolStatus {
 size_t index;
 unsigned revision;
 filesystem::path exe;
 wstring version;
 bool running=false;
};
future<vector<ToolStatus>> scanning;
void rescan(decltype(&github::scan) scan=github::scan){
 if(scanning.valid())return;
 vector<ToolStatus> batch;
 for(size_t i=0;i<apps.size();++i){
  auto& a=*apps[i];
  if(!a.operationPending() && !a.version.empty())
   batch.push_back({i,a.revision,a.exe});
 }
 if(batch.empty())return;
 try{
  scanning=async(launch::async,[batch=move(batch),scan]()mutable{
   github::Running active;
   for(auto& item:batch)active.emplace(item.exe,false);
   scan(active);
   for(auto& item:batch){
    item.version=github::installed(item.exe);
    item.running=!item.version.empty() && active.at(item.exe);
   }
   return move(batch);
  });
 }catch(...){ /* Retry on the next tick. */ }
}
void pollScan(){
 if(!scanning.valid() || scanning.wait_for(chrono::seconds(0))!=future_status::ready)return;
 try{
  for(auto& item:scanning.get()){
   auto& a=*apps[item.index];
   // A newer launch, stop or install supersedes this snapshot.
   if(a.revision!=item.revision || (a.version==item.version && a.running==item.running))continue;
   a.version=move(item.version);
   a.running=item.running;
   updateState(a);
   hits.clear();
   InvalidateRect(wnd,nullptr,FALSE);
  }
 }catch(...){ /* Keep the last known status until the next scan. */ }
}
void loadLibrary(){
 auto add=[](const wstring& id){
  if(id.empty())return;
  for(auto& app:apps)if(!_wcsicmp(app->id.c_str(),id.c_str()))return;
  auto app=make_shared<App>(id);
  app->version=github::installed(app->exe);
  apps.push_back(std::move(app));
 };
 for(auto url:repositoryUrls)add(github::repositoryId(url));
 for(auto& id:github::installedRepositories())add(id);
 rescan();
 if(!apps.empty())selected=apps.front();
}
void startDownload(App& a,bool manual,decltype(&github::install) install=github::install){
 if(a.operationPending() || !a.info.release.size)return;
 if(a.state!=Absent && a.state!=Update)return;
 a.transfer.waiting=false;
 a.transfer.stopRequested=false;
 a.transfer.progress=0;
 a.transfer.paused=false;
 a.transfer.cancel=false;
 try{
  a.download=async(launch::async,[path=a.exe,release=a.info.release,&control=a.transfer,manual,install]{
   auto local=github::installed(path);
   if(!github::newer(release.version,local))throw tr(L"已是最新版本",L"Up to date");
   bool closeRunning=manual && !local.empty() && github::running(path);
   bool reopen=install(path,release,control,closeRunning);
   return App::Installed{release.version,reopen};
  });
 }catch(...){notify(tr(L"安裝失敗",L"Installation failed"));return;}
 ++a.revision;
 a.state=Transfer;
 hits.clear();
}
void launchApp(App& a,decltype(&github::launch) start=github::launch){
 if(a.operationPending() || a.installOnly())return;
 try{
  a.launching=async(launch::async,[exe=a.exe,owner=wnd,start]{
   auto version=github::installed(exe);
   if(!version.empty() && !github::running(exe))start(owner,exe);
   return version;
  });
  ++a.revision;
  hits.clear();
  InvalidateRect(wnd,nullptr,FALSE);
 }catch(...){notify(tr(L"啟動失敗",L"Launch failed"));}
}
constexpr UINT stopCompleted=WM_APP+1;
void finishStop(App& a){
 if(!a.stopping.valid() || a.stopping.wait_for(chrono::seconds(0))!=future_status::ready)return;
 a.running=!a.stopping.get();
 updateState(a);
 hits.clear();
 if(a.running)notify(tr(L"無法結束，請從工具內退出",L"Please exit from the app"));
 InvalidateRect(wnd,nullptr,FALSE);
}
void pollLibrary(){
 static int tick=0;
 pollScan();
 if(++tick%4==0)rescan();
 for(auto& tool:apps){
  auto& a=*tool;
  if(a.launching.valid() && a.launching.wait_for(chrono::seconds(0))==future_status::ready){
   try{
    a.version=a.launching.get();
    a.running=!a.version.empty();
    updateState(a);
   }catch(const wchar_t* e){notify(e);}
   catch(...){notify(tr(L"啟動失敗",L"Launch failed"));}
   hits.clear();
   InvalidateRect(wnd,nullptr,FALSE);
   if(a.automatic && a.state==Update)startDownload(a,false);
  }
  finishStop(a);
  if(!a.download.valid())continue;
  int progress=a.transfer.waiting?100:a.transfer.progress.load();
  if(exchange(a.progress,progress)!=progress)InvalidateRect(wnd,nullptr,FALSE);
  if(a.download.wait_for(chrono::seconds(0))!=future_status::ready)continue;
  wstring message;
  bool reopen=false;
  try{
   auto result=a.download.get();
   a.version=move(result.version);
   a.running=false;
   reopen=result.reopen;
  }
  catch(const wchar_t* e){message=e;}
  catch(const wstring& e){message=e;}
  catch(...){message=tr(L"安裝失敗",L"Installation failed");}
  updateState(a);
  if(message.empty())message=tr(L"已安裝 v",L"Installed v")+a.version;
  notify(a.info.name.current()+L" · "+message);
  if(reopen)launchApp(a);
  hits.clear();
 }
 if(metadata.valid()){
  if(metadata.wait_for(chrono::seconds(0))!=future_status::ready)return;
  auto a=std::move(checking);
  try{
   auto info=metadata.get();
   if(!a->info.loaded){
    if(!info.name.current().empty())a->info.name=move(info.name);
    a->info.channel=info.channel;
    a->info.description=move(info.description);
    if(!info.icon.empty()){
     decodeImage(a->icon,reinterpret_cast<BYTE*>(info.icon.data()),DWORD(info.icon.size()));
     a->hero.bitmap.Reset();
     a->hero.source=a->icon.source;
    }
    a->info.loaded=info.loaded;
   }
   a->info.release=move(info.release);
   a->info.problem=move(info.problem);
   updateState(*a);
   if(a->automatic && a->state==Update)startDownload(*a,false);
  }catch(...){
   a->info.release={};
   updateState(*a);
   a->info.problem=tr(L"無法讀取 GitHub 倉庫",L"Could not load GitHub repository");
  }
  hits.clear();
  InvalidateRect(wnd,nullptr,FALSE);
 }
 if(selected && selected->check && !selected->download.valid())checking=selected;
 else for(auto& a:apps)if(a->check && !a->download.valid()){checking=a;break;}
 if(checking){
  checking->check=false;
  metadata=async(launch::async,github::repositoryInfo,checking->id,!checking->info.loaded);
 }
}
void drawStatus(App& a,float x,float y){
 const int colors[]={muted,0x81d7b5,rose,0x93bbff,0x81d7b5};
 const wchar_t* words[]={tr(L"未安裝",L"Not installed"),tr(L"已安裝",L"Installed"),tr(L"可更新",L"Update ready"),a.transfer.paused?tr(L"已暫停 ",L"Paused "):tr(L"下載中 ",L"Loading "),tr(L"執行中",L"Running")};
 int c=colors[a.state];
 wstring text=words[a.state];
 if(a.state==Transfer && a.transfer.waiting)text=a.transfer.stopRequested?tr(L"結束中…",L"Stopping…"):tr(L"等待退出",L"Waiting for exit");
 else if(a.state==Transfer){
  int progress=a.transfer.progress;
  text+=to_wstring(progress)+L"%";
  y-=5;
  fill(box(x,y+15,94,4),0x42424c,2);
  fill(box(x,y+15,.94f*progress,4),c,2);
 }
 fill(box(x,y-3,6,6),c,3);
 label(text,box(x+12,y-12,101,24),13,c);
}
void drawDetails(Tool tool,float x,float y,float u,float height){
 auto& a=*tool;
 const auto& info=a.info;
 const auto& release=info.release;
 appTitle(info,box(x,y,u,30),21);
 y+=34;
 if(!info.description.current().empty()){
  label(info.description.current(),box(x,y,u,44),14,muted);
  y+=52;
 }
 wstring version=a.version.empty()?release.tag:L"v"+a.version;
 if(a.state==Update)version+=L" → "+release.tag;
 label(tr(L"版本",L"Version"),box(x,y,80,26),14,muted);
 label(version,box(x+80,y,u-80,26),14,white,false,2);
 y+=40;
 bool busy=tool==checking || a.check;
 if(busy || !info.problem.empty()){
  label(busy?tr(L"正在讀取 GitHub…",L"Checking GitHub…"):info.problem,box(x,y,u,38),13,muted);
  y+=44;
 }
 if(a.state==Transfer && a.transfer.waiting){
  if(a.transfer.stopRequested){
   label(tr(L"正在結束程式，更新後將重新啟動…",L"Stopping app to update and relaunch…"),box(x,y,u,40),14,muted);
  }else{
   label(tr(L"已下載，程式仍在執行。請先儲存工作。",L"Download ready. Save your work before stopping the app."),box(x,y,u,44),14,muted);
   y+=48;
   button(box(x,y,u*.6f-6,40),tr(L"結束並更新",L"Stop and update"),[tool]{tool->transfer.stopRequested=true;hits.clear();},true);
   button(box(x+u*.6f+6,y,u*.4f-6,40),tr(L"取消",L"Cancel"),[tool]{tool->transfer.cancel=true;hits.clear();});
  }
 }else if(a.state==Transfer){
  button(box(x,y,u/2-6,40),a.transfer.paused?tr(L"繼續",L"Resume"):tr(L"暫停",L"Pause"),[tool]{tool->transfer.paused=!tool->transfer.paused;});
  button(box(x+u/2+6,y,u/2-6,40),tr(L"取消下載",L"Cancel"),[tool]{tool->transfer.cancel=true;});
 }else{
  bool installed=a.state!=Absent;
  auto left=box(x,y,installed?u/2-6:u,40),right=box(x+u/2+6,y,u/2-6,40);
  auto status=[](Box b,const wchar_t* text){fill(b,0x303037,8);label(text,b,14,muted,true,1);};
  if(busy)status(left,tr(L"檢查中…",L"Checking…"));
  else if(!release.size)button(left,tr(L"重新檢查",L"Retry"),[tool]{tool->check=true;});
  else if(!installed || a.state==Update){
   auto text=installed?tr(L"更新",L"Update"):tr(L"安裝",L"Install");
   if(a.stopping.valid() || a.launching.valid())status(left,text);
   else button(left,text,[tool]{startDownload(*tool,true);},true);
  }else status(left,tr(L"已是最新",L"Up to date"));
  if(installed){
   if(a.launching.valid())status(right,tr(L"啟動中…",L"Launching…"));
   else if(a.stopping.valid())status(right,tr(L"結束中…",L"Stopping…"));
   else if(a.running)button(right,tr(L"結束執行",L"Stop"),[tool]{
    tool->stopping=async(launch::async,[app=tool.get(),exe=tool->exe,owner=wnd]{
     bool closed=github::stop(exe);
     PostMessageW(owner,stopCompleted,0,reinterpret_cast<LPARAM>(app));
     return closed;
    });
    ++tool->revision;
    hits.clear();
   },false,rose);
   else if(a.installOnly())status(right,tr(L"僅測試安裝",L"Install test only"));
   else button(right,tr(L"啟動",L"Launch"),[tool]{launchApp(*tool);});
  }
 }
 y=height-62;
 fill(box(x,y,u,1),line);
 label(tr(L"自動更新",L"Auto-update"),box(x,y+10,150,32),15);
 hits.push_back({box(x,y+10,u,32),[tool]{
  DWORD value=!tool->automatic;
  if(RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,tool->id.c_str(),REG_DWORD,&value,sizeof(value))==ERROR_SUCCESS)
   tool->automatic=value;
  else notify(tr(L"無法儲存設定",L"Could not save setting"));
 }});
 fill(box(x+u-40,y+15,40,22),a.automatic?pink:0x555560,11);
 fill(box(x+u-(a.automatic?19:37),y+18,16,16),white,8);
}
