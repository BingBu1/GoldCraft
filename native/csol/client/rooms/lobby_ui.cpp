// SPDX-License-Identifier: GPL-3.0-or-later
#include "../runtime.hpp"
#include "lobby_ui.hpp"
#include "../../../rooms/client_api.hpp"
#include <IVGUI2Extension.h>
#include <IBaseKeyValues.h>
#include <vgui_controls/Controls.h>
#include <vgui_controls/EditablePanel.h>
#include <vgui_controls/TextEntry.h>
#include <VGUI/IEngineVGui.h>
#include <VGUI/IGameUI.h>
#include <VGUI/IPanel.h>
#include <VGUI/IVGui.h>
#include <net_api.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdarg>
#include <cwchar>
#include <string>
#include <string_view>
#include <utility>
#include "scene.hpp"

extern vgui::IEngineVGui* g_pEngineVGui;

namespace csol::client::roomsui {
namespace {
using namespace bing::rooms;
using Clock=ULONGLONG;
using Wide=std::array<wchar_t,96>;
constexpr int CanvasWidth=1280,CanvasHeight=720;
enum class Page { List,Create,Edit,Password,Address,Kick,Exit };
enum class Action { None,Back,Previous,Next,Primary,Create,Join,Confirm,Select,Map,Grade,Smaller,Bigger,
                    Edit,Transfer,Kick,Refresh,Address,Filter,Leave,ToggleLock };
struct Rect {int x,y,w,h;};
struct Hit {
    Rect r;
    Action action;
    unsigned data;
    bool Contains(int x,int y) const {return x>=r.x && y>=r.y && x<r.x+r.w && y<r.y+r.h;}
};
struct Ink {int r,g,b,a{255};};
constexpr Ink white{241,246,248},muted{160,181,201},gold{255,188,78},aqua{85,215,190},
    dim{92,116,138},ink{12,23,36},line{56,79,100},red{255,133,116};

struct Endpoint {
    Text<16> ip{};
    unsigned port{};
    bool Parse(std::string_view text) {
        auto pos=text.find(':');
        if (pos==text.npos || pos<7 || pos>=ip.size() || text.size()>21) return false;
        auto host=text.substr(0,pos);
        unsigned n{};
        auto digits=[](std::string_view x,unsigned max,unsigned& value) {
            if (x.empty() || (x.size()>1 && x[0]=='0')) return false;
            auto r=std::from_chars(x.data(),x.data()+x.size(),value);
            return r.ec==std::errc{} && r.ptr==x.data()+x.size() && value<=max;
        };
        for(int i=0;i<4;++i) {
            auto next=host.find('.');
            if ((next==host.npos)!=(i==3) || !digits(host.substr(0,next),255,n) ||
                (!i && (n==0 || n>=224))) return false;
            if (next!=host.npos) host.remove_prefix(next+1);
        }
        if (!digits(text.substr(pos+1),65535,n) || !n) return false;
        port=n;
        return Set(ip,text.substr(0,pos));
    }
};
template<std::size_t N> bool FromWide(Text<N>& out,const wchar_t* s) {
    out={};
    return WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s,-1,out.data(),int(N),nullptr,nullptr)>0;
}
template<std::size_t N> Wide ToWide(const Text<N>& value) {
    Wide text{};
    auto n=Read(value);
    if (!n.empty()) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,n.data(),int(n.size()),text.data(),int(text.size()-1));
    return text;
}
const wchar_t* ResultText(Result r) {
    switch (r) {
    case Result::Gone:return L"这个房间已经关闭，请重新选择。";
    case Result::Full:return L"房间或服务器已满，请稍后再试。";
    case Result::Denied:return L"只有房主可以执行这个操作。";
    case Result::WrongPassword:return L"房间密码不正确，请重新输入。";
    case Result::Invalid:return L"房间信息有误，请检查名称、地图和人数。";
    case Result::Busy:return L"房间正在开局，稍后可以加入。";
    case Result::NotReady:return L"还有队员没有准备好。";
    case Result::StartFailed:return L"专服未能完成地图加载，已返回大厅。";
    case Result::Kicked:return L"房主已将你移出房间。";
    case Result::Idle:return L"房间长时间没有操作，已自动离开。";
    case Result::Stopped:return L"房间已结束。";
    case Result::RateLimit:return L"操作太快，请稍后重试。";
    default:return L"";
    }
}
const wchar_t* PhaseText(Phase phase) {
    if (phase==Phase::Playing) return L"游戏中";
    if (phase==Phase::Starting) return L"载入中";
    return L"等待中";
}
const wchar_t* ConnectionText(Link link) {
    switch(link) {
    case Link::Connecting:return L"正在连接房间服务器…";
    case Link::Online:return L"大厅在线";
    case Link::ServerChanged:return L"服务器身份已改变，连接已停止。请联系服主核对。";
    case Link::Unreachable:return L"暂时连不上房间服务器，请检查网络或重试。";
    case Link::Fault:return L"房间组件初始化失败，请用启动器检查更新。";
    default:return L"请指定房间服务器的 IPv4 地址和端口。";
    }
}
IGameUI* gameUI{};
Endpoint endpoint;
Name player{};
ClientState state{};
const ClientAPI* apiLink{};
HMODULE library{};
void* session{};
bool initialized{},commandsReady{},wantOpen{},wasLaunched{},menuAdded{},loading{},inRoomGame{};
Clock disconnected{},connectAt{},nextFrame{};
Id playing{};
unsigned gamePort{};
void RequestOpen() { wantOpen=true; }
bool Connected() {
    if (!engine.pNetAPI || !engine.pNetAPI->Status) return false;
    net_status_t net{};
    engine.pNetAPI->Status(&net);
    return net.connected!=0;
}
void DestroySession() {
    if (session) apiLink->destroy(std::exchange(session,nullptr));
    state={};
    playing=0;
    gamePort=0;
    inRoomGame=false;
    disconnected=connectAt=0;
}
bool LoadComponent() {
    if (apiLink) return true;
    // Permit only the component adjacent to this installed plug-in. Never
    // use a game server resource path, a VFS mount or the DLL search PATH.
    HMODULE own{};
    wchar_t path[32768]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&library),&own)) return false;
    auto n=GetModuleFileNameW(own,path,DWORD(std::size(path)));
    if (!n || n>=std::size(path)) return false;
    std::wstring full(path,n);
    auto end=full.find_last_of(L"\\/");
    if (end==full.npos) return false;
    full.resize(end);
    end=full.find_last_of(L"\\/");
    if (end==full.npos || _wcsicmp(full.c_str()+end+1,L"plugins")) return false;
    full.resize(end);
    full+=L"\\dlls\\RoomLink.dll";
    library=LoadLibraryExW(full.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    if (!library) return false;
    auto get=reinterpret_cast<GetAPI>(GetProcAddress(library,"BingSangRoomLink"));
    if (!get || !Compatible(apiLink=get())) {
        apiLink=nullptr;
        FreeLibrary(std::exchange(library,nullptr));
        return false;
    }
    return true;
}
void Connect() {
    DestroySession();
    if (!endpoint.port) return;
    if (!LoadComponent()) {state.link=Link::Fault;return;}
    const char* raw=engine.pfnGetCvarString("name");
    player={};
    if (raw && *raw) {
        const int length=int(strnlen(raw,64));
        for(int n=(std::min)(length,int(player.size()-1));n>0;--n) {
            wchar_t tmp[64]{};
            if (MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,raw,n,tmp,63) &&
                FromWide(player,tmp) && Valid(player)) break;
        }
    }
    if (!Valid(player)) Set(player,"幸存者");
    session=apiLink->open(endpoint.ip.data(),endpoint.port,&player,nullptr);
    state.link=session?Link::Connecting:Link::Fault;
}
void Reconnect() {
    if (session && apiLink->retry(session)) {state.link=Link::Connecting;return;}
    Connect();
}
bool Submit(Request q) {
    if (!session || state.pending || state.link!=Link::Online) return false;
    q.name=player;
    if (!apiLink->submit(session,&q)) return false;
    state.pending=true;
    return true;
}
void ActionRequest(Op op,Id target=0,bool ready=false) {
    bing::rooms::Request q;
    q.op=op;q.room=state.view.current.id;q.target=target;q.ready=Byte(ready);
    Submit(q);
}

