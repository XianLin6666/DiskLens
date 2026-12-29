// Windows 桌面入口。所有控件只在界面线程操作，扫描线程只写本次任务的数据。
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0600
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <process.h>
#include "scanner.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <algorithm>
#include <memory>
#include <fstream>
#include <string>
#include <cwchar>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {
namespace fs=disk::fs;
using std::wstring;
using std::to_wstring;
enum { ID_PICK=101, ID_EXAMPLE, ID_START, ID_EXPORT, ID_LOCATE, ID_EDIT, ID_LIST, ID_TAB=200 };
constexpr UINT_PTR scanTimer=1;
constexpr COLORREF bg=RGB(243,246,249), ink=RGB(24,42,61), gray=RGB(79,100,119),
    accent=RGB(0,111,99), dark=RGB(18,46,62), white=RGB(255,255,255);
struct Task {
    std::atomic<bool> cancel{false}, matching{false};
    std::atomic<unsigned long long> count{0};
    fs::path root;
    disk::Result result;
    wstring error;
    long long elapsed=0;
    HANDLE thread=nullptr;
};
HWND window,edit,list,buttons[5],tabs[4],footer;
HBRUSH background;
HFONT regular,smallFont,bold,heading,numeric;
int dpi=96,tab=0;
std::unique_ptr<Task> task;
disk::Result report;
bool hasReport=false,closing=false;
std::vector<fs::path> paths;
int px(int x){return MulDiv(x,dpi,96);}
wstring wide(const std::string& s){
    if(s.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
    wstring out(n,L' '); if(n) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),out.data(),n);
    return out;
}
HFONT font(int size,int weight=FW_NORMAL,const wchar_t* face=L"Microsoft YaHei UI"){
    return CreateFontW(-px(size),0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face);
}
void fill(HDC dc,RECT box,COLORREF color){
    SetDCBrushColor(dc,color); FillRect(dc,&box,(HBRUSH)GetStockObject(DC_BRUSH));
}
void text(HDC dc,RECT box,const wstring& s,HFONT f,COLORREF color,UINT align=DT_LEFT){
    auto old=SelectObject(dc,f);
    SetTextColor(dc,color); SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,s.c_str(),-1,&box,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|align);
    SelectObject(dc,old);
}
void message(const wstring& s){MessageBoxW(window,s.c_str(),L"DiskLens",MB_ICONINFORMATION|MB_OK);}
void status(const wstring& s){SetWindowTextW(footer,s.c_str());}
HWND control(const wchar_t* type,const wchar_t* name,DWORD style,int id,DWORD extra=0){
    HWND child=CreateWindowExW(extra,type,name,WS_VISIBLE|WS_CHILD|style,0,0,1,1,window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(child,WM_SETFONT,(WPARAM)regular,TRUE); return child;
}
void createControls(){
    regular=font(14); smallFont=font(13); bold=font(14,FW_BOLD); heading=font(23,FW_BOLD);
    numeric=font(24,FW_BOLD,L"Segoe UI");
    edit=control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,ID_EDIT,WS_EX_CLIENTEDGE);
    SendMessageW(edit,EM_SETCUEBANNER,TRUE,(LPARAM)L"输入路径，或选择一个本机文件夹");
    const wchar_t* labels[]={L"选择目录",L"示例目录",L"开始扫描",L"导出 CSV",L"打开所在目录"};
    for(int i=0;i<5;i++) buttons[i]=control(L"BUTTON",labels[i],BS_OWNERDRAW|WS_TABSTOP,ID_PICK+i);
    const wchar_t* names[]={L"大文件  Top 100",L"重复文件",L"文件类型",L"跳过记录"};
    for(int i=0;i<4;i++) tabs[i]=control(L"BUTTON",names[i],BS_OWNERDRAW|WS_TABSTOP,ID_TAB+i);
    list=control(WC_LISTVIEWW,L"",LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER|WS_TABSTOP,ID_LIST);
    ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
    ListView_SetTextColor(list,ink);
    footer=control(L"STATIC",L"选择文件夹开始分析，或点击「示例目录」体验一次扫描。",SS_CENTERIMAGE|SS_ENDELLIPSIS,0);
    SendMessageW(footer,WM_SETFONT,(WPARAM)smallFont,TRUE);
    EnableWindow(buttons[3],FALSE); EnableWindow(buttons[4],FALSE);
}
void resizeLastColumn(){
    int cols=Header_GetItemCount(ListView_GetHeader(list));
    if(!cols) return;
    RECT b{}; GetClientRect(list,&b); int w=b.right-2;
    for(int i=0;i<cols-1;++i) w-=ListView_GetColumnWidth(list,i);
    ListView_SetColumnWidth(list,cols-1,std::max(px(150),w));
}
void layout(){
    RECT r{}; GetClientRect(window,&r);
    int w=r.right,h=r.bottom,m=px(24);
    MoveWindow(edit,m,px(86),w-2*m-px(342),px(33),TRUE);
    for(int i=0;i<3;++i) MoveWindow(buttons[i],w-m-px(330-i*112),px(84),px(106),px(37),TRUE);
    for(int i=0;i<4;++i) MoveWindow(tabs[i],m+px(130*i),px(250),px(126),px(37),TRUE);
    MoveWindow(buttons[3],w-m-px(102),px(250),px(102),px(37),TRUE);
    MoveWindow(buttons[4],w-m-px(246),px(250),px(134),px(37),TRUE);
    MoveWindow(list,m,px(297),w-2*m,std::max(1,h-px(343)),TRUE);
    MoveWindow(footer,m,h-px(41),w-2*m,px(32),TRUE);
    resizeLastColumn(); InvalidateRect(window,nullptr,TRUE);
}
void paint(HDC dc){
    RECT b{}; GetClientRect(window,&b); int w=b.right;
    fill(dc,{0,0,w,px(64)},dark);
    for(int i=0;i<3;++i) fill(dc,{px(25+8*i),px(37-7*i),px(30+8*i),px(46)},RGB(83,221,181));
    text(dc,{px(60),0,px(180),px(64)},L"DiskLens",heading,white);
    text(dc,{px(184),0,w-px(250),px(64)},L"磁盘文件分析",regular,RGB(190,216,226));
    text(dc,{w-px(250),0,w-px(24),px(64)},L"本地处理   /   只读扫描",smallFont,RGB(124,227,194),DT_RIGHT);
    const wchar_t* titles[]={L"普通文件数",L"文件逻辑总量",L"重复组数",L"重复内容估算量"};
    wstring values[]={to_wstring(report.count),wide(disk::volume(report.bytes)),
                      to_wstring(report.groups.size()),wide(disk::volume(report.extra))};
    int step=(w-px(36))/4;
    for(int i=0;i<4;++i){
        int x=px(24)+i*step;
        fill(dc,{x,px(140),x+step-px(12),px(233)},white);
        fill(dc,{x,px(140),x+step-px(12),px(143)},i==3?accent:RGB(208,221,231));
        text(dc,{x+px(16),px(148),x+step-px(18),px(180)},titles[i],smallFont,gray);
        text(dc,{x+px(16),px(177),x+step-px(18),px(221)},hasReport?values[i]:L"—",numeric,i==3?accent:ink);
    }
}
void drawButton(const DRAWITEMSTRUCT* b){
    const int id=b->CtlID;
    bool off=b->itemState&ODS_DISABLED;
    bool selected=id==ID_TAB+tab;
    bool primary=id==ID_START;
    COLORREF ground=primary?accent:(selected?dark:white);
    if(b->itemState&ODS_SELECTED) ground=primary?dark:RGB(193,220,221);
    if(off) ground=RGB(229,235,240);
    fill(b->hDC,b->rcItem,ground);
    wchar_t s[96]{}; GetWindowTextW(b->hwndItem,s,96);
    text(b->hDC,b->rcItem,s,bold,off?RGB(132,148,163):((primary||selected)?white:ink),DT_CENTER);
    if(b->itemState&ODS_FOCUS){RECT r=b->rcItem; InflateRect(&r,-3,-3);DrawFocusRect(b->hDC,&r);}
}
void column(int i,const wchar_t* name,int width){
    LVCOLUMNW c{}; c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;
    c.fmt=LVCFMT_LEFT; c.pszText=const_cast<wchar_t*>(name);c.cx=px(width);
    ListView_InsertColumn(list,i,&c);
}
void row(const wstring& a,const wstring& b,const wstring& c,const wstring& d,const fs::path& p={}){
    LVITEMW item{}; item.mask=LVIF_TEXT; item.iItem=(int)paths.size();
    item.pszText=const_cast<wchar_t*>(a.c_str());
    int id=ListView_InsertItem(list,&item);
    if(id<0) return;
    ListView_SetItemText(list,id,1,const_cast<wchar_t*>(b.c_str()));
    ListView_SetItemText(list,id,2,const_cast<wchar_t*>(c.c_str()));
    ListView_SetItemText(list,id,3,const_cast<wchar_t*>(d.c_str()));
    paths.push_back(p);
}
void render(){
    SendMessageW(list,WM_SETREDRAW,FALSE,0);
    ListView_DeleteAllItems(list); paths.clear();
    while(Header_GetItemCount(ListView_GetHeader(list))>0) ListView_DeleteColumn(list,0);
    EnableWindow(buttons[4],FALSE);
    int i=0;
    if(tab==0){
        column(0,L"排名",75);column(1,L"文件名",255);column(2,L"大小",115);column(3,L"所在目录",400);
        for(auto& f:report.largest) row(to_wstring(++i),f.path.filename().wstring(),wide(disk::volume(f.bytes)),f.path.parent_path().wstring(),f.path);
    } else if(tab==1){
        column(0,L"分组",95);column(1,L"文件名",235);column(2,L"每份大小",115);column(3,L"所在目录",400);
        for(auto& g:report.groups){
            ++i;
            for(auto& p:g.paths) row(L"组 "+to_wstring(i),p.filename().wstring(),wide(disk::volume(g.bytes)),p.parent_path().wstring(),p);
        }
    } else if(tab==2){
        column(0,L"文件类型",175);column(1,L"数量",125);column(2,L"合计大小",140);column(3,L"占文件总量",400);
        for(auto& t:report.types){
            double share=report.bytes?100.0*t.bytes/report.bytes:0;
            wchar_t percent[36]{}; swprintf(percent,36,L"%.1f%%",share);
            row(wide(t.suffix),to_wstring(t.count),wide(disk::volume(t.bytes)),percent);
        }
    } else {
        column(0,L"序号",65);column(1,L"名称",180);column(2,L"原因",245);column(3,L"路径",400);
        for(auto& s:report.skipped) row(to_wstring(++i),s.path.filename().wstring(),wide(s.reason),s.path.wstring(),s.path);
    }
    resizeLastColumn();
    SendMessageW(list,WM_SETREDRAW,TRUE,0); InvalidateRect(list,nullptr,TRUE);
    for(HWND t:tabs) InvalidateRect(t,nullptr,TRUE);
    InvalidateRect(window,nullptr,TRUE);
}
void locate(){
    int i=ListView_GetNextItem(list,-1,LVNI_SELECTED);
    if(i<0 || (size_t)i>=paths.size() || paths[i].empty()) return;
    auto dir=paths[i].parent_path();
    if((INT_PTR)ShellExecuteW(window,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL)<=32)
        message(L"无法打开文件所在目录。");
}
void pick(){
    IFileOpenDialog* dialog=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_IFileOpenDialog,(void**)&dialog))){
        message(L"无法打开目录选择器，请直接输入路径。");return;
    }
    FILEOPENDIALOGOPTIONS opts{}; dialog->GetOptions(&opts);
    dialog->SetOptions(opts|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
    IShellItem* item=nullptr;
    if(SUCCEEDED(dialog->Show(window))&&SUCCEEDED(dialog->GetResult(&item))){
        PWSTR path=nullptr;
        if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){
            SetWindowTextW(edit,path); CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
}
void save(){
    if(!hasReport) return;
    wchar_t path[4096]=L"DiskLens-report.csv";
    OPENFILENAMEW of{};of.lStructSize=sizeof(of);of.hwndOwner=window;
    of.lpstrFilter=L"CSV 文件 (*.csv)\0*.csv\0\0"; of.lpstrFile=path;of.nMaxFile=4096;
    of.lpstrDefExt=L"csv";of.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if(!GetSaveFileNameW(&of)) return;
    // 不覆盖现有文件，即使它已经在扫描结果内。
    const auto bytes=disk::csv(report);
    HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE){message(L"请换用新的文件名，确认目录可写。已有文件不会被覆盖。");return;}
    DWORD written=0;
    bool ok=bytes.size()<=MAXDWORD && WriteFile(f,bytes.data(),(DWORD)bytes.size(),&written,nullptr) && written==bytes.size();
    CloseHandle(f);
    if(ok) status(wstring(L"报告已保存到  ")+path);
    else message(L"报告写入不完整，请检查磁盘剩余空间。");
}
unsigned __stdcall worker(void* data){
    Task& t=*static_cast<Task*>(data);
    const auto start=std::chrono::steady_clock::now();
    try {
        t.result=disk::scan(t.root,[&](bool comparing,disk::Size n){
            t.count.store(n,std::memory_order_relaxed); t.matching.store(comparing,std::memory_order_relaxed);
            return !t.cancel.load(std::memory_order_relaxed);
        });
    } catch(const std::exception& e){t.error=wide(e.what());}
    catch(...){t.error=L"读取出错，请检查目录。";}
    t.elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
    return 0;
}
void busy(bool running){
    EnableWindow(edit,!running); EnableWindow(buttons[0],!running); EnableWindow(buttons[1],!running);
    SetWindowTextW(buttons[2],running?L"停止扫描":L"开始扫描");
    EnableWindow(buttons[3],!running&&hasReport);
}
void startScan(){
    if(task){ task->cancel.store(true); status(L"正在停止扫描…"); return; }
    wchar_t buf[32768]{}; GetWindowTextW(edit,buf,32768);
    wstring path=buf;
    if(path.size()>1 && path.front()==L'"' && path.back()==L'"') path=path.substr(1,path.size()-2);
    if(path.empty()){pick(); GetWindowTextW(edit,buf,32768); path=buf; if(path.empty()) return;}
    auto next=std::make_unique<Task>();
    next->root=path;
    if(!SetTimer(window,scanTimer,160,nullptr)){
        status(L"启动扫描定时器失败"); return;
    }
    next->thread=(HANDLE)_beginthreadex(nullptr,0,worker,next.get(),0,nullptr);
    if(!next->thread){
        KillTimer(window,scanTimer); status(L"启动工作线程失败"); return;
    }
    task=std::move(next);
    hasReport=false; report={};tab=0;render();busy(true);status(L"开始扫描…");
}
void finishScan(){
    KillTimer(window,scanTimer);
    auto t=std::move(task);
    CloseHandle(t->thread);
    if(closing){DestroyWindow(window);return;}
    if(!t->error.empty()) status(L"扫描失败  "+t->error);
    else if(t->result.cancelled || t->cancel.load()) status(L"已停止，本次未完成的结果已丢弃。");
    else {
        report=std::move(t->result); hasReport=true;render();
        status(L"已完成   ·   "+to_wstring(t->elapsed)+L" ms   ·   跳过 "+to_wstring(report.skipped.size())+
            L" 项   ·   双击文件打开所在目录   ·   "+report.root.wstring());
    }
    busy(false);
}
LRESULT CALLBACK handle(HWND h,UINT msg,WPARAM w,LPARAM l){
    switch(msg){
    case WM_CREATE:window=h;createControls();render();return 0;
    case WM_GETMINMAXINFO:{
        auto* mm=(MINMAXINFO*)l; mm->ptMinTrackSize.x=px(910);mm->ptMinTrackSize.y=px(535);return 0;}
    case WM_SIZE: if(list&&w!=SIZE_MINIMIZED) layout(); return 0;
    case WM_PAINT:{PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);paint(dc);EndPaint(h,&ps);return 0;}
    case WM_CTLCOLORSTATIC:SetBkColor((HDC)w,bg);SetTextColor((HDC)w,gray);return (LRESULT)background;
    case WM_DRAWITEM:drawButton((DRAWITEMSTRUCT*)l);return TRUE;
    case WM_COMMAND:{
        int id=LOWORD(w);
        if(HIWORD(w)!=BN_CLICKED) break;
        if(id>=ID_TAB && id<ID_TAB+4){tab=id-ID_TAB;render();return 0;}
        if(id==ID_PICK) pick();
        if(id==ID_EXAMPLE && !task){
            wchar_t file[32768]{}; GetModuleFileNameW(nullptr,file,32768);
            auto dir=fs::path(file).parent_path()/L"sample";
            SetWindowTextW(edit,dir.c_str()); startScan();
        }
        if(id==ID_START)startScan();
        if(id==ID_EXPORT)save();
        if(id==ID_LOCATE)locate();
        return 0;}
    case WM_NOTIFY:{
        NMHDR* evt=(NMHDR*)l;
        if(evt->hwndFrom==list){
            if(evt->code==NM_DBLCLK)locate();
            if(evt->code==LVN_ITEMCHANGED){
                int i=ListView_GetNextItem(list,-1,LVNI_SELECTED);
                EnableWindow(buttons[4],i>=0&&(size_t)i<paths.size()&&!paths[i].empty());
            }
        }break;}
    case WM_TIMER:
        if(w!=scanTimer) break;
        if(!task) return 0;
        if(WaitForSingleObject(task->thread,0)==WAIT_OBJECT_0) finishScan();
        else if(!task->cancel.load()){
            status(wstring(task->matching.load()?L"核对候选文件内容…   ":L"正在遍历目录…   ")+to_wstring(task->count.load())+L" 个文件");
        }
        return 0;
    case WM_CLOSE:if(task){closing=true;task->cancel.store(true);status(L"正在结束扫描…");return 0;} break;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,msg,w,l);
}
}
int WINAPI WinMain(HINSTANCE instance,HINSTANCE,LPSTR,int show){
    SetProcessDPIAware();
    HDC dc=GetDC(nullptr);dpi=GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(nullptr,dc);
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&init);
    background=CreateSolidBrush(bg);
    WNDCLASSW wc{};wc.lpfnWndProc=handle;wc.hInstance=instance;wc.hbrBackground=background;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    wc.lpszClassName=L"DiskLens.Main";wc.style=CS_HREDRAW|CS_VREDRAW;
    if(!RegisterClassW(&wc)){
        DeleteObject(background);
        if(SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    HWND h=CreateWindowExW(0,wc.lpszClassName,L"DiskLens  ·  磁盘文件分析",
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,px(1060),px(700),
        nullptr,nullptr,instance,nullptr);
    if(h){
        ShowWindow(h,show);UpdateWindow(h);
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0){
            if(msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN && msg.hwnd==edit){startScan();continue;}
            if(msg.message==WM_KEYDOWN && msg.wParam==VK_TAB){
                SetFocus(GetNextDlgTabItem(h,GetFocus(),GetKeyState(VK_SHIFT)<0));continue;
            }
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
    }
    for(HFONT f:{regular,smallFont,bold,heading,numeric}){
        if(f) DeleteObject(f);
    }
    UnregisterClassW(wc.lpszClassName,instance);
    if(SUCCEEDED(com)) CoUninitialize();
    return h?0:2;
}
