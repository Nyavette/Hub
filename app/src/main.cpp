#include <windows.h>
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#include <dwmapi.h>
#include <shobjidl.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <string>
#include <vector>
#include <functional>
#include <utility>
#include <future>
#include <memory>
#include "repository.h"
#include "repositories.h"
#include "self_update.h"
#include "language.h"
using Microsoft::WRL::ComPtr;
using namespace D2D1;
using namespace std;
using Box=D2D1_RECT_F;
using Fn=function<void()>;
enum Status {Absent,Ready,Update,Transfer,Running};
HWND wnd,edit;
HFONT font;
HBRUSH bg;
float scale=1,mx=-1,my=-1;
wstring note;
ComPtr<ID2D1Factory> factory;
ComPtr<IDWriteFactory> dw;
ComPtr<IWICImagingFactory> wic;
ComPtr<ID2D1HwndRenderTarget> rt;
ComPtr<ID2D1SolidColorBrush> brush;
// Resample the original at physical pixel size, then draw it 1:1.
struct ScaledImage {
 ComPtr<IWICBitmap> source;
 ComPtr<ID2D1Bitmap> bitmap;
 void set(IWICBitmapSource* input){
  bitmap.Reset();
  source.Reset();
  ComPtr<IWICBitmapSource> converted;
  if(input && SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA,input,&converted)))
   wic->CreateBitmapFromSource(converted.Get(),WICBitmapCacheOnLoad,&source);
 }
 void drawAt(Box b){
  if(!source)return;
  UINT width=max(1,int((b.right-b.left)*scale+.5f));
  UINT height=max(1,int((b.bottom-b.top)*scale+.5f));
  if(!bitmap || bitmap->GetPixelSize().width!=width || bitmap->GetPixelSize().height!=height){
   bitmap.Reset();
   ComPtr<IWICBitmapScaler> scaler;
   if(FAILED(wic->CreateBitmapScaler(&scaler)) ||
      FAILED(scaler->Initialize(source.Get(),width,height,WICBitmapInterpolationModeFant)) ||
      FAILED(rt->CreateBitmapFromWicBitmap(scaler.Get(),nullptr,&bitmap)))return;
  }
  float x=int(b.left*scale+.5f)/scale,y=int(b.top*scale+.5f)/scale;
  rt->DrawBitmap(bitmap.Get(),RectF(x,y,x+width/scale,y+height/scale));
 }
};
ScaledImage cover;
struct Hit{Box box; Fn click;};
vector<Hit> hits;
constexpr int white=0xf6f4f8,muted=0xaaa9b5,pink=0xea5d92,rose=0xff90b9,line=0x34343c;
Box box(float x,float y,float w,float h){return RectF(x,y,x+w,y+h);}
bool over(Box b){return mx>=b.left&&mx<b.right&&my>=b.top&&my<b.bottom;}
void color(int c){brush->SetColor(ColorF(c));}
void fill(Box b,int c,float r=0){
 color(c);rt->FillRoundedRectangle(RoundedRect(b,r,r),brush.Get());
}
void label(const wstring& s,Box b,float size=14,int c=white,bool bold=false,int align=0){
 ComPtr<IDWriteTextFormat> f;
 dw->CreateTextFormat(L"Microsoft JhengHei UI",nullptr,bold?DWRITE_FONT_WEIGHT_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,tr(L"zh-TW",L"en-US"),&f);
 f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
 f->SetTextAlignment(align==1?DWRITE_TEXT_ALIGNMENT_CENTER:align==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);
 color(c);rt->DrawText(s.c_str(),(UINT32)s.size(),f.Get(),b,brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void appTitle(const github::RepositoryInfo& info,Box b,float size){
 using github::Channel;
 struct Badge{const wchar_t* text; int ink,bg;};
 Badge badge{tr(L"測試版",L"Beta"),0xc5adff,0x403055};
 if(info.channel==Channel::Dev)badge={tr(L"開發中",L"Dev"),0xffc478,0x503825};
 if(info.channel==Channel::Stable)badge={tr(L"穩定版",L"Stable"),0x81dfbd,0x20443c};
 const auto& name=info.name.current();
 float limit=b.right-b.left-66;
 ComPtr<IDWriteTextFormat> format;
 ComPtr<IDWriteTextLayout> layout;
 if(FAILED(dw->CreateTextFormat(L"Microsoft JhengHei UI",nullptr,DWRITE_FONT_WEIGHT_BOLD,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,tr(L"zh-TW",L"en-US"),&format)))return;
 format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
 format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
 if(FAILED(dw->CreateTextLayout(name.c_str(),UINT32(name.size()),format.Get(),limit,b.bottom-b.top,&layout)))return;
 DWRITE_TEXT_METRICS metrics{};
 layout->GetMetrics(&metrics);
 color(white);
 rt->DrawTextLayout(Point2F(b.left,b.top),layout.Get(),brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
 auto pill=box(b.left+min(metrics.width,limit)+10,(b.top+b.bottom)/2-11,56,22);
 fill(pill,badge.bg,11);
 label(badge.text,pill,12,badge.ink,true,1);
}
void button(Box b,const wstring& t,Fn fn,bool hot=false,int ink=white){
 hits.push_back({b,std::move(fn)});
 const bool hovered=over(b);
 fill(b,hot?(hovered?0xff83ae:pink):(hovered?0x41414b:0x303037),8);
 label(t,b,14,hot?0x240d18:ink,true,1);
}
void notify(wstring s){note=s;InvalidateRect(wnd,nullptr,FALSE);SetTimer(wnd,2,2400,nullptr);}
using edition::settingsKey;
const wchar_t* windowTitle(){
 return edition::development ? tr(L"喵薇特 - " HUB_VERSION L" · 開發版",L"Nyavette Hub - " HUB_VERSION L" · Development")
                             : tr(L"喵薇特 - " HUB_VERSION,L"Nyavette Hub - " HUB_VERSION);
}
void applyLanguage(){
 SetWindowTextW(wnd,windowTitle());
 SendMessageW(edit,0x1501,FALSE,(LPARAM)tr(L"搜尋工具",L"Search tools"));
 InvalidateRect(edit,nullptr,TRUE);
 note.clear();
}
bool menuOpen=false;
int menuIndex=0;
constexpr int languageCount=static_cast<int>(std::size(languageNames));
void chooseLanguage(Language lang){
 menuOpen=false;
 if(currentLanguage==lang)return;
 currentLanguage=lang;
 applyLanguage();
 DWORD value=static_cast<DWORD>(lang);
 if(RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"Language",REG_DWORD,&value,sizeof(value))!=ERROR_SUCCESS)
  notify(tr(L"無法儲存語言設定",L"Could not save language preference"));
}
void decodeImage(ScaledImage& target,BYTE* data,DWORD bytes){
 target.set(nullptr);
 ComPtr<IWICStream> stream;
 ComPtr<IWICBitmapDecoder> decoder;
 if(!data || !bytes || FAILED(wic->CreateStream(&stream)) ||
    FAILED(stream->InitializeFromMemory(data,bytes)) ||
    FAILED(wic->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder)))return;
 GUID format{};
 UINT count=0;
 if(FAILED(decoder->GetContainerFormat(&format)) ||
    (format!=GUID_ContainerFormatIco && format!=GUID_ContainerFormatPng && format!=GUID_ContainerFormatJpeg) ||
    FAILED(decoder->GetFrameCount(&count)) || count>64)return;
 ComPtr<IWICBitmapFrameDecode> best;
 UINT area=0;
 for(UINT i=0;i<count;i++){
  ComPtr<IWICBitmapFrameDecode> frame;
  UINT w=0,h=0;
  if(SUCCEEDED(decoder->GetFrame(i,&frame)) && SUCCEEDED(frame->GetSize(&w,&h)) &&
     w<=2048 && h<=2048 && w*h>area){best=frame;area=w*h;}
 }
 if(best)target.set(best.Get());
}
void loadCover(){
 auto resource=FindResourceW(nullptr,MAKEINTRESOURCE(101),RT_RCDATA);
 if(resource)decodeImage(cover,static_cast<BYTE*>(LockResource(LoadResource(nullptr,resource))),SizeofResource(nullptr,resource));
}
#include "library.inl"
void drawIcon(ScaledImage& icon,Box b,const wstring& name){
 if(icon.source)icon.drawAt(b);
 else{
  float size=b.bottom-b.top;
  fill(b,0x503146,size*.22f);
  label(name.substr(0,1),b,size*.55f,rose,true,1);
 }
}
void languagePicker(float x,float width,float height){
 const int selected=static_cast<int>(currentLanguage.load());
 auto field=box(x,22,144,40);
 hits.push_back({field,[selected]{menuOpen=true;menuIndex=selected;}});
 fill(field,menuOpen?pink:over(field)?0x555560:line,9);
 fill(box(x+1,23,142,38),0x202026,8);
 color(muted);
 auto center=Point2F(x+20,42);
 rt->DrawEllipse(Ellipse(center,8,8),brush.Get(),1.4f);
 rt->DrawEllipse(Ellipse(center,3.5f,8),brush.Get(),1.2f);
 rt->DrawLine(Point2F(x+12,42),Point2F(x+28,42),brush.Get(),1.2f);
 label(languageNames[selected],box(x+39,22,80,40),14);
 float dy=menuOpen?-2.f:2.f;
 rt->DrawLine(Point2F(x+118,42-dy),Point2F(x+123,42+dy),brush.Get(),1.4f);
 rt->DrawLine(Point2F(x+123,42+dy),Point2F(x+128,42-dy),brush.Get(),1.4f);
 if(!menuOpen)return;
 hits.push_back({box(0,0,width,height),[]{menuOpen=false;}});
 fill(box(x,68,144,languageCount*38+10),0x484850,10);
 fill(box(x+1,69,142,languageCount*38+8),0x24242c,9);
 for(int i=0;i<languageCount;i++){
  auto item=box(x+5,73+i*38,134,38);
  hits.push_back({item,[i]{chooseLanguage(static_cast<Language>(i));}});
  if(i==menuIndex)fill(item,0x3b303b,6);
  label(languageNames[i],box(x+16,item.top,95,38),14,i==selected?rose:white);
  if(i==selected)label(L"✓",box(x+113,item.top,22,38),15,rose);
 }
}
float listWidth(float w){return w-clamp(w*.375f,378.f,520.f);}
void draw(){
 RECT rc;GetClientRect(wnd,&rc);
 if(!rt){
  auto props=RenderTargetProperties();props.dpiX=props.dpiY=96*scale;
  if(FAILED(factory->CreateHwndRenderTarget(props,HwndRenderTargetProperties(wnd,SizeU(rc.right,rc.bottom)),&rt)))return;
  rt->CreateSolidColorBrush(ColorF(0u),&brush);loadCover();
 }
 rt->BeginDraw();rt->Clear(ColorF(0x17171c));hits.clear();
 float w=rc.right/scale,h=rc.bottom/scale,left=listWidth(w);
 float sx=20,sw=left-356;
 fill(box(sx,22,sw,40),GetFocus()==edit?pink:line,9);
 fill(box(sx+1,23,sw-2,38),0x101014,8);
 color(muted);rt->DrawEllipse(Ellipse(Point2F(sx+19,40),6,6),brush.Get(),1.6f);
 rt->DrawLine(Point2F(sx+23,45),Point2F(sx+28,50),brush.Get(),1.6f);
 hits.push_back({box(sx,22,sw,40),[]{SetFocus(edit);}});
 wchar_t query[256]={};GetWindowText(edit,query,256);
 vector<Tool> visible;
 for(auto& tool:apps){
  if(!*query || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE,
    (tool->id+L" "+tool->info.name.zh+L" "+tool->info.name.en+L" "+tool->info.description.current()).c_str(),-1,query,-1,nullptr,nullptr,nullptr,0)!=-1)visible.push_back(tool);
 }
 int rows=max(1,int((h-134)/94));
 scrollRow=clamp(scrollRow,0,max(0,int(visible.size())-rows));
 if(visible.empty()){
  auto text=*query?tr(L"找不到符合的工具",L"No matching tools"):tr(L"尚未設定工具",L"No tools configured");
  label(text,box(0,130,left,44),16,muted,false,1);
 }else{
  if(find(visible.begin(),visible.end(),selected)==visible.end())selected=visible.front();
  for(int i=scrollRow;i<min(int(visible.size()),scrollRow+rows);i++){
   auto tool=visible[i];
   auto b=box(20,80+(i-scrollRow)*94,left-40,86);
   float cy=b.top+43;
   hits.push_back({b,[tool]{selected=tool;hits.clear();}});
   fill(b,tool==selected?0x2a1e26:over(b)?0x303037:0x202026,11);
   if(tool==selected){color(0x704055);rt->DrawRoundedRectangle(RoundedRect(b,11,11),brush.Get());}
   drawIcon(tool->icon,box(32,cy-25,50,50),tool->info.name.current());
   appTitle(tool->info,box(96,cy-27,left-136,30),17);
   drawStatus(*tool,96,cy+14);
  }
 }
 fill(box(left,0,w-left,h),0x202026);fill(box(left,0,1,h),line);
 float x=left+24,u=w-x-24,hero=min(210.f,h-345);
 float artWidth=min(u,hero*960.f/504.f);
 float unit=artWidth/960.f,artLeft=x+(u-artWidth)/2;
 cover.drawAt(box(artLeft,22,artWidth,504*unit));
 if(!visible.empty()){
  drawIcon(selected->hero,box(artLeft+400*unit,22+294*unit,160*unit,160*unit),selected->info.name.current());
  drawDetails(selected,x,504*unit+40,u,h);
 }
 if(!note.empty())label(note,box(28,h-52,left-56,40),14,rose);
 auto checkBox=box(left-324,22,148,40);
 if(manualCheck){
  fill(checkBox,0x303037,8);
  label(tr(L"檢查中…",L"Checking…"),checkBox,14,muted,true,1);
 }else button(checkBox,tr(L"檢查更新",L"Check for updates"),[]{checkUpdates(true);});
 languagePicker(left-164,w,h);
 if(rt->EndDraw()==D2DERR_RECREATE_TARGET){rt.Reset();brush.Reset();for(auto& a:apps){a->icon.bitmap.Reset();a->hero.bitmap.Reset();}cover.bitmap.Reset();InvalidateRect(wnd,nullptr,FALSE);}
}
void updateSearchFont(){
 auto f=CreateFont(-int(16*scale),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Microsoft JhengHei UI");
 SendMessage(edit,WM_SETFONT,(WPARAM)f,TRUE);
 if(font)DeleteObject(font);
 font=f;
}
void layout(){
 RECT r;GetClientRect(wnd,&r);
 float w=r.right/scale;
 if(rt)rt->Resize(SizeU(r.right,r.bottom));
 MoveWindow(edit,int(56*scale),int(31*scale),int((listWidth(w)-404)*scale),int(23*scale),TRUE);
}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM wp,LPARAM lp){
 switch(m){
 case stopCompleted:
  for(auto& tool:apps)if(tool.get()==reinterpret_cast<App*>(lp))finishStop(*tool);
  return 0;
 case WM_GETMINMAXINFO:{
  auto p=(MINMAXINFO*)lp;p->ptMinTrackSize={LONG(956*scale),LONG(648*scale)};return 0;}
 case WM_DPICHANGED:{
  scale=HIWORD(wp)/96.f;auto r=(RECT*)lp;
  if(rt)rt->SetDpi(96*scale,96*scale);
  updateSearchFont();
  SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER);return 0;}
 case WM_KILLFOCUS:menuOpen=false;InvalidateRect(h,nullptr,FALSE);break;
 case WM_SIZE:if(edit&&wp!=SIZE_MINIMIZED){layout();InvalidateRect(h,nullptr,FALSE);}break;
 case WM_COMMAND:
  if(HIWORD(wp)==EN_CHANGE){
   hits.clear();
   scrollRow=0;
  }
  InvalidateRect(h,nullptr,FALSE);return 0;
 case WM_CTLCOLOREDIT:SetBkColor((HDC)wp,RGB(16,16,20));SetTextColor((HDC)wp,RGB(246,244,248));return (LRESULT)bg;
 case WM_ERASEBKGND:return 1;
 case WM_PAINT:{PAINTSTRUCT p;BeginPaint(h,&p);if(edit)draw();EndPaint(h,&p);return 0;}
 case WM_MOUSEMOVE:case WM_LBUTTONDOWN:{
  mx=short(LOWORD(lp))/scale;my=short(HIWORD(lp))/scale;
  if(menuOpen && m==WM_MOUSEMOVE){
   RECT rc;GetClientRect(h,&rc);
   float w=rc.right/scale,x=listWidth(w)-164;
   if(mx>=x+5 && mx<x+139 && my>=73 && my<73+38*languageCount)menuIndex=int((my-73)/38);
  }
  if(m==WM_LBUTTONDOWN)SetFocus(h);
  for(auto it=hits.rbegin();it!=hits.rend();++it)if(over(it->box)){
   SetCursor(LoadCursor(nullptr,IDC_HAND));
   if(m==WM_LBUTTONDOWN){auto fn=it->click;fn();}break;
  }
  InvalidateRect(h,nullptr,FALSE);return 0;}
 case WM_MOUSEWHEEL:
  scrollRow=max(0,scrollRow-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA);
  InvalidateRect(h,nullptr,FALSE);return 0;
 case WM_TIMER:
  if(wp==2){note.clear();KillTimer(h,2);}
  if(wp==1){pollLibrary();pollUpdates();return 0;}
  if(wp==3)checkUpdates(false);
  InvalidateRect(h,nullptr,FALSE);return 0;
 case WM_DESTROY:for(auto& a:apps)a->transfer.cancel=true;PostQuitMessage(0);return 0;
 }
 return DefWindowProc(h,m,wp,lp);
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR args,int show){
 if(wstring_view(args).starts_with(self_update::option))return edition::development ? 1 : self_update::apply(args);
 using edition::windowClass;
 // Serialize startup until the first window is visible.
 HANDLE startup=CreateMutexW(nullptr,FALSE,edition::startup);
 if(!startup || WaitForSingleObject(startup,INFINITE)==WAIT_FAILED)return 1;
 if(HWND existing=FindWindowW(windowClass,nullptr)){
  ReleaseMutex(startup);
  CloseHandle(startup);
  if(IsIconic(existing))ShowWindow(existing,SW_RESTORE);
  SetForegroundWindow(existing);
  return 0;
 }
 SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 if(FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()))||
 FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),(IUnknown**)dw.GetAddressOf()))||
 FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic))))return 1;
 if constexpr(edition::development)SetCurrentProcessExplicitAppUserModelID(L"Nyavette.Hub.Dev");
 WNDCLASS wc{};wc.hInstance=inst;wc.lpfnWndProc=proc;wc.lpszClassName=windowClass;
 wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.hIcon=LoadIcon(inst,MAKEINTRESOURCE(1));RegisterClass(&wc);
 scale=GetDpiForSystem()/96.f;
 RECT r;SystemParametersInfo(SPI_GETWORKAREA,0,&r,0);
 int w=int(1040*scale),height=int(710*scale);
 DWORD value=0,bytes=sizeof(value);
 if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"Language",RRF_RT_REG_DWORD,nullptr,&value,&bytes)!=ERROR_SUCCESS){
  bytes=sizeof(value);
  if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"English",RRF_RT_REG_DWORD,nullptr,&value,&bytes)!=ERROR_SUCCESS)value=0;
 }
 if(value<languageCount)currentLanguage=static_cast<Language>(value);
 wnd=CreateWindow(wc.lpszClassName,windowTitle(),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
 (r.left+r.right-w)/2,max(0L,(r.top+r.bottom-height)/2),w,height,nullptr,nullptr,inst,nullptr);
 if(!wnd)return 2;
 BOOL dark=TRUE;DwmSetWindowAttribute(wnd,20,&dark,sizeof dark);
 COLORREF caption=edition::development?RGB(28,65,112):RGB(30,30,36);DwmSetWindowAttribute(wnd,35,&caption,sizeof caption);
 bg=CreateSolidBrush(RGB(16,16,20));
 edit=CreateWindow(L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,0,0,0,0,wnd,nullptr,inst,nullptr);
 updateSearchFont();
 SendMessage(edit,EM_SETLIMITTEXT,255,0);
 applyLanguage();
 loadLibrary();
 pollLibrary();
 layout();SetTimer(wnd,1,550,nullptr);SetTimer(wnd,3,300000,nullptr);
 ShowWindow(wnd,show);UpdateWindow(wnd);SetForegroundWindow(wnd);
 ReleaseMutex(startup);
 CloseHandle(startup);
 hubUpdate.check();
 MSG msg;
 while(GetMessage(&msg,nullptr,0,0)>0){
  if(msg.message==WM_KEYDOWN && menuOpen){
   if(msg.wParam==VK_UP)menuIndex=(menuIndex+languageCount-1)%languageCount;
   else if(msg.wParam==VK_DOWN)menuIndex=(menuIndex+1)%languageCount;
   else if(msg.wParam==VK_RETURN)chooseLanguage(static_cast<Language>(menuIndex));
   else menuOpen=false;
   InvalidateRect(wnd,nullptr,FALSE);continue;
  }
  if(msg.message==WM_KEYDOWN){
   if(msg.wParam=='F'&&GetKeyState(VK_CONTROL)<0){SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);continue;}
   if(msg.wParam==VK_ESCAPE){SetWindowText(edit,L"");SetFocus(wnd);continue;}
  }
  TranslateMessage(&msg);DispatchMessage(&msg);
 }
 hubUpdate.control.cancel=true;
 for(auto& a:apps)if(a->download.valid())a->download.wait();
 if(metadata.valid())metadata.wait();
 hubUpdate.finish();
 hits.clear();selected.reset();checking.reset();apps.clear();
 DeleteObject(font);DeleteObject(bg);wic.Reset();CoUninitialize();return 0;
}