class Menu final:public IVGUI2Extension_KeyValuesCallbacks {
public:
    int GetAltitude() const override {return 0;}
    void KeyValues_LoadFromFile(void*& self,IFileSystem*&,const char*& name,const char*&,
                                const char* module,VGUI2Extension_CallbackContext* ctx) override {
        if (!self || !module || !name || !ctx->IsPost || !ctx->pRealReturnValue ||
            !*static_cast<bool*>(ctx->pRealReturnValue) || _stricmp(module,"GameUI") ||
            (_stricmp(name,"resource/GameMenu.res") && _stricmp(name,"resource\\GameMenu.res"))) return;
        auto* root=static_cast<IBaseKeyValues*>(self);
        if (auto* child=root->FindKey("GameMenu",false)) root=reinterpret_cast<IBaseKeyValues*>(child);
        auto* first=reinterpret_cast<IBaseKeyValues*>(root->GetFirstSubKey());
        if (!first) return;
        IBaseKeyValues* quit{};
        for (auto* row=first;row;row=reinterpret_cast<IBaseKeyValues*>(row->GetNextKey())) {
            const auto* cmd=row->GetString("command","");
            if (!_stricmp(cmd,"engine bs_rooms")) {menuAdded=true;return;}
            if (!_stricmp(cmd,"Quit") && !row->GetInt("OnlyInGame",0) && !row->GetNextKey()) quit=row;
        }
        auto* entry=reinterpret_cast<IBaseKeyValues*>(root->CreateNewKey());
        if (!entry) return;
        // The host preserves custom entries and owns all KeyValues memory.
        // When Quit is the final stock row, keep it last.
        if (quit && !_stricmp(quit->GetString("label",""),"#GameUI_GameMenu_Quit")) {
            entry->SetString("label","#GameUI_GameMenu_Quit");
            entry->SetString("command","Quit");
            entry=quit;
        }
        entry->SetString("label","#BingSang_RoomLobby");
        entry->SetString("command","engine bs_rooms");
        entry->SetInt("notmulti",1);
        menuAdded=true;
    }
} menu;

class Entry final:public vgui::TextEntry {
    vgui::HFont font_{};
    void Style() {
        if (font_) SetFont(font_);
        SetBgColor(::Color(9,18,29,255));
        SetFgColor(::Color(240,246,249,255));
        SetSelectionTextColor(::Color(255,255,255,255));
        SetSelectionBgColor(::Color(50,95,133,255));
        SetSelectionUnfocusedBgColor(::Color(40,66,86,255));
        SetBorder(nullptr);
    }
public:
    Entry(vgui::Panel* parent,const char* name):TextEntry(parent,name){}
    void ApplySchemeSettings(vgui::IScheme* scheme) override {
        TextEntry::ApplySchemeSettings(scheme);
        Style();
    }
    void Face(vgui::HFont font) {font_=font;Style();}
};

class LobbyPanel final:public vgui::EditablePanel {
    static constexpr unsigned Visible=8;
    std::array<Hit,80> hits_{};
    unsigned hitCount_{};
    std::array<vgui::HFont,6> fonts_{};
    std::array<int,6> height_{};
    Skyline skyline_;
    Entry *title_{},*password_{},*address_{};
    Page page_{Page::List};
    std::array<unsigned,MaxRooms> filtered_{};
    std::array<Wide,MaxMembers> players_{};
    std::array<Wide,MaxRooms> rooms_{};
    Wide currentTitle_{},notice_{},nickname_{};
    unsigned visibleCount_{},offset_{},map_{},grade_{1},limit_{10};
    bool openOnly_{},ready_{},allReady_{},clearLock_{};
    int width_{},heightPx_{},left_{},top_{},mx_{-1},my_{-1};
    float scale_{1};
    Id selected_{},target_{},shownRoom_{},seenReply_{};
    Result seenResult_{};
    Clock until_{};
    vgui::VPanelHandle previous_;
    const Listing* Selected() const {
        if (state.view.current.id) return &state.view.current;
        for(unsigned i=0;i<visibleCount_;++i) {
            const auto& row=state.view.list[filtered_[i]];
            if (row.id==selected_) return &row;
        }
        return nullptr;
    }
    unsigned Rows() const {return state.view.current.id?state.view.count:visibleCount_;}
    bool Leader() const {return state.view.current.id && state.view.current.leader==state.view.self;}
    int X(int x) const {return left_+int(std::lround(float(x)*scale_));}
    int Y(int y) const {return top_+int(std::lround(float(y)*scale_));}
    int Px(int n) const {return (std::max)(1,int(std::lround(n*scale_)));}
    void SetInk(Ink c) {vgui::surface()->DrawSetColor(c.r,c.g,c.b,c.a);}
    void Box(int x,int y,int w,int h,Ink c) {
        SetInk(c);vgui::surface()->DrawFilledRect(X(x),Y(y),X(x+w),Y(y+h));
    }
    void Border(int x,int y,int w,int h,Ink c) {
        SetInk(c);vgui::surface()->DrawOutlinedRect(X(x),Y(y),X(x+w),Y(y+h));
    }
    void Stroke(int x,int y,int x2,int y2,Ink c) {
        SetInk(c);vgui::surface()->DrawLine(X(x),Y(y),X(x2),Y(y2));
    }
    void Label(int x,int y,int width,int f,Ink c,const wchar_t* text,int align=0) {
        if (!text || !*text || !fonts_[f]) return;
        auto* s=vgui::surface();
        int w{},h{};
        s->GetTextSize(fonts_[f],text,w,h);
        int limit=Px(width);
        Wide cut{};
        if (w>limit) {
            auto size=(std::min)(std::wcslen(text),cut.size()-2);
            std::copy_n(text,size,cut.data());
            while (w>limit && size>0) {
                --size;
                if (size && cut[size-1]>=0xd800 && cut[size-1]<=0xdbff) --size;
                cut[size]=L'…';cut[size+1]=0;
                s->GetTextSize(fonts_[f],cut.data(),w,h);
            }
            text=cut.data();
        }
        s->DrawSetTextFont(fonts_[f]);
        s->DrawSetTextColor(c.r,c.g,c.b,c.a);
        s->DrawSetTextPos(X(x)+(align==1?(limit-w)/2:align==2?limit-w:0),Y(y)-height_[f]/2);
        s->DrawPrintText(text,int(std::wcslen(text)));
    }
    void Value(int x,int y,int width,int f,Ink c,const wchar_t* format,...) {
        Wide text{};
        va_list args;
        va_start(args,format);
        _vsnwprintf_s(text.data(),text.size(),_TRUNCATE,format,args);
        va_end(args);
        Label(x,y,width,f,c,text.data());
    }
    bool Hot(Rect r) const {return Hit{r,Action::None,0}.Contains(mx_,my_);}
    void Region(Rect r,Action action,unsigned data=0) {
        if (hitCount_<hits_.size()) hits_[hitCount_++]={r,action,data};
    }
    void Button(Rect r,const wchar_t* label,Action action,bool primary=false,bool enabled=true,unsigned data=0,bool selected=false) {
        bool hover=enabled && Hot(r);
        auto color=primary?(hover?Ink{255,204,115}:Ink{246,164,54}):
            selected?Ink{48,82,102}:hover?Ink{55,79,99}:Ink{31,49,68};
        if (!enabled) color={27,40,54};
        Box(r.x,r.y,r.w,r.h,color);
        Border(r.x,r.y,r.w,r.h,primary && enabled?Ink{255,210,124}:selected?gold:hover?muted:line);
        if (primary && enabled) Box(r.x+1,r.y+1,r.w-2,2,{255,224,150,145});
        Label(r.x+6,r.y+r.h/2,r.w-12,primary?3:2,enabled?(primary?ink:selected?gold:white):dim,label,1);
        if (enabled) Region(r,action,data);
    }
    void Lock(int x,int y) {
        Border(x+3,y,8,10,gold);Box(x,y+6,14,11,gold);Box(x+6,y+9,2,5,ink);
    }
    void Notice(const wchar_t* text) {
        wcsncpy_s(notice_.data(),notice_.size(),text,_TRUNCATE);
        until_=GetTickCount64()+4800;
    }
    void Sizes() {
        int w{},h{};vgui::surface()->GetScreenSize(w,h);
        if (w==width_ && h==heightPx_) return;
        width_=w;heightPx_=h;
        SetBounds(0,0,w,h);
        scale_=(std::max)(.3f,(std::min)(float(w)/CanvasWidth,float(h)/CanvasHeight));
        left_=(w-Px(CanvasWidth))/2;
        top_=(h-Px(CanvasHeight))/2;
        constexpr int sizes[]{17,20,22,26,32,43};
        auto* s=vgui::surface();
        for (int i=0;i<6;++i) {
            auto face=s->CreateFont();
            auto size=(std::max)(10,Px(sizes[i]));
            if (!s->AddGlyphSetToFont(face,"Microsoft YaHei",size,i>=3?700:450,0,0,vgui::ISurface2::FONTFLAG_ANTIALIAS))
                face=vgui::scheme()->GetIScheme(GetScheme())->GetFont("Default",false);
            fonts_[i]=face;
            height_[i]=s->GetFontTall(face);
        }
        Position();
    }
    void Position() {
        auto place=[&](Entry* edit,Rect r,bool show){
            edit->SetBounds(X(r.x),Y(r.y),Px(r.w),Px(r.h));
            edit->Face(fonts_[2]);
            edit->SetVisible(show);
            edit->SetKeyBoardInputEnabled(show);
            edit->SetMouseInputEnabled(show);
        };
        const bool form=page_==Page::Create || page_==Page::Edit;
        place(title_,{725,226,378,39},form);
        place(password_,form?Rect{725,470,378,39}:Rect{430,341,420,40},(form && !clearLock_) || page_==Page::Password);
        place(address_,{430,341,420,40},page_==Page::Address);
    }
    void Screen(Page page) {
        hitCount_=0;
        page_=page;
        notice_={};
        password_->SetText(L"");
        Position();
        if (page==Page::Password) password_->RequestFocus();
        else if (page==Page::Address) address_->RequestFocus();
        else if (page==Page::Create || page==Page::Edit) title_->RequestFocus();
        else RequestFocus();
        Repaint();
    }
    void BeginSettings(bool edit) {
        if (state.link!=Link::Online || state.pending) return;
        const auto& r=state.view.current;
        if (edit) {
            if (!Leader() || r.phase!=Phase::Waiting) return;
            map_=r.map;grade_=r.grade;limit_=r.limit;
            title_->SetText(currentTitle_.data());
        } else {
            if (r.id) return;
            map_=0;
            while (map_<std::size(Maps) && !state.view.grades[map_]) ++map_;
            if (map_>=std::size(Maps)) {Notice(L"当前没有可用地图。");return;}
            grade_=1;limit_=10;
            title_->SetText(L"大灾变小队");
        }
        clearLock_=false;
        Screen(edit?Page::Edit:Page::Create);
        title_->SelectAllText(true);
    }
    void Join() {
        const auto* r=Selected();
        if (!r || state.view.current.id || state.pending || r->phase==Phase::Starting || r->count>=r->limit) return;
        if (r->locked && page_!=Page::Password) {Screen(Page::Password);return;}
        Request q;q.op=Op::Join;q.room=r->id;
        Wide password{};
        password_->GetText(password.data(),sizeof(password));
        if (r->locked && (!FromWide(q.password,password.data()) || !Valid(q.password))) {
            Notice(L"请输入密码，最多 32 个 UTF-8 字节。");return;
        }
        if (Submit(q)) password_->SetText(L"");
        SecureZeroMemory(password.data(),sizeof(password));
        SecureZeroMemory(q.password.data(),q.password.size());
    }
    void Confirm() {
        if (page_==Page::Address) {
            Wide text{};Text<32> address{};
            address_->GetText(text.data(),sizeof(text));
            if (!FromWide(address,text.data()) || !endpoint.Parse(Read(address))) {Notice(L"请输入有效的 IPv4 地址和端口。");return;}
            Connect();seenReply_=0;seenResult_=Result::Ok;Screen(Page::List);
            nickname_=ToWide(player);
            return;
        }
        if (state.pending || state.link!=Link::Online) return;
        if (page_==Page::Kick) {ActionRequest(Op::Kick,target_);Screen(Page::List);return;}
        if (page_==Page::Password) {Join();return;}
        if (page_==Page::Exit) {ActionRequest(Op::Leave);Screen(Page::List);return;}
        if (page_!=Page::Create && page_!=Page::Edit) return;
        Request q;
        q.op=page_==Page::Edit?Op::Change:Op::Create;
        q.room=state.view.current.id;
        q.map=Byte(map_);q.grade=Byte(grade_);q.limit=Byte(limit_);
        q.unlock=Byte(q.op==Op::Change && clearLock_);
        Wide name{},password{};
        title_->GetText(name.data(),sizeof(name));
        password_->GetText(password.data(),sizeof(password));
        if (!FromWide(q.title,name.data()) || !Valid(q.title)) {Notice(L"房名不能为空，最多 13 个汉字或 39 个英文字母。");return;}
        if (!FromWide(q.password,password.data()) || !Valid(q.password,true)) {Notice(L"密码最多 32 个 UTF-8 字节。");return;}
        if (q.limit<state.view.current.count) {Notice(L"人数上限不能低于当前人数。");return;}
        if (Submit(q)) password_->SetText(L"");
        SecureZeroMemory(password.data(),sizeof(password));
        SecureZeroMemory(q.password.data(),q.password.size());
    }
    void Back() {
        if (page_!=Page::List) {Screen(Page::List);return;}
        if (state.view.current.id) {
            if (state.view.current.phase==Phase::Starting || state.view.count>1) Screen(Page::Exit);
            else ActionRequest(Op::Leave);
            return;
        }
        Hide();
        DestroySession();
    }
    void Click(Action action,unsigned value=0,bool dbl=false) {
        if (!IsVisible()) return;
        if (action==Action::Back) {if (!state.pending) Back();return;}
        if (action==Action::Address) {Screen(Page::Address);return;}
        if (action==Action::Refresh) {
            if (!endpoint.port) {Screen(Page::Address);return;}
            Reconnect();nickname_=ToWide(player);seenReply_=0;seenResult_=Result::Ok;
            return;
        }
        if (action==Action::Confirm) {Confirm();return;}
        if (state.pending || state.link!=Link::Online) return;
        auto& v=state.view;
        switch(action) {
        case Action::Previous:offset_=offset_>=Visible?offset_-Visible:0;break;
        case Action::Next:if (offset_+Visible<Rows()) offset_+=Visible;break;
        case Action::Filter:openOnly_=!openOnly_;offset_=0;Rebuild();break;
        case Action::Select:
            if (v.current.id) {if (value!=v.self) target_=value;}
            else {selected_=value;if (dbl) Join();}
            break;
        case Action::Join:Join();break;
        case Action::Edit:BeginSettings(true);break;
        case Action::Create:BeginSettings(false);break;
        case Action::ToggleLock:
            if (page_==Page::Edit && Leader() && v.current.locked) {
                clearLock_=!clearLock_;
                password_->SetText(L"");
                Position();
                if (clearLock_) RequestFocus();else password_->RequestFocus();
            }
            break;
        case Action::Map:
            if (value<std::size(Maps) && v.grades[value]) {map_=value;grade_=(std::min)(grade_,unsigned(v.grades[value]));}
            break;
        case Action::Grade:if (value && value<=v.grades[map_]) grade_=value;break;
        case Action::Smaller:if (limit_>(std::max)(1u,unsigned(v.current.count))) --limit_;break;
        case Action::Bigger:if (limit_<MaxMembers) ++limit_;break;
        case Action::Transfer:if (target_ && Leader()) ActionRequest(Op::Transfer,target_);break;
        case Action::Kick:if (target_ && Leader()) Screen(Page::Kick);break;
        case Action::Primary:
            if (!v.current.id) {if (Selected()) Join();else BeginSettings(false);}
            else if (v.current.phase==Phase::Waiting) {
                if (!Leader()) ActionRequest(Op::Ready,0,!ready_);
                else if (allReady_) ActionRequest(Op::Start);
                else Notice(L"请等待其他队员准备。");
            }
            break;
        default:break;
        }
        Repaint();
    }
    void Pointer(bool dbl) {
        for (unsigned n=hitCount_;n>0;--n) {
            auto hit=hits_[n-1];
            if (hit.Contains(mx_,my_)) { Click(hit.action,hit.data,dbl);return; }
        }
    }
    void Rebuild() {
        const auto& v=state.view;
        const auto& current=v.current;
        if (current.id!=shownRoom_) {
            shownRoom_=current.id;
            selected_=target_=offset_=0;
            if (page_!=Page::Address) Screen(Page::List);
        }
        visibleCount_=0;
        if (current.id) {
            currentTitle_=ToWide(current.title);
            ready_=false;allReady_=true;
            bool exists=false;
            for (unsigned i=0;i<v.count;++i) {
                const auto& p=v.players[i];
                players_[i]=ToWide(p.name);
                if (p.id==target_) exists=true;
                if (p.id==v.self) ready_=p.ready!=0;
                if (p.id!=current.leader && !p.ready) allReady_=false;
            }
            if (!exists) target_=0;
            if ((page_==Page::Kick && (!Leader() || !target_)) ||
                (page_==Page::Edit && (!Leader() || current.phase!=Phase::Waiting))) Screen(Page::List);
        } else {
            for(unsigned i=0;i<v.count;++i) {
                const auto& r=v.list[i];
                if (openOnly_ && (r.phase==Phase::Starting || r.count>=r.limit || r.locked)) continue;
                filtered_[visibleCount_++]=i;
                rooms_[i]=ToWide(r.title);
            }
            if (!Selected()) {
                if (page_==Page::Password) {Screen(Page::List);Notice(ResultText(Result::Gone));}
                selected_=visibleCount_?v.list[filtered_[0]].id:0;
            }
        }
        if (offset_>=Rows()) offset_=Rows()?(Rows()-1)/Visible*Visible:0;
        if (v.reply!=seenReply_ || v.result!=seenResult_) {
            seenReply_=v.reply;seenResult_=v.result;
            if (v.result!=Result::Ok) Notice(ResultText(v.result));
            else if (page_==Page::Edit) Screen(Page::List);
            else notice_={};
        }
    }

    void Header() {
        auto* surface=vgui::surface();
        SetInk({8,17,27});surface->DrawFilledRect(0,0,width_,heightPx_);
        SetInk({35,63,86});surface->DrawFilledRectFade(0,0,width_,heightPx_,195,0,false);
        for(int i=0;i<31;++i) Stroke(i*64-450,88,i*64+42,720,{16,31,46});
        Box(0,0,1280,88,{10,21,33});
        Box(0,86,1280,2,{46,67,85});
        for(int i=0;i<3;++i) {
            int x=52+i*14;
            for(int k=0;k<9;++k) Stroke(x+k,60,x+19+k,25,gold);
        }
        Label(122,44,140,5,white,L"大灾变");
        Label(280,45,180,3,gold,L"房间大厅");
        Box(257,30,1,30,line);
        const bool online=state.link==Link::Online;
        Box(888,40,8,8,online?aqua:gold);
        Label(907,44,110,1,online?aqua:muted,online?L"已连接":state.link==Link::Connecting?L"连接中":L"未连接");
        Box(1009,30,1,29,line);
        Label(1026,44,196,2,white,nickname_[0]?nickname_.data():L"幸存者",2);
    }
    void Empty() {
        const bool online=state.link==Link::Online;
        const Ink color=online?Ink{73,118,145}:dim;
        const int x=423,y=312;
        Border(x-24,y-24,49,49,color);
        Border(x-17,y-17,35,35,color);
        for(int dir:{-1,1}) {
            Box(x+dir*26-8,y-1,16,3,color);
            Box(x-1,y+dir*26-8,3,16,color);
        }
        Box(x-3,y-3,7,7,gold);
        Label(68,392,710,4,white,online?(openOnly_?L"暂无公开空位":L"还没有人创建房间"):
            state.link==Link::Connecting?L"正在连接大厅":L"暂时无法进入大厅",1);
        Label(68,434,710,2,muted,online?(openOnly_?L"取消筛选，查看所有房间":L"创建房间，独自出发或等待队友加入。"):
            ConnectionText(state.link),1);
    }
    void Directory() {
        const auto& v=state.view;
        const auto& r=v.current;
        const bool online=state.link==Link::Online;
        const bool idle=online && !state.pending;
        const bool inside=r.id!=0;
        Box(48,116,754,474,{15,29,43,250});
        Border(48,116,754,474,line);
        Box(48,116,754,55,{33,53,73});
        Box(48,116,5,55,gold);
        if (inside) {
            Value(70,144,610,3,white,L"%02u    %ls",unsigned(r.number),currentTitle_.data());
            Value(700,144,90,2,muted,L"%u / %u",unsigned(r.count),unsigned(r.limit));
        } else {
            Label(70,144,176,3,white,L"房间列表");
            if (online) Value(182,144,160,1,muted,L"%u / %u 间",unsigned(v.count),unsigned(v.capacity));
            if (online) {
                Border(636,137,15,15,muted);
                if (openOnly_) Box(639,140,9,9,gold);
                Label(661,144,117,1,Hot({630,128,155,34})?white:muted,L"只看公开空位");
                Region({628,127,160,35},Action::Filter);
            }
        }
        Box(49,171,752,39,{22,37,52});
        Label(71,191,49,1,muted,inside?L"序号":L"编号");
        Label(139,191,150,1,muted,inside?L"队员名称":L"房间名称");
        if (!inside) {
            Label(381,191,134,1,muted,L"地图");
            Label(571,191,60,1,muted,L"难度");
            Label(636,191,60,1,muted,L"人数");
        } else Label(555,191,110,1,muted,L"身份");
        Label(712,191,84,1,muted,L"状态");
        for(unsigned i=0;i<Visible && Rows();++i) {
            int y=210+int(i)*47;
            if (i%2) Box(49,y,752,47,{18,34,49});
            Box(66,y+46,718,1,{41,59,76,152});
            if (offset_+i>=Rows()) continue;
            int mid=y+23;
            unsigned index=offset_+i;
            auto id=inside?v.players[index].id:v.list[filtered_[index]].id;
            Rect rect{49,y,752,46};
            bool chosen=id==(inside?target_:selected_);
            if (chosen || Hot(rect)) {
                Box(rect.x,y,rect.w,46,chosen?Ink{42,70,91}:Ink{31,50,70});
                Box(rect.x,y,3,46,chosen?gold:muted);
            }
            Region(rect,Action::Select,id);
            if (inside) {
                const auto& p=v.players[index];
                bool owner=p.id==r.leader,self=p.id==v.self;
                Value(72,mid,45,2,muted,L"%02u",index+1);
                Label(139,mid,301,2,self?gold:white,players_[index].data());
                if (self) Label(457,mid,64,1,gold,L"自己");
                Label(555,mid,90,1,owner?gold:muted,owner?L"房主":L"队员");
                Label(687,mid,96,1,owner || p.ready?aqua:muted,r.phase==Phase::Starting?L"载入中":
                    owner?L"带队":p.ready?L"已准备":L"未准备",1);
            } else {
                unsigned slot=filtered_[index];
                const auto& row=v.list[slot];
                Value(72,mid,45,2,muted,L"%02u",unsigned(row.number));
                if (row.locked) Lock(120,mid-9);
                Label(139,mid,225,2,chosen?gold:white,rooms_[slot].data());
                Label(381,mid,181,1,white,Maps[row.map].title);
                Value(571,mid,58,1,muted,L"%u 档",unsigned(row.grade));
                Value(636,mid,72,1,white,L"%u/%u",unsigned(row.count),unsigned(row.limit));
                Label(712,mid,84,1,row.phase==Phase::Playing?gold:row.phase==Phase::Waiting?aqua:muted,PhaseText(row.phase));
            }
        }
        if (!Rows()) Empty();
        if (Rows()>Visible) {
            Button({520,604,42,32},L"<",Action::Previous,false,offset_>0);
            Value(579,620,70,1,muted,L"%u / %u",offset_/Visible+1,(Rows()+Visible-1)/Visible);
            Button({635,604,42,32},L">",Action::Next,false,offset_+Visible<Rows());
        }
        if (inside && Leader() && r.phase==Phase::Waiting) {
            Button({48,604,122,36},L"房间设置",Action::Edit,false,idle);
            Button({181,604,122,36},L"转让房主",Action::Transfer,false,idle && target_);
            Button({314,604,122,36},L"移出队员",Action::Kick,false,idle && target_);
        } else if (online) {
            Label(49,620,455,1,muted,inside?L"等待房主开始游戏":L"列表自动更新，可双击房间加入。");
        }
    }
    void Detail() {
        const auto& v=state.view;
        const auto* r=Selected();
        const bool online=state.link==Link::Online;
        const bool inside=v.current.id!=0;
        const bool idle=online && !state.pending;
        Box(822,116,410,474,{19,35,50});
        Border(822,116,410,474,line);
        skyline_.Draw(X(823),Y(117),X(1231),Y(309));
        Label(845,142,237,1,white,r?L"任务区域":L"冰桑行动组");
        if (r) Value(1127,142,89,1,white,L"NO. %02u",unsigned(r->number));
        Label(845,274,362,4,white,r?Maps[r->map].title:L"大灾变行动");
        Box(845,309,55,3,gold);
        if (r) {
            const wchar_t* owner=L"";
            if (inside) for(unsigned i=0;i<v.count;++i) if (v.players[i].id==r->leader) owner=players_[i].data();
            Label(846,344,115,1,muted,inside?L"房主":L"进入条件");
            Label(948,344,258,2,white,inside?owner:r->locked?L"需要密码":L"公开房间",2);
            Label(846,387,94,1,muted,L"难度");
            for(unsigned i=0;i<v.grades[r->map];++i)
                Box(1206-int(v.grades[r->map]-i)*25,382,20,10,i<r->grade?gold:line);
            Value(982,387,54,1,gold,L"%u 档",unsigned(r->grade));
            Label(846,430,108,1,muted,L"队伍人数");
            Value(1122,430,92,2,white,L"%02u / %02u",unsigned(r->count),unsigned(r->limit));
            Box(845,457,362,1,line);
            Label(846,482,360,1,muted,inside?(Leader()?(allReady_?L"队员已就绪，可以开始行动。":L"等所有队员准备后即可开始。"):
                ready_?L"你已准备，等待房主开始。":L"准备好后请点击下方按钮。"):
                r->phase==Phase::Playing?L"本局已经开始，可以中途加入。":r->count==r->limit?L"房间已满。":L"选好房间后即可加入。");
            bool waiting=r->phase==Phase::Waiting;
            if (inside) Button({845,511,362,56},waiting?(Leader()?L"开始游戏":ready_?L"取消准备":L"准备"):
                    r->phase==Phase::Starting?L"正在启动专服…":L"正在进入游戏…",Action::Primary,true,idle && waiting && (!Leader() || allReady_));
            else Button({845,511,362,56},r->count>=r->limit?L"房间已满":r->phase==Phase::Starting?L"正在载入…":L"加入房间",
                    Action::Join,true,idle && r->count<r->limit && r->phase!=Phase::Starting);
        } else {
            Label(846,354,356,3,white,online?L"组建行动小队":L"房间服务");
            if (online) {
                unsigned count=0;for(auto g:v.grades) if(g) ++count;
                Value(846,400,356,2,muted,L"可选择 %u 种地图与玩法",count);
                Label(846,436,356,1,muted,L"设置玩法、难度和人数，可使用密码。");
                Label(846,465,356,1,muted,L"单人也能直接开始。");
                Button({845,511,362,56},L"创建房间",Action::Create,true,idle && v.count<v.capacity);
            } else {
                Label(846,400,356,2,muted,state.link==Link::Connecting?L"正在建立连接…":L"通过启动器进入或手动填写地址。");
                Button({845,511,362,56},endpoint.port?L"重新连接":L"填写地址",Action::Refresh,true,state.link!=Link::Connecting);
            }
        }
        if (!inside && r) Button({981,606,251,52},L"创建房间",Action::Create,false,idle && v.count<v.capacity);
        if (!inside && !online && state.link!=Link::Connecting) Button({981,606,251,52},L"更换地址",Action::Address);
    }
    void Form() {
        bool edit=page_==Page::Edit;
        Box(140,70,1000,582,{17,32,48});
        Border(140,70,1000,582,{99,126,147});
        Box(140,70,1000,58,{35,56,76});Box(140,70,5,58,gold);
        Label(170,99,360,4,white,edit?L"房间设置":L"创建房间");
        Label(171,159,200,2,muted,L"选择地图和玩法");
        Box(689,153,1,460,line);
        for(unsigned i=0;i<std::size(Maps);++i) {
            int col=i/10,row=i%10;
            Rect rect{170+col*251,188+row*43,240,38};
            const bool available=state.view.grades[i]!=0;
            Button(rect,Maps[i].title,Action::Map,false,available,i,map_==i);
        }
        Label(725,158,380,2,gold,Maps[map_].title);
        Label(725,201,160,1,muted,L"房间名称");
        Border(724,225,380,41,line);
        Label(725,291,220,1,muted,L"难度");
        for(unsigned i=1;i<=state.view.grades[map_];++i) {
            wchar_t name[]{wchar_t(L'0'+i),0};
            Button({725+int(i-1)*54,313,47,40},name,Action::Grade,false,true,i,i==grade_);
        }
        Label(725,395,140,1,muted,L"人数上限");
        Button({912,373,44,42},L"−",Action::Smaller,false,limit_>(std::max)(1u,unsigned(state.view.current.count)));
        Value(974,395,76,2,white,L"%02u 人",limit_);
        Button({1059,373,44,42},L"+",Action::Bigger,false,limit_<MaxMembers);
        if (edit && state.view.current.locked) {
            Label(725,448,253,1,muted,clearLock_?L"房间密码":L"新密码    留空保留原密码");
            Button({981,429,122,34},clearLock_?L"保留密码":L"取消密码",Action::ToggleLock,false,!state.pending);
        } else Label(725,448,380,1,muted,L"房间密码    留空可公开加入");
        Border(724,469,380,41,line);
        if (clearLock_) Label(739,489,350,1,aqua,L"保存后，任何玩家都可以加入。");
        if (until_>GetTickCount64()) Label(725,538,380,1,red,notice_.data());
        else if (edit) Label(725,538,380,1,muted,L"变更设置后，队员需要重新准备。");
        Button({725,568,147,51},L"取消",Action::Back,false,!state.pending);
        Button({883,568,220,51},edit?L"保存设置":L"确认创建",Action::Confirm,true,!state.pending);
    }
    void Prompt() {
        bool address=page_==Page::Address,lock=page_==Page::Password,kick=page_==Page::Kick;
        Box(391,217,498,302,{19,34,50});
        Border(391,217,498,302,{92,116,136});
        Box(391,217,498,59,{35,56,76});Box(391,217,5,59,gold);
        Label(428,246,424,3,white,address?L"房间服务器":lock?L"加入加密房间":kick?L"移出队员":L"离开房间");
        Label(430,309,420,2,muted,address?L"请填写 IPv4 和端口，例如 127.0.0.1:27015":lock?L"请输入房间密码":
            kick?L"确定将选中的队员移出房间吗？":L"确定离开当前房间并返回大厅吗？");
        if (address || lock) Border(429,340,422,42,line);
        if (kick) for(unsigned i=0;i<state.view.count;++i)
            if (target_==state.view.players[i].id) Label(430,362,420,3,gold,players_[i].data());
        if (until_>GetTickCount64()) Label(430,407,420,1,red,notice_.data());
        Button({430,439,171,48},L"取消",Action::Back,false,!state.pending);
        Button({616,439,234,48},address?L"连接大厅":lock?L"确认加入":kick?L"确认移出":L"离开房间",Action::Confirm,true,!state.pending);
    }

public:
    LobbyPanel():EditablePanel(nullptr,"BingSangRoomLobby") {
        SetAutoDelete(false);
        SetParent(g_pEngineVGui->GetPanel(vgui::PANEL_GAMEUIDLL));
        SetPaintBackgroundEnabled(false);
        SetPaintBorderEnabled(false);
        SetCursor(vgui::dc_arrow);
        MakePopup(false);
        SetVisible(false);
        title_=new Entry(this,"RoomTitle");
        password_=new Entry(this,"RoomPassword");
        address_=new Entry(this,"RoomAddress");
        title_->SetMaximumCharCount(int(Title{}.size()-1));
        password_->SetMaximumCharCount(int(Password{}.size()-1));
        address_->SetMaximumCharCount(21);
        password_->SetTextHidden(true);
        title_->SetAllowNonAsciiCharacters(true);
        password_->SetAllowNonAsciiCharacters(true);
        title_->SetTabPosition(1);
        password_->SetTabPosition(2);
        address_->SetTabPosition(3);
        Sizes();
    }
    ~LobbyPanel() override {
        Hide();
        skyline_.Release();
    }
    void Show() {
        if (!IsVisible()) {
            previous_=vgui::input()->GetAppModalSurface();
            SetVisible(true);
            SetKeyBoardInputEnabled(true);
            SetMouseInputEnabled(true);
            vgui::input()->SetAppModalSurface(GetVPanel());
            seenReply_=0;seenResult_=Result::Ok;
            nickname_=ToWide(player);
            Sizes();
            Screen(Page::List);
            Rebuild();
        }
        MoveToFront();
        vgui::surface()->MovePopupToFront(GetVPanel());
        int x{},y{};
        vgui::input()->GetCursorPosition(x,y);
        ScreenToLocal(x,y);
        OnCursorMoved(x,y);
        Repaint();
    }
    void Hide() {
        if (vgui::input()->GetAppModalSurface()==GetVPanel()) {
            vgui::input()->ReleaseAppModalSurface();
            if (previous_.Get()) vgui::input()->SetAppModalSurface(previous_.Get());
        }
        previous_=vgui::VPANEL(0);
        password_->SetText(L"");
        SetKeyBoardInputEnabled(false);
        SetMouseInputEnabled(false);
        SetVisible(false);
    }
    void Update(bool changed) {
        if (!IsVisible()) return;
        Sizes();
        if (changed) {
            if (state.link!=Link::Online && page_!=Page::List && page_!=Page::Address)
                Screen(Page::List);
            Rebuild();
        }
        auto* selected=Selected();
        skyline_.Prepare(selected?selected->map+1:0);
        // At startup the game's own menu can become a popup after this
        // panel is shown. Keep the modal above it, leaving nested dialogs alone.
        auto* s=vgui::surface();
        if (vgui::input()->GetAppModalSurface()==GetVPanel()) {
            const int count=s->GetPopupCount();
            if (count && s->GetPopup(count-1)!=GetVPanel()) {
                auto top=s->GetPopup(count-1);
                if (top && !vgui::ipanel()->HasParent(top,GetVPanel()))
                    s->MovePopupToFront(GetVPanel());
            }
        }
        if (changed || (until_ && GetTickCount64()>=until_)) {
            if (GetTickCount64()>=until_) until_=0;
            Repaint();
        }
    }
    void OnCursorMoved(int x,int y) override {
        // Panel::InternalCursorMoved already converts the coordinates to
        // panel-local pixels. OS cursor coordinates can differ under DPI scaling.
        mx_=int((x-left_)/scale_);my_=int((y-top_)/scale_);
        Repaint();
    }
    void OnCursorExited() override {mx_=my_=-1;Repaint();}
    void OnMousePressed(vgui::MouseCode code) override {
        if (code==vgui::MOUSE_LEFT) Pointer(false);
    }
    void OnMouseDoublePressed(vgui::MouseCode code) override {
        if (code==vgui::MOUSE_LEFT && page_==Page::List) Pointer(true);
    }
    void OnMouseWheeled(int delta) override {
        if (page_==Page::List && delta) Click(delta>0?Action::Previous:Action::Next);
    }
    void OnKeyCodeTyped(vgui::KeyCode code) override {
        if (code==vgui::KEY_ESCAPE) Click(Action::Back);
        else if (code==vgui::KEY_ENTER || code==vgui::KEY_PAD_ENTER) {
            if (page_==Page::List && state.link!=Link::Online) Click(Action::Refresh);
            else Click(page_==Page::List?Action::Primary:Action::Confirm);
        } else EditablePanel::OnKeyCodeTyped(code);
    }
    void Paint() override {
        hitCount_=0;
        Header();
        Directory();
        Detail();
        Button({48,655,178,46},state.view.current.id?L"离开房间":L"返回主菜单",Action::Back,false,!state.pending);
        if (until_>GetTickCount64() && notice_[0]) Label(248,679,692,1,red,notice_.data());
        else if (state.pending) Label(248,679,684,1,muted,L"正在等待服务器确认…");
        else Label(248,679,690,1,dim,L"ESC  返回      ENTER  确认");
        if (page_!=Page::List) {
            hitCount_=0;
            SetInk({0,7,14,183});
            vgui::surface()->DrawFilledRect(0,0,width_,heightPx_);
            if (page_==Page::Create || page_==Page::Edit) Form();
            else Prompt();
        }
    }
};
vgui::DHANDLE<LobbyPanel> panel;

void ReadLaunchOptions() {
    if (wasLaunched) return;
    wasLaunched=true;
    int n{};
    auto** args=CommandLineToArgvW(GetCommandLineW(),&n);
    if (!args) return;
    for (int i=1;i<n;++i) if (!_wcsicmp(args[i],L"-bsrooms")) {
        Text<32> value{};
        if (i+1<n && FromWide(value,args[i+1])) endpoint.Parse(Read(value));
        wantOpen=true;
        break;
    }
    LocalFree(args);
}
void Status() {
    engine.Con_Printf("[Rooms] menu=%d initialized=%d visible=%d link=%u room=%u phase=%u players=%u playing=%u connected=%d loading=%d\n",
        int(menuAdded),int(initialized),int(panel.Get() && panel->IsVisible()),unsigned(state.link),
        state.view.current.id,unsigned(state.view.current.phase),unsigned(state.view.count),playing,int(Connected()),int(loading));
}
void ShowLobby() {
    if (gameUI && !gameUI->IsGameUIActive()) gameUI->ActivateGameUI();
    if (!panel.Get()) panel=new LobbyPanel;
    panel->Show();
}
void ReturnToLobby() {
    if (state.view.current.id && !state.pending) ActionRequest(Op::Leave);
    playing=0;gamePort=0;inRoomGame=false;disconnected=connectAt=0;
    ShowLobby();
}
} // namespace

void Register(IVGUI2Extension* extension) {extension->RegisterKeyValuesCallbacks(&menu);}
void Unregister(IVGUI2Extension* extension) {extension->UnregisterKeyValuesCallbacks(&menu);}
void InitCommands() {
    if (commandsReady) return;
    commandsReady=true;
    engine.pfnAddCommand("bs_rooms",RequestOpen);
    engine.pfnAddCommand("bs_rooms_status",Status);
}
void Initialize() {
    static wchar_t label[]=L"房间大厅";
    vgui::localize()->AddString("BingSang_RoomLobby",label,"CSOLSupport");
    const auto module=GetModuleHandleA("GameUI.dll");
    auto factory=module?Sys_GetFactory(reinterpret_cast<HINTERFACEMODULE>(module)):nullptr;
    gameUI=factory?static_cast<IGameUI*>(factory(GAMEUI_INTERFACE_VERSION,nullptr)):nullptr;
    ReadLaunchOptions();
    initialized=true;
}
void Frame() {
    if (!initialized || !commandsReady || !g_pEngineVGui || (!wantOpen && !playing && !session &&
            (!panel.Get() || !panel->IsVisible()))) return;
    const Clock now=GetTickCount64();
    if (wantOpen && !loading) {
        wantOpen=false;
        if (!playing && !Connected()) {
            if (!session) Connect();
            ShowLobby();
        }
    }
    bool changed=false;
    if (session && now>=nextFrame) {
        nextFrame=now+(playing?100:30);
        ClientState update;
        apiLink->snapshot(session,&update);
        changed=state.view.sequence!=update.view.sequence || state.link!=update.link ||
            state.pending!=update.pending || state.proxyPort!=update.proxyPort;
        if (changed) state=update;
    }
    if (playing) {
        if (state.view.current.id!=playing || state.link!=Link::Online || state.proxyPort!=gamePort) {
            if (inRoomGame || loading || Connected()) engine.pfnClientCmd("disconnect\n");
            ReturnToLobby();
        } else if (Connected()) {
            inRoomGame=true;disconnected=0;
        } else if (!loading && ((disconnected && now-disconnected>1250 && (inRoomGame || now-connectAt>8000)) ||
                   (!inRoomGame && now-connectAt>60000))) {
            ReturnToLobby();
        }
    } else if (panel.Get() && panel->IsVisible() && !state.pending && state.proxyPort &&
               state.view.current.phase==Phase::Playing && !loading && !Connected()) {
        playing=state.view.current.id;
        gamePort=state.proxyPort;
        connectAt=now;
        disconnected=0;
        panel->Hide();
        char command[64]{};
        sprintf_s(command,"connect 127.0.0.1:%u\n",gamePort);
        engine.pfnClientCmd(command);
    }
    if (panel.Get()) panel->Update(changed);
}
void ServerContact(int port) {
    auto value=unsigned(port)&65535u;
    if (playing && (value==gamePort || _byteswap_ushort(static_cast<unsigned short>(value))==gamePort)) {
        disconnected=0;
        return;
    }
    if (session || playing) DestroySession();
    if (panel.Get() && panel->IsVisible()) panel->Hide();
    wantOpen=false;
}
void Disconnect() { if (playing) disconnected=GetTickCount64(); }
void Loading(bool active) {loading=active;}
void Shutdown() {
    if (!initialized) return;
    initialized=false;
    wantOpen=loading=false;
    DestroySession();
    if (panel.Get()) delete panel.Get();
    panel=nullptr;
    gameUI=nullptr;
    apiLink=nullptr;
    if (library) FreeLibrary(std::exchange(library,nullptr));
}
} // namespace csol::client::roomsui
