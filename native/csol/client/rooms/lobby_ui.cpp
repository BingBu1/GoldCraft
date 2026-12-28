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
// SourceSDK/tier0/basetypes.h defines these even with NOMINMAX.
#undef min
#undef max
#include "paint.hpp"

extern vgui::IEngineVGui* g_pEngineVGui;

namespace csol::client::roomsui {
namespace {
using namespace bing::rooms;
using Clock=ULONGLONG;
using Wide=std::array<wchar_t,96>;
enum class Page { Root,Create,Edit,Password,Number,Address,Kick,Exit };
enum class Action { Back,Menu,Home,Directory,Quick,Previous,Next,Primary,Create,Join,Number,Confirm,Select,
                    OpenMap,AcceptMap,
                    Capacity,Family,Difficulty,Edit,Transfer,Kick,Refresh,Address,Filter,ToggleLock };
struct Hit {Rect r;Action action;unsigned data;};
using layout::Popup;
constexpr Action Entrances[]{Action::Create,Action::Quick,Action::Directory,Action::Number};
static_assert(std::size(Entrances)==layout::EntranceCount);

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
bool Submit(Request& q) {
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
    vgui::HFont font_{},imeFont_{};
    unsigned revision_{};
    void Style() {
        if (font_) SetFont(font_);
        SetBgColor(::Color(8,15,21,255));
        SetFgColor(::Color(240,246,249,255));
        SetSelectionTextColor(::Color(255,255,255,255));
        SetSelectionBgColor(::Color(121,97,57,255));
        SetSelectionUnfocusedBgColor(::Color(72,69,60,255));
        SetBorder(nullptr);
    }
public:
    Entry(vgui::Panel* parent,const char* name):TextEntry(parent,name){}
    unsigned Revision() const {return revision_;}
    void FireActionSignal() override {
        ++revision_;
        TextEntry::FireActionSignal();
    }
    int DrawChar(wchar_t ch,vgui::HFont font,int index,int x,int y) override {
        // TextEntry also passes the language indicator through DrawChar.
        // It is independent of the selected range in the player's text.
        if (!imeFont_ || font!=imeFont_ || font==font_)
            return TextEntry::DrawChar(ch,font,index,x,y);
        auto* s=vgui::surface();
        int w{},h{},a{},b{},c{};
        GetSize(w,h);
        if (!index) {
            s->DrawSetColor(29,43,54,255);
            s->DrawFilledRect(x-1,2,w-2,h-2);
            s->DrawSetTextColor(178,194,205,255);
        }
        s->GetCharABCwide(font,ch,a,b,c);
        s->DrawSetTextPos(x,(h-s->GetFontTall(font))/2);
        s->DrawUnicodeChar(ch);
        return a+b+c;
    }
    void ApplySchemeSettings(vgui::IScheme* scheme) override {
        TextEntry::ApplySchemeSettings(scheme);
        imeFont_=scheme->GetFont("DefaultVerySmall",IsProportional());
        Style();
    }
    void Face(vgui::HFont font) {font_=font;Style();}
};

class LobbyPanel final:public vgui::EditablePanel,private Painter {
    static constexpr unsigned Visible=layout::ListRows;
    std::array<Hit,64> hits_{};
    unsigned hitCount_{};
    Entry *title_{},*password_{},*address_{},*number_{};
    vgui::Panel* clip_{};
    Page page_{Page::Root};
    layout::MapPicker picker_;
    bool directory_{};
    layout::EntranceFocus focusEntry_;
    bool inputsPending_{};
    unsigned availableMaps_{},publicRooms_{};
    Wide connectedAt_{};
    layout::Choices choices_;
    std::array<unsigned,MaxRooms> filtered_{};
    std::array<Wide,MaxMembers> players_{};
    std::array<Wide,MaxRooms> rooms_{};
    Wide currentTitle_{},notice_{},nickname_{};
    unsigned visibleCount_{},offset_{},map_{},grade_{1},limit_{10};
    unsigned modernMap_{},modernGrade_{1};
    bool classic_{};
    bool openOnly_{},ready_{},allReady_{},protect_{},dragging_{},interactive_{};
    int grip_{},mx_{-1},my_{-1};
    Id selected_{},target_{},shownRoom_{},seenReply_{},refreshAfter_{};
    Result seenResult_{};
    Clock until_{};
    Entry* noticeField_{};
    unsigned noticeRevision_{};
    vgui::VPanelHandle previous_;

    bool Settings() const {return page_==Page::Create || page_==Page::Edit;}
    bool Home() const {return !directory_ && !state.view.current.id;}
    bool FormVisible() const {return Settings() && !picker_.active;}
    bool Leader() const {return state.view.current.id && state.view.current.leader==state.view.self;}
    bool Idle() const {return state.link==Link::Online && !state.pending;}
    bool Hot(Rect r) const {return interactive_ && !choices_.Open() && r.Contains(mx_,my_);}
    const Listing* Selected() const {
        for (unsigned i=0;i<visibleCount_;++i) {
            const auto& row=state.view.list[filtered_[i]];
            if (row.id==selected_) return &row;
        }
        return nullptr;
    }
    void Notice(const wchar_t* text,Entry* field=nullptr) {
        noticeField_=field;
        noticeRevision_=field?field->Revision():0;
        wcsncpy_s(notice_.data(),notice_.size(),text,_TRUNCATE);
        until_=GetTickCount64()+4800;
        Repaint();
    }
    void Region(Rect r,Action action,unsigned data=0) {
        if (interactive_ && hitCount_<hits_.size()) hits_[hitCount_++]={r,action,data};
    }
    void Button(Rect r,const wchar_t* text,Action action,bool enabled=true,bool primary=false) {
        const bool hot=enabled && Hot(r);
        unsigned index=hot?(vgui::input()->IsMouseDown(vgui::MOUSE_LEFT)?2:1):0;
        if (interactive_ && picker_.active && action!=Action::Back) {
            Bar(art_.buttons[index],r,enabled?255:115);
            Caption(r,BallotFace,enabled?ballotWhite:dim,text);
        } else if (interactive_ && picker_.active) {
            Caption(r,BallotFace,hot?gold:ballotWhite,text);
        } else {
            const bool focus=enabled && primary;
            const bool pressed=index==2;
            Rect b=r.At(3,0,r.w-6,r.h);
            if (focus) {
                Fill(b,pressed?Ink{204,135,51}:Ink{233,158,61});
                Fade(b,{255,230,157},pressed?0:hot?231:181,11);
                Border(b,{255,204,122});
            } else {
                Fill(b,enabled?hot?Ink{57,83,101}:Ink{37,51,63}:Ink{29,37,44,191});
                Fade(b,{149,177,191},pressed?5:enabled?44:13,0);
                Border(b,hot?Ink{167,197,217}:enabled?edge:Ink{53,65,74});
            }
            Caption(b,focus && b.h>=31?2:1,!enabled?dim:focus?black:hot?white:silver,text);
        }
        if (enabled) Region(picker_.active?r:r.At(3,0,r.w-6,r.h),action);
    }
    void CloseButton(Rect frame) {
        Rect r=interactive_ && picker_.active?frame.At(908,1,20,20):frame.At(frame.w-38,6,30,30);
        const bool hot=!state.pending && Hot(r);
        const unsigned index=hot?(vgui::input()->IsMouseDown(vgui::MOUSE_LEFT)?2:1):0;
        if (art_.Ready() && interactive_ && picker_.active) ImageAt(art_.close[index],r);
        else if (art_.Ready()) Icon(Glyph::Close,r.At(5,5,20,20),hot?gold:muted);
        else Caption(r,2,hot?gold:white,L"×");
        if (!state.pending) Region(r,Action::Back);
    }
    void EndDrag() {
        if (!dragging_) return;
        dragging_=false;
        vgui::input()->SetMouseCapture(vgui::VPANEL(0));
    }
    void Position() {
        inputsPending_=state.pending;
        auto place=[&](Entry* edit,Rect r,bool show) {
            edit->SetBounds(X(r.x+3),Y(r.y+1),X(r.Right()-3)-X(r.x+3),Y(r.Bottom()-1)-Y(r.y+1));
            edit->Face(fonts_[1]);
            edit->SetVisible(show);
            edit->SetKeyBoardInputEnabled(show && !choices_.Open() && !state.pending);
            edit->SetMouseInputEnabled(show && !choices_.Open() && !state.pending);
        };
        place(title_,layout::RoomName,FormVisible());
        place(password_,Settings()?layout::Secret:layout::PromptField,
              (FormVisible() && protect_) || page_==Page::Password);
        place(address_,layout::PromptField,page_==Page::Address);
        place(number_,layout::PromptField,page_==Page::Number);
        const auto r=layout::Grid;
        clip_->SetBounds(X(r.x),Y(r.y),X(r.Right())-X(r.x),Y(r.Bottom())-Y(r.y));
        clip_->SetVisible(picker_.active);
    }
    void Sizes() {
        int w{},h{};
        vgui::surface()->GetScreenSize(w,h);
        if (w<=0 || h<=0 || (w==canvas_.width && h==canvas_.height)) return;
        EndDrag();
        canvas_.Resize(w,h);
        SetBounds(0,0,w,h);
        Fonts(GetScheme());
        Position();
    }
    void Screen(Page page) {
        EndDrag();
        choices_.Close();
        picker_.Cancel();
        hitCount_=0;
        page_=page;
        noticeField_=nullptr;
        notice_={};
        until_=0;
        refreshAfter_=0;
        password_->SetText(L"");
        number_->SetText(L"");
        Position();
        if (page==Page::Password) password_->RequestFocus();
        else if (page==Page::Address) address_->RequestFocus();
        else if (page==Page::Number) number_->RequestFocus();
        else if (Settings()) title_->RequestFocus();
        else RequestFocus();
        Repaint();
    }
    void Navigate(bool directory) {
        if (state.view.current.id || page_!=Page::Root) return;
        directory_=directory;
        Screen(Page::Root);
    }
    void Family(bool classic) {
        if (!Settings() || !Idle() || classic==classic_) return;
        const auto& v=state.view;
        if (classic) {
            const auto next=layout::ClassicTicket(map_,v.classicMaps);
            if (next==layout::TicketCount) {Notice(L"当前服务器尚未安装经典地图。");return;}
            modernMap_=map_;modernGrade_=grade_;
            map_=next;grade_=1;
        } else {
            if (map_==layout::ClassicTicket(modernMap_,v.classicMaps)) map_=modernMap_;
            grade_=std::clamp(modernGrade_,1u,std::max(1u,unsigned(v.grades[map_])));
        }
        classic_=classic;
        RequestFocus();
    }
    void ToggleMap(bool accept) {
        if (!Settings()) return;
        EndDrag();
        if (!picker_.active) {
            if (!Idle() || accept) return;
            picker_.Open(map_,classic_?state.view.classicMaps:0);
        } else if (accept) {
            if (!Idle() || !picker_.Apply(state.view.grades,map_,grade_)) return;
        } else picker_.Cancel();
        hitCount_=0;
        Position();
        RequestFocus();
        Repaint();
    }
    void BeginSettings(bool edit) {
        if (!Idle()) return;
        const auto& v=state.view;
        const auto& r=v.current;
        if (edit) {
            if (!Leader() || r.phase!=Phase::Waiting) return;
            map_=r.map;grade_=r.grade;limit_=r.limit;classic_=r.classic!=0;
            title_->SetText(currentTitle_.data());
        } else {
            if (r.id) return;
            if (v.count>=v.capacity) {Notice(ResultText(Result::Full));return;}
            unsigned map=layout::TicketCount;
            for (auto index:layout::BallotOrder) if (v.grades[index]) {map=index;break;}
            if (map>=v.grades.size() || !v.grades[map]) {Notice(L"当前没有可用地图。");return;}
            map_=map;grade_=1;limit_=10;classic_=false;
            title_->SetText(L"大灾变小队");
        }
        modernMap_=map_;modernGrade_=grade_;
        protect_=edit && r.locked;
        Screen(edit?Page::Edit:Page::Create);
        title_->SelectAllText(true);
    }
    bool SubmitWithPassword(Request& q,bool allowEmpty) {
        Wide text{};
        password_->GetText(text.data(),sizeof(text));
        const bool valid=FromWide(q.password,text.data()) && Valid(q.password,allowEmpty);
        SecureZeroMemory(text.data(),sizeof(text));
        const bool sent=valid && Submit(q);
        SecureZeroMemory(q.password.data(),q.password.size());
        if (sent) password_->SetText(L"");
        else if (!valid) {
            password_->RequestFocus();
            Notice(L"请输入密码，最多 32 个 UTF-8 字节。",password_);
        } else Notice(L"暂时无法提交，请稍后重试。");
        return sent;
    }
    void Join() {
        const auto* r=Selected();
        if (!r || !Idle() || state.view.current.id) return;
        if (!layout::CanJoin(*r)) {
            Notice(ResultText(r->count>=r->limit?Result::Full:Result::Busy));return;
        }
        if (r->locked && page_!=Page::Password) {Screen(Page::Password);return;}
        Request q;q.op=Op::Join;q.room=r->id;
        if (r->locked) SubmitWithPassword(q,false);
        else Submit(q);
    }
    void QuickJoin() {
        const auto* room=layout::QuickRoom(state.view);
        if (!room) {
            if (state.view.count) Notice(L"没有可以直接加入的公开房间。");
            else Notice(L"暂无房间，可以先创建房间。");
            return;
        }
        selected_=room->id;
        RevealSelection();
        Join();
    }
    void JoinByNumber() {
        Wide text{};
        number_->GetText(text.data(),sizeof(text));
        unsigned number=0;
        for (auto c:text) {
            if (!c) break;
            if (c<L'0' || c>L'9') {number=0;break;}
            number=number*10+unsigned(c-L'0');
        }
        const auto& v=state.view;
        for (unsigned i=0;i<v.count;++i) {
            const auto& r=v.list[i];
            if (r.number!=number) continue;
            if (!layout::CanJoin(r)) {
                Notice(ResultText(r.count>=r.limit?Result::Full:Result::Busy));return;
            }
            // Look up by displayed slot, then join by the server's unique ID.
            if (openOnly_ && r.locked) openOnly_=false;
            Screen(Page::Root);
            selected_=r.id;
            Rebuild();
            RevealSelection();
            Join();
            return;
        }
        Notice(L"没有找到这个房间，请核对房间号。",number_);
        number_->SelectAllText(true);
    }
    void Confirm() {
        if (state.pending) return;
        if (picker_.active) {ToggleMap(true);return;}
        if (page_==Page::Address) {
            Wide text{};Text<32> address{};
            address_->GetText(text.data(),sizeof(text));
            if (!FromWide(address,text.data()) || !endpoint.Parse(Read(address))) {
                Notice(L"请输入有效的 IPv4 地址和端口。",address_);return;
            }
            Connect();seenReply_=0;seenResult_=Result::Ok;connectedAt_={};Screen(Page::Root);
            nickname_=ToWide(player);
            Rebuild();
            return;
        }
        if (!Idle()) return;
        const auto& v=state.view;
        if (page_==Page::Number) {JoinByNumber();return;}
        if (page_==Page::Password) {Join();return;}
        if (page_==Page::Kick) {
            if (Leader() && target_ && v.current.phase==Phase::Waiting) ActionRequest(Op::Kick,target_);
            Screen(Page::Root);return;
        }
        if (page_==Page::Exit) {ActionRequest(Op::Leave);Screen(Page::Root);return;}
        if (!Settings()) return;
        const bool edit=page_==Page::Edit;
        if (edit && (!Leader() || v.current.phase!=Phase::Waiting)) return;
        if (!edit && !layout::CanCreate(v)) {Notice(ResultText(Result::Full));return;}
        if (!ValidSelection(v.grades,v.classicMaps,map_,grade_,classic_)) {Notice(L"请重新选择地图和难度。");return;}
        if (limit_<v.current.count) {Notice(L"人数上限不能低于当前人数。");return;}
        Request q;
        q.op=edit?Op::Change:Op::Create;
        q.room=v.current.id;
        q.map=Byte(map_);q.grade=Byte(grade_);q.limit=Byte(limit_);q.classic=Byte(classic_);
        q.unlock=Byte(edit && v.current.locked && !protect_);
        Wide name{};
        title_->GetText(name.data(),sizeof(name));
        if (!FromWide(q.title,name.data()) || !Valid(q.title)) {
            Notice(L"房名必填，最多 13 个汉字或 39 字节。",title_);
            title_->RequestFocus();return;
        }
        if (protect_) SubmitWithPassword(q,edit && v.current.locked);
        else Submit(q);
    }
    void Choose(unsigned choice=0) {
        if (!choices_.Open()) return;
        if (choice>=choices_.lo && choice<=choices_.hi) {
            if (choices_.type==Popup::Limit) limit_=choice;
            else grade_=choice;
        }
        choices_.Close();
        Position();
        Repaint();
    }
    void Back() {
        if (choices_.Open()) {Choose();return;}
        if (picker_.active) {ToggleMap(false);return;}
        if (page_!=Page::Root) {Screen(Page::Root);return;}
        if (state.view.current.id) {
            if (state.view.current.phase==Phase::Starting || state.view.count>1) Screen(Page::Exit);
            else ActionRequest(Op::Leave);
            return;
        }
        if (directory_) {Navigate(false);return;}
        Hide();
        DestroySession();
    }
    void RevealSelection() {
        for (unsigned i=0;i<visibleCount_;++i) {
            if (selected_==state.view.list[filtered_[i]].id) {
                offset_=i/Visible*Visible;
                return;
            }
        }
        offset_=0;
    }
    void MoveSelection(int change) {
        if (page_!=Page::Root || !Idle()) return;
        const auto& v=state.view;
        const bool inside=v.current.id!=0;
        const int count=inside?v.count:visibleCount_;
        if (!count) return;
        Id& selected=inside?target_:selected_;
        auto id=[&](int pos) {return inside?v.players[pos].id:v.list[filtered_[pos]].id;};
        int index=0;
        while (index<count && id(index)!=selected) ++index;
        if (index==count) index=change<0?count-1:0;
        else index=std::clamp(index+change,0,count-1);
        if (inside && id(index)==v.self) index+=change<0?-1:1;
        if (index>=0 && index<count) selected=id(index);
        if (!inside) RevealSelection();
        Repaint();
    }
    void MovePage(bool forward) {
        if (forward && offset_+Visible<visibleCount_) offset_+=Visible;
        else if (!forward && offset_>=Visible) offset_-=Visible;
        else return;
        selected_=state.view.list[filtered_[offset_]].id;
    }
    void Click(Action action,unsigned value=0,bool dbl=false) {
        if (!IsVisible() || state.pending) return;
        if (action==Action::Back) {Back();return;}
        if (action==Action::Confirm) {Confirm();return;}
        auto& v=state.view;
        if (page_==Page::Root && !v.current.id) {
            if (action==Action::Menu) {Hide();DestroySession();return;}
            if (action==Action::Home || action==Action::Directory) {Navigate(action==Action::Directory);return;}
            if (action==Action::Address) {
                if (endpoint.port) {
                    wchar_t initial[32]{};
                    swprintf_s(initial,L"%hs:%u",endpoint.ip.data(),endpoint.port);
                    address_->SetText(initial);
                }
                Screen(Page::Address);address_->SelectAllText(true);return;
            }
            if (action==Action::Refresh) {
                if (!endpoint.port) {Screen(Page::Address);return;}
                if (Idle()) {
                    // Wait for the next server snapshot on the existing session.
                    // Retrying a healthy connection would drop its identity.
                    refreshAfter_=v.sequence;
                    nextFrame=0;
                } else if (state.link!=Link::Connecting) {
                    Reconnect();nickname_=ToWide(player);seenReply_=0;seenResult_=Result::Ok;connectedAt_={};
                }
                Repaint();
                return;
            }
        }
        if (!Idle()) return;
        switch(action) {
        case Action::Previous:MovePage(false);break;
        case Action::Next:MovePage(true);break;
        case Action::Filter:openOnly_=!openOnly_;offset_=0;selected_=0;Rebuild();break;
        case Action::Select:
            if (v.current.id) target_=value==v.self?0:value;
            else {
                selected_=value;
                if (Home() || dbl) Join();
            }
            break;
        case Action::Join:Join();break;
        case Action::Number:Screen(Page::Number);break;
        case Action::Edit:BeginSettings(true);break;
        case Action::Create:BeginSettings(false);break;
        case Action::Quick:QuickJoin();break;
        case Action::OpenMap:ToggleMap(false);break;
        case Action::AcceptMap:ToggleMap(true);break;
        case Action::ToggleLock:
            protect_=!protect_;
            if (noticeField_==password_) until_=0;
            password_->SetText(L"");
            Position();
            if (protect_) password_->RequestFocus();else RequestFocus();
            break;
        case Action::Family:Family(value!=0);break;
        case Action::Difficulty:
        case Action::Capacity:
            RequestFocus();
            if (action==Action::Capacity)
                choices_.Show(Popup::Limit,std::max(1u,unsigned(v.current.count)),MaxMembers,limit_);
            else if (!classic_) choices_.Show(Popup::Grade,1,v.grades[map_],grade_);
            Position();
            break;
        case Action::Transfer:
            if (target_ && Leader() && v.current.phase==Phase::Waiting) ActionRequest(Op::Transfer,target_);
            break;
        case Action::Kick:
            if (target_ && Leader() && v.current.phase==Phase::Waiting) Screen(Page::Kick);
            break;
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
        if (!IsVisible() || state.pending) return;
        if (choices_.Open()) {Choose(choices_.Hit(mx_,my_));return;}
        if (picker_.active) {
            auto& scroll=picker_.scroll;
            if (scroll.Range() && layout::Track.Contains(mx_,my_)) {
                auto thumb=scroll.Thumb();
                if (!thumb.Contains(mx_,my_)) {
                    scroll.Set(scroll.offset+(my_<thumb.y?-layout::Grid.h:layout::Grid.h));
                } else {
                    grip_=my_-thumb.y;
                    dragging_=true;
                    vgui::input()->SetMouseCapture(GetVPanel());
                }
                Repaint();return;
            }
            int index=scroll.Hit(mx_,my_);
            if (index>=0 && Idle() && state.view.grades[index]) {
                picker_.Select(unsigned(index));
                if (dbl) ToggleMap(true);
                else RequestFocus();
                Repaint();return;
            }
        }
        for (unsigned n=hitCount_;n>0;--n) {
            const auto hit=hits_[n-1];
            if (!hit.r.Contains(mx_,my_)) continue;
            if (!dbl || hit.action==Action::Select) Click(hit.action,hit.data,dbl);
            return;
        }
    }
    void Rebuild() {
        const auto& v=state.view;
        const auto& current=v.current;
        if (current.id!=shownRoom_) {
            if (shownRoom_ && !current.id) directory_=true;
            shownRoom_=current.id;
            selected_=target_=offset_=0;
            if (page_!=Page::Address) Screen(Page::Root);
        }
        if (state.link!=Link::Online) connectedAt_={};
        else if (!connectedAt_[0]) {
            SYSTEMTIME t{};
            GetLocalTime(&t);
            swprintf_s(connectedAt_.data(),connectedAt_.size(),L"%02u:%02u",unsigned(t.wHour),unsigned(t.wMinute));
        }
        availableMaps_=unsigned(std::count_if(v.grades.begin(),v.grades.end(),[](auto n) {return n>0;}));
        visibleCount_=publicRooms_=0;
        if (current.id) {
            currentTitle_=ToWide(current.title);
            ready_=false;allReady_=true;
            bool exists=false;
            for (unsigned i=0;i<v.count;++i) {
                const auto& p=v.players[i];
                players_[i]=ToWide(p.name);
                if (p.id==target_ && p.id!=v.self) exists=true;
                if (p.id==v.self) ready_=p.ready!=0;
                if (p.id!=current.leader && !p.ready) allReady_=false;
            }
            if (!exists) target_=0;
            if ((page_==Page::Kick || page_==Page::Edit) &&
                (!Leader() || current.phase!=Phase::Waiting || (page_==Page::Kick && !target_)))
                Screen(Page::Root);
        } else {
            for (unsigned i=0;i<v.count;++i) {
                const auto& r=v.list[i];
                if (layout::HasFreeSeat(r)) ++publicRooms_;
                else if (openOnly_) continue;
                filtered_[visibleCount_++]=i;
                rooms_[i]=ToWide(r.title);
            }
            if (!Selected()) {
                if (page_==Page::Password) {Screen(Page::Root);Notice(ResultText(Result::Gone));}
                if (offset_>=visibleCount_) offset_=0;
                selected_=visibleCount_?v.list[filtered_[offset_]].id:0;
            }
            RevealSelection();
            if (page_==Page::Password && Selected() && !Selected()->locked) Screen(Page::Root);
        }
        if (Settings() && choices_.Open() &&
            ((choices_.type==Popup::Limit && choices_.lo!=std::max(1u,unsigned(current.count))) ||
             (choices_.type==Popup::Grade && choices_.hi!=v.grades[map_]))) Choose();
        if (v.reply!=seenReply_ || v.result!=seenResult_) {
            seenReply_=v.reply;seenResult_=v.result;
            if (v.result!=Result::Ok)
                Notice(ResultText(v.result),v.result==Result::WrongPassword?password_:nullptr);
            else if (page_==Page::Edit && !state.pending) Screen(Page::Root);
            else notice_={};
        }
        if (refreshAfter_ && refreshAfter_!=v.sequence) refreshAfter_=0;
    }

    void TaskButton(Rect r,Glyph icon,const wchar_t* title,Action action,bool active,bool compact=false) {
        const auto hot=Hot(r) && !state.pending;
        const Ink color=active?gold:hot?white:muted;
        if (hot || active) {
            Fade(r,active?Ink{222,159,73}:Ink{169,205,226},0,active?42:32);
            if (active) Fill(r.At(0,r.h-3,r.w,3),gold);
        }
        if (compact) {
            Icon(icon,r.At(r.w/2-10,9,20,20),color);
            Caption(r.At(0,art_.Ready()?31:18,r.w,26),0,color,title);
        } else {
            if (art_.Ready()) Icon(icon,r.At(14,22,20,20),color);
            Caption(r.At(art_.Ready()?29:0,1,r.w-(art_.Ready()?29:0),62),2,color,title);
        }
        if (!active && !state.pending) Region(r,action);
    }
    void Heading() {
        Backdrop();
        const int y=canvas_.LocalY(0);
        const auto bar=Rect{128,y,1024,64};
        InkColor({7,14,20,221});
        vgui::surface()->DrawFilledRect(0,0,canvas_.width,Y(bar.Bottom()));
        InkColor({150,176,190,85});
        vgui::surface()->DrawFilledRect(0,Y(bar.Bottom()),canvas_.width,Y(bar.Bottom())+1);
        const auto profile=bar.At(std::max(0,canvas_.LocalX(54)-bar.x-10),0,310,64);
        if (art_.Ready()) ImageAt(art_.badge,profile.At(10,8,48,48));
        Label(profile.x+68,y+22,246,2,white,nickname_[0]?nickname_.data():L"幸存者");
        const bool online=state.link==Link::Online;
        const auto status=online?mint:gold;
        for (int i=0;i<3;++i) Fill(profile.At(69+4*i,49-(i+1)*3,2,(i+1)*3),status);
        Label(profile.x+85,y+45,221,0,status,online?L"在线":state.link==Link::Connecting?L"连接中":L"未连接");
        if (state.view.current.id) {
            Caption(bar,3,white,currentTitle_.data());
            Label(bar.x+790,y+32,208,2,gold,PhaseText(state.view.current.phase),Right);
        } else {
            TaskButton(bar.At(383,0,126,64),Glyph::Home,L"游戏大厅",Action::Home,!directory_);
            TaskButton(bar.At(515,0,126,64),Glyph::List,L"房间列表",Action::Directory,directory_);
            TaskButton(bar.At(900,0,62,64),Glyph::Server,L"服务器",Action::Address,false,true);
            TaskButton(bar.At(962,0,62,64),Glyph::Leave,L"主菜单",Action::Menu,false,true);
        }
    }
    void HomePage() {
        const auto f=layout::Hub;
        Fill(f,{6,13,20,135});
        Fill(f.At(0,0,f.w,1),{140,163,184,137});
        Fill(f.At(0,f.h-1,f.w,1),{77,94,105,110});
        constexpr const wchar_t* names[]{L"创建房间",L"快速进入",L"房间列表",L"房号加入"};
        constexpr const wchar_t* hints[]{L"选择地图和难度",L"直接加入公开房间",L"浏览全部房间",L"输入队友的房间号"};
        for (int i=0;i<layout::EntranceCount;++i) {
            const auto r=layout::Entrance(i);
            const bool enabled=Idle() || (i==2 && !state.pending);
            const bool focus=enabled && focusEntry_.index==i;
            const bool hot=focus && Hot(r);
            const bool down=hot && vgui::input()->IsMouseDown(vgui::MOUSE_LEFT);
            Fill(r.At(-2,2,r.w+4,r.h+3),{0,0,0,91});
            if (!focus) Border(r.At(-1,-1,r.w+2,r.h+2),{126,148,163,199});
            if (art_.Ready()) ImageAt(art_.entrances[i],r,enabled?255:150);
            else PanelBase(r);
            if (!enabled || down) Fill(r,{2,5,8,down?90:57});
            if (focus) {
                Stroke(r.At(-2,-2,r.w+4,r.h+4),2,gold);
                Fade(r.At(0,r.h-83,r.w,83),{241,164,57},0,hot?65:29);
                Fill(r.At(0,r.h-3,r.w,3),gold);
            }
            Caption(r.At(12,249,186,28),5,!enabled?dim:focus?gold:white,names[i]);
            const auto* hint=hints[i];
            if (state.link==Link::Online) {
                if (i==0 && state.view.count>=state.view.capacity) hint=L"服务器房间已满";
                if (i==1 && !publicRooms_) hint=L"暂无公开空位";
            }
            Caption(r.At(12,287,186,31),1,!enabled?dim:hot?white:muted,hint);
            if (enabled) Region(r,Entrances[i]);
        }
    }
    void ActivityPanel() {
        const auto r=layout::Activity;
        const auto& v=state.view;
        Fill(r,{7,14,20,213});
        Fill(r.At(0,0,r.w,1),{145,171,187,103});
        const auto* mapRoom=directory_?Selected():nullptr;
        if (mapRoom) {
            MapImage(mapRoom->map,r.At(7,10,210,102));
            Caption(r.At(8,116,208,27),1,white,art_.Title(mapRoom->map));
        } else if (art_.Ready()) ImageAt(art_.mark,r.At(32,45,160,160*art_.mark.h/art_.mark.w));
        else Caption(r.At(8,10,208,r.h-20),5,white,L"大灾变");
        Fill(r.At(224,23,1,120),{149,177,196,58});
        Fill(r.At(715,23,1,120),{149,177,196,58});
        Icon(Glyph::Messages,r.At(248,23,20,20),muted);
        Label(r.x+278,r.y+33,352,2,white,L"大厅消息");
        const bool online=state.link==Link::Online;
        const int x=r.x+250;
        if (online) {
            Label(x,r.y+68,56,0,dim,connectedAt_.data());
            Value(x+58,r.y+68,385,1,silver,L"%ls 已进入大灾变大厅",nickname_[0]?nickname_.data():L"幸存者");
            if (mapRoom) {
                const auto& room=*mapRoom;
                const auto hint=room.count>=room.limit?L"房间已满":room.phase==Phase::Starting?L"正在载入地图":
                    room.locked?L"进入需要密码":room.phase==Phase::Playing?L"允许中途加入":L"等待队员加入";
                Value(x,r.y+96,445,1,muted,L"%02u    %ls    %ls",unsigned(room.number),art_.Title(room.map),hint);
            } else Value(x,r.y+96,445,1,muted,L"已开放 %u 张地图，当前有 %u 个公开房间可直接加入。",availableMaps_,publicRooms_);
        } else {
            Label(x,r.y+68,450,1,gold,ConnectionText(state.link));
            if (!directory_ && state.link!=Link::Connecting)
                Button(r.At(246,88,138,32),endpoint.port?L"重新连接":L"设置服务器",Action::Refresh,true,true);
        }
        if (page_==Page::Root && until_ && notice_[0]) Label(x,r.y+127,449,1,red,notice_.data());
        else if (state.pending && page_==Page::Root) Label(x,r.y+127,449,1,gold,L"正在等待服务器确认…");
        else if (mapRoom && layout::CanJoin(*mapRoom)) Label(x,r.y+127,447,0,muted,L"双击房间或按回车键加入");
        Icon(Glyph::Players,r.At(738,22,21,21),muted);
        if (!online) {
            Label(r.x+769,r.y+33,190,2,white,L"房间");
            Label(r.x+740,r.y+68,220,1,dim,L"等待服务器连接");
            return;
        }
        Value(r.x+769,r.y+33,167,2,white,L"房间   %u / %u",unsigned(v.count),unsigned(v.capacity));
        const auto refresh=r.At(924,15,65,36);
        bool reload=Idle() && !refreshAfter_;
        Ink color=reload?(Hot(refresh)?gold:silver):dim;
        Icon(Glyph::Refresh,refresh.At(1,10,16,16),color);
        Label(refresh.x+20,r.y+33,45,0,color,refreshAfter_?L"刷新中":L"刷新");
        if (reload) Region(refresh,Action::Refresh);
        if (!v.count) Label(r.x+740,r.y+68,233,1,muted,L"暂无房间");
        else if (!visibleCount_) Label(r.x+740,r.y+68,235,1,muted,L"没有符合筛选条件的房间");
        for (unsigned i=0;offset_+i<visibleCount_ && i<3;++i) {
            const auto slot=filtered_[offset_+i];
            const auto& room=v.list[slot];
            const auto line=r.At(733,54+28*int(i),254,27);
            const bool hot=Hot(line);
            if (hot) Fill(line,{104,143,167,69});
            Value(line.x+7,line.y+13,29,0,hot?gold:muted,L"%02u",unsigned(room.number));
            if (room.locked) Lock(line.x+33,line.y+6,gold);
            Label(line.x+50,line.y+13,room.classic?103:140,1,hot?gold:white,rooms_[slot].data());
            if (room.classic) Label(line.x+156,line.y+13,36,0,gold,L"经典");
            wchar_t count[20];
            swprintf_s(count,L"%u / %u",unsigned(room.count),unsigned(room.limit));
            Caption(line.At(193,0,53,27),0,layout::CanJoin(room)?mint:dim,count,Right);
            if (Idle()) Region(line,Action::Select,room.id);
        }
    }
    void StatusLine() {
        if (until_ && notice_[0]) Label(195,643,890,2,red,notice_.data(),Center);
        else if (state.pending) Label(195,643,890,2,gold,L"正在等待服务器确认…",Center);
        else if (state.view.current.id) {
            const auto phase=state.view.current.phase;
            auto hint=phase==Phase::Starting?L"正在载入地图，准备就绪后自动连接":
                phase==Phase::Playing?L"正在进入游戏…":
                Leader()?(allReady_?L"所有队员已就绪，可以开始游戏":L"等待其他队员准备"):
                ready_?L"已准备，等待房主开始":L"准备好后，请点击「准备」";
            Label(195,643,890,1,white,hint,Center);
        }
    }
    void Card(unsigned map,Rect r,bool selected,bool hot,bool available) {
        Nine(art_.cards[0],r);
        MapImage(map,r.At(0,0,200,97));
        Label(r.x+10,r.y+113,170,cardFaces_[map],available?ballotWhite:dim,art_.Title(map));
        if (!available) {
            Fill(r.At(0,0,200,97),{4,5,8,167});
            Caption(r.At(0,0,200,97),1,muted,L"未开放");
        } else if (selected || hot) {
            vgui::surface()->DrawFlushText();
            if (art_.Ready()) Nine(art_.cards[selected?1:2],r);
            else Border(r,selected?gold:white);
        }
    }
    void EmptyList() {
        const auto& v=state.view;
        if (state.link!=Link::Online) {
            Label(204,271,885,3,white,ConnectionText(state.link),Center);
            if (state.link!=Link::Connecting) {
                if (endpoint.port) {
                    Button({520,313,115,32},L"重新连接",Action::Refresh,true,true);
                    Button({650,313,115,32},L"更换地址",Action::Address);
                } else Button({580,313,134,32},L"设置服务器",Action::Address,true,true);
            }
            return;
        }
        if (openOnly_ && v.count) {
            Label(204,274,885,3,white,L"暂无可直接加入的公开房间",Center);
            Button({573,311,146,32},L"查看全部房间",Action::Filter,Idle());
            return;
        }
        if (!layout::CanCreate(v)) {
            Label(204,289,885,3,white,L"当前没有可用地图",Center);
            return;
        }
        Icon(Glyph::List,{631,248,36,36},dim);
        Label(204,310,885,3,white,L"暂时没有房间",Center);
        Label(204,342,885,1,muted,L"点击下方的「创建房间」开始游戏",Center);
    }
    void Directory() {
        const auto& v=state.view;
        const auto f=layout::Directory,t=layout::Table;
        const bool online=state.link==Link::Online;
        const auto* selected=Selected();
        PanelBase(f);
        Label(f.x+39,f.y+24,88,3,white,L"房间列表");
        if (online) Value(f.x+134,f.y+25,248,1,muted,L"%u / %u 间",unsigned(v.count),unsigned(v.capacity));
        Button(f.At(875,9,111,29),refreshAfter_?L"刷新中":L"刷新列表",Action::Refresh,Idle() && !refreshAfter_);
        Fill(t,{11,20,28,219});Border(t,{64,83,98});
        auto header=t.At(1,1,t.w-2,27);
        Fade(header,{140,148,155},125,45);
        Rule(t.x+1,t.y+27,t.w-2);
        constexpr int starts[]{0,33,98,385,498,682,756,832,945};
        constexpr const wchar_t* titles[]{L"",L"房号",L"房间名称",L"模式",L"地图",L"难度",L"人数",L"状态"};
        auto cell=[&](Rect row,int col) {
            return row.At(starts[col]+6,0,starts[col+1]-starts[col]-12,row.h);
        };
        for (int col=1;col<8;++col) {
            if (col>1) Fill(t.At(starts[col],6,1,16),{188,191,194,59});
            Caption(cell(header,col),1,silver,titles[col],col==2?Left:Center);
        }
        if (!visibleCount_) EmptyList();
        for (unsigned i=0;offset_+i<visibleCount_ && i<Visible;++i) {
            auto row=t.At(1,29+int(i)*27,t.w-2,27);
            const auto slot=filtered_[offset_+i];
            const auto& room=v.list[slot];
            const bool chosen=room.id==selected_;
            if (chosen) {
                Fade(row,{167,133,70},155,80);
                Border(row,{225,192,121,178});
            } else if (Hot(row)) Fill(row,{129,145,158,77});
            else if (i%2) Fill(row,{8,9,11,78});
            Fill(row.At(0,26,row.w,1),{0,0,0,117});
            if (room.locked) Lock(row.x+14,row.y+6,gold);
            wchar_t text[24];
            swprintf_s(text,L"%02u",unsigned(room.number));
            Caption(cell(row,1),1,chosen?gold:white,text);
            Caption(cell(row,2),1,chosen?gold:white,rooms_[slot].data(),Left);
            Caption(cell(row,3),1,room.classic?gold:silver,room.classic?L"经典难度":L"现代难度");
            Caption(cell(row,4),1,white,art_.Title(room.map));
            Caption(cell(row,5),1,silver,room.classic?L"原版":layout::GradeName(room.grade));
            swprintf_s(text,L"%u / %u",unsigned(room.count),unsigned(room.limit));
            Caption(cell(row,6),1,room.count==room.limit?red:white,text);
            Caption(cell(row,7),1,room.phase==Phase::Playing?gold:room.phase==Phase::Waiting?mint:muted,
                    PhaseText(room.phase));
            if (Idle()) Region(row,Action::Select,room.id);
        }
        if (online) {
            Label(f.x+39,f.y+374,82,1,muted,L"游戏模式");
            Inset(f.At(114,362,102,24));
            Caption(f.At(114,362,102,24),1,white,L"大灾变");
            const auto filter=f.At(234,357,154,32);
            Check(filter.At(0,8,16,16),openOnly_,Hot(filter));
            Label(filter.x+23,filter.y+16,131,1,Hot(filter)?gold:white,L"只看公开空位");
            if (Idle()) Region(filter,Action::Filter);
            if (visibleCount_>Visible) {
                Button(f.At(384,358,42,32),L"<",Action::Previous,Idle() && offset_>0);
                Value(f.x+438,f.y+374,59,1,white,L"%u / %u",offset_/Visible+1,(visibleCount_+Visible-1)/Visible);
                Button(f.At(492,358,42,32),L">",Action::Next,Idle() && offset_+Visible<visibleCount_);
            }
        }
        Button(f.At(554,358,107,32),L"返回大厅",Action::Back,!state.pending);
        Button(f.At(657,358,107,32),L"创建房间",Action::Create,Idle() && layout::CanCreate(v),true);
        Button(f.At(760,358,107,32),L"进入房间",Action::Join,Idle() && selected && layout::CanJoin(*selected));
        Button(f.At(863,358,107,32),L"按房号进入",Action::Number,Idle());
    }

    void MapList() {
        const auto f=layout::Gallery,info=layout::Details;
        const unsigned map=picker_.candidate;
        Nine(art_.frame,f);
        Nine(art_.info,info);
        BeginClip(clip_->GetVPanel(),layout::Grid);
        const auto& scroll=picker_.scroll;
        const int hover=dragging_?-1:scroll.Hit(mx_,my_);
        for (int i=0;i<scroll.count;++i) {
            const auto r=scroll.Card(i);
            if (r.Bottom()<=layout::Grid.y || r.y>=layout::Grid.Bottom()) continue;
            const unsigned index=scroll.order[i];
            Card(index,r,index==map,int(index)==hover,state.view.grades[index]!=0);
        }
        EndClip(clip_->GetVPanel());
        if (scroll.Range()) Thumb(scroll.Thumb());
        CloseButton(f);
        Label(info.x+6,info.y+15,194,BallotFace,ballotWhite,classic_?L"经典难度 · 选择地图":L"大灾变 · 选择地图");
        MapImage(map,layout::DetailImage);
        Label(info.x+7,layout::DetailImage.Bottom()+18,192,BallotFace,ballotWhite,art_.Title(map));
        int y=layout::DetailsTextY;
        for (const auto& line:details_[map]) {
            Label(info.x+7,y,info.w-14,BallotFace,ballotWhite,line.data());
            y+=layout::DetailsStep;
        }
        Button(layout::AcceptMap,L"确认选择",Action::AcceptMap,Idle() && state.view.grades[map]);
        Button(layout::CancelMap,L"取消",Action::Back);
    }
    void Selector(Rect r,const wchar_t* value,Popup kind) {
        bool open=choices_.type==kind;
        Inset(r);
        if (Hot(r) || open) Border(r,{175,151,103});
        Label(r.x+9,r.y+11,r.w-37,1,white,value);
        Fade(r.At(r.w-21,1,20,r.h-2),{142,151,161},125,48);
        Chevron(r.Right()-11,r.y+(open?10:13),open,Hot(r)?gold:white);
        if (Idle()) Region(r,kind==Popup::Limit?Action::Capacity:Action::Difficulty);
    }
    void ChoiceList() {
        auto f=choices_.Bounds();
        vgui::surface()->DrawFlushText();
        Fill(f.At(-3,-3,f.w+6,f.h+6),{0,0,0,173});
        Fill(f,{26,29,32});
        const bool grade=choices_.type==Popup::Grade;
        for (unsigned i=0;i<choices_.Count();++i) {
            const auto n=choices_.first+i;
            auto r=f.At(0,int(i)*choices_.Row,f.w,choices_.Row);
            const bool cursor=choices_.cursor==n;
            if (cursor) Fill(r,{80,70,50});
            if (grade) Label(r.x+9,r.y+11,r.w-28,1,cursor?gold:white,layout::GradeName(n));
            else Value(r.x+9,r.y+11,r.w-28,1,cursor?gold:white,L"%u 人",n);
        }
        if (choices_.first>choices_.lo) Chevron(f.Right()-11,f.y+14,false,gold);
        if (choices_.first+choices_.Count()<=choices_.hi) Chevron(f.Right()-11,f.Bottom()-14,true,gold);
        Border(f,{165,158,139});
    }
    void Field(Rect r,Entry* entry) {
        Inset(r);
        if (entry->HasFocus()) Border(r,{174,154,115});
    }
    void Form() {
        const auto f=layout::Sheet;
        const bool edit=page_==Page::Edit;
        PanelBase(f,true);
        ImageAt(art_.header,f.At(1,3,357,84));
        Fill(f.At(0,0,f.w,3),gold);
        Label(f.x+44,f.y+52,256,4,white,edit?L"房间设置":L"创建房间");
        Rule(f.x+40,f.y+76,267);
        CloseButton(f);
        auto label=[&](Rect r,const wchar_t* text) {
            Label(f.x+44,r.y+11,r.x-f.x-44,1,silver,text);
        };
        label(layout::RoomName,L"房间名");
        Field(layout::RoomName,title_);
        label(layout::GameMode,L"难度模式");
        for (unsigned i=0;i<2;++i) {
            const auto r=layout::Family(i);
            const bool selected=bool(i)==classic_, available=!i || state.view.classicMaps;
            Inset(r);
            if (selected) {
                Fill(r.At(1,1,r.w-2,r.h-2),{164,120,54,93});
                Fill(r.At(1,r.h-2,r.w-2,2),gold);
            } else if (Hot(r) && available) Border(r,muted);
            Caption(r,1,selected?gold:available?white:dim,i?L"经典难度":L"现代难度");
            if (Idle()) Region(r,Action::Family,i);
        }
        label(layout::MapName,L"地图");
        Inset(layout::MapName);
        const bool hot=Hot(layout::MapName) || Hot(layout::Preview);
        MapLabel(layout::MapName.x+5,layout::MapName.y+11,137,hot?gold:white,map_);
        Chevron(layout::MapName.Right()-10,layout::MapName.y+10,true,hot?gold:silver);
        Region(layout::MapName,Action::OpenMap);
        const auto preview=layout::Preview;
        Fill(preview,black);
        MapImage(map_,preview);
        const auto change=preview.At(179,97,85,28);
        Fill(change,{4,10,15,220});
        Caption(change,1,hot?gold:white,L"更换地图");
        Border(preview,hot?gold:edge);
        Region(preview,Action::OpenMap);
        label(layout::Capacity,L"人数上限");
        label(layout::Difficulty,L"难度");
        wchar_t text[32]{};
        swprintf_s(text,L"%u 人",limit_);
        Selector(layout::Capacity,text,Popup::Limit);
        if (classic_) {
            Inset(layout::Difficulty);
            Label(layout::Difficulty.x+9,layout::Difficulty.y+11,143,1,silver,L"地图原始难度");
        } else Selector(layout::Difficulty,layout::GradeName(grade_),Popup::Grade);
        const auto p=layout::Protect;
        Check(p.At(0,4,16,16),protect_,Hot(p));
        Label(p.x+22,p.y+11,77,1,Hot(p)?gold:silver,L"设置密码");
        Region(p,Action::ToggleLock);
        if (protect_) Field(layout::Secret,password_);
        else {
            Inset(layout::Secret);
            Label(layout::Secret.x+8,layout::Secret.y+11,141,0,dim,L"公开房间");
            Region(layout::Secret,Action::ToggleLock);
        }
        if (until_ && notice_[0]) Label(f.x+29,f.y+429,296,0,red,notice_.data(),Center);
        else if (edit && state.view.current.locked)
            Label(f.x+36,f.y+429,275,0,gold,protect_?L"留空保留原密码":L"保存后解除密码",Center);
        else if (edit) Label(f.x+36,f.y+429,275,0,muted,L"保存后，队员需要重新准备",Center);
        else if (classic_) Label(f.x+29,f.y+429,296,0,gold,L"在购买菜单用现金提升生命和攻击",Center);
        else if (protect_) Label(f.x+36,f.y+429,275,0,muted,L"其他玩家需要输入密码才能加入",Center);
        Button(layout::Confirm,state.pending?L"提交中…":edit?L"保存设置":L"创建房间",Action::Confirm,Idle(),true);
        Button(layout::Cancel,L"取消",Action::Back,!state.pending);
        if (choices_.Open()) ChoiceList();
    }
    void RoomInfo() {
        auto f=layout::Options;
        const auto& r=state.view.current;
        PanelBase(f);
        Value(f.x+14,f.y+22,260,3,white,L"房间信息    No. %02u",unsigned(r.number));
        Rule(f.x+8,f.y+37,266);
        auto item=[&](int y,const wchar_t* label,const wchar_t* value,int x=114) {
            Label(f.x+10,f.y+y+11,x-13,1,silver,label);
            Inset(f.At(x,y,272-x,23));
            Label(f.x+x+6,f.y+y+11,260-x,0,white,value);
        };
        item(44,L"房间名",currentTitle_.data(),75);
        item(74,L"难度模式",r.classic?L"经典难度":L"现代难度");
        Label(f.x+10,f.y+115,101,1,silver,L"地图");
        Inset(f.At(114,104,158,23));
        MapLabel(f.x+120,f.y+115,146,white,r.map);
        MapImage(r.map,f.At(6,134,270,131));
        wchar_t text[32];
        swprintf_s(text,L"%u 人",unsigned(r.limit));
        item(272,L"人数上限",text);
        item(302,L"难度",r.classic?L"地图原始难度":layout::GradeName(r.grade));
        item(332,L"房间类型",r.locked?L"密码房间":L"公开房间");
        for (unsigned i=0;i<state.view.count;++i)
            if (state.view.players[i].id==r.leader) item(362,L"房主",players_[i].data());
        Rule(f.x+10,f.y+410,262);
        if (Leader()) Button(f.At(23,452,107,32),L"房间设置",Action::Edit,Idle() && r.phase==Phase::Waiting);
        Button(f.At(151,452,107,32),L"离开房间",Action::Back,!state.pending);
    }
    void TeamList() {
        const auto f=layout::Team;
        const auto& v=state.view;
        const auto& r=v.current;
        const bool waiting=r.phase==Phase::Waiting,leader=Leader();
        PanelBase(f);
        Value(f.x+14,f.y+22,350,3,white,L"玩家列表    %u / %u",unsigned(v.count),unsigned(r.limit));
        if (waiting && v.count>1) {
            unsigned count=0;
            for (unsigned i=0;i<v.count;++i) count+=(v.players[i].id==r.leader || v.players[i].ready);
            Value(f.x+531,f.y+22,141,1,allReady_?mint:muted,L"已就绪   %u / %u",count,unsigned(v.count));
        }
        CloseButton(f);
        for (int col=0;col<2;++col) {
            auto head=f.At(9+350*col,43,348,25);
            auto side=f.At(9+350*col,72,348,371);
            Fill(side,{24,36,46,220});Border(side,{55,72,83});
            Fade(head,{115,124,132},156,75);
            Label(head.x+9,head.y+12,43,0,white,L"序号");
            Label(head.x+56,head.y+12,194,1,white,L"玩家昵称");
            Label(head.x+244,head.y+12,88,1,white,L"状态",Center);
            for (unsigned row=0;row<layout::TeamRows;++row) {
                unsigned i=row*2+col;
                auto box=side.At(1,1+int(row)*23,346,23);
                bool here=i<v.count,available=i<r.limit;
                if (row%2) Fill(box,{3,4,5,64});
                if (!available) {
                    Fill(box,{1,1,3,76});
                    continue;
                }
                if (!here) {
                    Value(box.x+14,box.y+11,35,0,dim,L"%02u",i+1);
                    Label(box.x+55,box.y+11,209,0,dim,L"空位");
                    continue;
                }
                const auto& p=v.players[i];
                const bool self=p.id==v.self,owner=p.id==r.leader;
                if (p.id==target_) {
                    Fill(box,{133,104,54,129});Border(box,{190,153,97});
                } else if (!self && Hot(box)) Fill(box,{109,124,142,87});
                else if (self) Fill(box,{64,94,113,99});
                Value(box.x+14,box.y+11,35,0,muted,L"%02u",i+1);
                Label(box.x+55,box.y+11,182,1,self?gold:white,players_[i].data());
                Label(box.x+243,box.y+11,88,1,owner?gold:p.ready?mint:muted,
                      !waiting?PhaseText(r.phase):owner?L"房主":p.ready?L"已准备":L"未准备",Center);
                if (Idle() && waiting) Region(box,Action::Select,p.id);
            }
        }
        if (leader) {
            Button(f.At(29,452,99,32),L"转让房主",Action::Transfer,Idle() && waiting && target_);
            Button(f.At(133,452,99,32),L"移出队员",Action::Kick,Idle() && waiting && target_);
        }
        Button(f.At(577,452,108,32),waiting?(leader?L"开始游戏":ready_?L"取消准备":L"准备"):
               r.phase==Phase::Starting?L"载入中…":L"进入中…",Action::Primary,Idle() && waiting && (!leader || allReady_),true);
    }
    void Prompt() {
        const auto r=layout::Dialog;
        bool address=page_==Page::Address,lock=page_==Page::Password;
        bool kick=page_==Page::Kick,number=page_==Page::Number;
        PanelBase(r,true);
        Fill(r.At(0,0,r.w,3),gold);
        CloseButton(r);
        Label(r.x+36,r.y+46,310,3,white,address?L"房间服务器":number?L"按房号进入":lock?L"进入密码房间":
              kick?L"移出队员":L"离开房间");
        Rule(r.x+35,r.y+63,311);
        Label(r.x+36,r.y+87,310,1,silver,address?L"请输入服务器的 IPv4 地址和端口":lock?L"请输入房间密码":
              number?L"请输入房间号":kick?L"确定将这名队员移出房间吗？":L"确定离开当前房间并返回大厅吗？");
        if (address || lock || number) Field(layout::PromptField,address?address_:lock?password_:number_);
        else if (kick) {
            for (unsigned i=0;i<state.view.count;++i)
                if (target_==state.view.players[i].id) Caption(layout::PromptField,2,gold,players_[i].data());
        } else Caption(layout::PromptField,2,gold,currentTitle_.data());
        if (until_ && notice_[0]) Label(r.x+33,r.y+157,316,0,red,notice_.data());
        else if (address) Label(r.x+36,r.y+157,310,0,muted,L"例如 127.0.0.1:27015");
        else if (lock && Selected()) Value(r.x+36,r.y+157,310,0,gold,L"%02u    %ls",
            unsigned(Selected()->number),rooms_[unsigned(Selected()-state.view.list.data())].data());
        Button(r.At(47,186,130,32),address?L"连接大厅":kick?L"确认移出":page_==Page::Exit?L"离开房间":L"进入房间",
               Action::Confirm,!state.pending,true);
        Button(r.At(205,186,130,32),L"取消",Action::Back,!state.pending);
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
        clip_=new vgui::Panel(this,"MapCardClip");
        clip_->SetPaintEnabled(false);
        clip_->SetPaintBackgroundEnabled(false);
        clip_->SetPaintBorderEnabled(false);
        clip_->SetMouseInputEnabled(false);
        clip_->SetKeyBoardInputEnabled(false);
        title_=new Entry(this,"RoomTitle");
        password_=new Entry(this,"RoomPassword");
        address_=new Entry(this,"RoomAddress");
        number_=new Entry(this,"RoomNumber");
        title_->SetMaximumCharCount(int(Title{}.size()-1));
        password_->SetMaximumCharCount(int(Password{}.size()-1));
        address_->SetMaximumCharCount(21);
        number_->SetMaximumCharCount(3);
        number_->SetAllowNumericInputOnly(true);
        password_->SetTextHidden(true);
        title_->SetAllowNonAsciiCharacters(true);
        password_->SetAllowNonAsciiCharacters(true);
        title_->SetTabPosition(1);
        password_->SetTabPosition(2);
        address_->SetTabPosition(3);
        number_->SetTabPosition(4);
        // A manual launch can display the address prompt before Connect().
        art_.Prepare(LoadComponent()?library:nullptr);
        Sizes();
    }
    ~LobbyPanel() override {Hide();}
    void Show() {
        if (!IsVisible()) {
            previous_=vgui::input()->GetAppModalSurface();
            SetVisible(true);
            SetKeyBoardInputEnabled(true);
            SetMouseInputEnabled(true);
            vgui::input()->SetAppModalSurface(GetVPanel());
            seenReply_=0;seenResult_=Result::Ok;
            nickname_=ToWide(player);
            directory_=false;
            connectedAt_={};
            focusEntry_={};
            Sizes();
            Screen(Page::Root);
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
        EndDrag();
        choices_.Close();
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
        if (art_.RestoreFont()) {
            Fonts(GetScheme());
            Position();
            Repaint();
        }
        if (changed) {
            if (state.link!=Link::Online && page_!=Page::Root && page_!=Page::Address)
                Screen(Page::Root);
            Rebuild();
        }
        if (inputsPending_!=state.pending) {
            Position();
            if (!state.pending && page_==Page::Password) password_->RequestFocus();
            Repaint();
        }
        // Leave nested GameUI dialogs alone when the stock main menu opens late.
        auto* s=vgui::surface();
        if (vgui::input()->GetAppModalSurface()==GetVPanel()) {
            const int count=s->GetPopupCount();
            if (count && s->GetPopup(count-1)!=GetVPanel()) {
                auto top=s->GetPopup(count-1);
                if (top && !vgui::ipanel()->HasParent(top,GetVPanel()))
                    s->MovePopupToFront(GetVPanel());
            }
        }
        if (until_ && ((noticeField_ && noticeField_->Revision()!=noticeRevision_) || GetTickCount64()>=until_)) {
            until_=0;
            Repaint();
        } else if (changed) Repaint();
    }
    void OnCursorMoved(int x,int y) override {
        const int px=canvas_.LocalX(x),py=canvas_.LocalY(y);
        if (mx_==px && my_==py) return;
        mx_=px;my_=py;
        if (dragging_) picker_.scroll.Drag(my_,grip_);
        else if (choices_.Open()) choices_.Point(mx_,my_);
        else if (!state.pending && page_==Page::Root && Home()) focusEntry_.Point(mx_,my_);
        Repaint();
    }
    void OnCursorExited() override {if (!dragging_) mx_=my_=-1;Repaint();}
    void OnMousePressed(vgui::MouseCode code) override {
        if (code==vgui::MOUSE_LEFT) Pointer(false);
    }
    void OnMouseDoublePressed(vgui::MouseCode code) override {
        if (code==vgui::MOUSE_LEFT) Pointer(true);
    }
    void OnMouseReleased(vgui::MouseCode code) override {
        if (code==vgui::MOUSE_LEFT) {EndDrag();Repaint();}
    }
    void OnMouseCaptureLost() override {dragging_=false;EditablePanel::OnMouseCaptureLost();}
    void OnMouseWheeled(int delta) override {
        if (!delta || !Idle() || dragging_) return;
        delta=std::clamp(delta,-layout::TicketCount,layout::TicketCount);
        if (choices_.Open()) choices_.Move(-delta);
        else if (picker_.active) picker_.scroll.MoveRows(-delta);
        else if (page_==Page::Root && directory_ && !state.view.current.id) Click(delta>0?Action::Previous:Action::Next);
        Repaint();
    }
    void OnKeyCodeTyped(vgui::KeyCode code) override {
        const bool enter=code==vgui::KEY_ENTER || code==vgui::KEY_PAD_ENTER;
        const bool down=code==vgui::KEY_DOWN,up=code==vgui::KEY_UP;
        const bool next=code==vgui::KEY_PAGEDOWN,prev=code==vgui::KEY_PAGEUP;
        if (code==vgui::KEY_ESCAPE) {Click(Action::Back);return;}
        if (choices_.Open()) {
            if (enter) Choose(choices_.cursor);
            else if (down || up || next || prev)
                choices_.Move(down?1:up?-1:next?int(choices_.Count()):-int(choices_.Count()));
            else if (code==vgui::KEY_TAB) Choose();
            Repaint();return;
        }
        if (picker_.active) {
            int dx=code==vgui::KEY_LEFT?-1:code==vgui::KEY_RIGHT?1:0;
            const int dy=down?1:up?-1:next?3:prev?-3:0;
            if (enter) Click(Action::AcceptMap);
            else if (dx || dy) picker_.Move(dx+dy*layout::Columns,state.view.grades);
            Repaint();return;
        }
        if (page_==Page::Root && Home()) {
            if (state.pending) return;
            if (enter) Click(Idle() || Entrances[focusEntry_.index]==Action::Directory?
                             Entrances[focusEntry_.index]:Action::Refresh);
            else if (code==vgui::KEY_LEFT || up) focusEntry_.Step(false);
            else if (code==vgui::KEY_RIGHT || down || code==vgui::KEY_TAB) focusEntry_.Step(true);
            else {EditablePanel::OnKeyCodeTyped(code);return;}
            Repaint();return;
        }
        if (enter) {
            if (page_==Page::Root && state.link!=Link::Online) Click(Action::Refresh);
            else Click(page_==Page::Root?Action::Primary:Action::Confirm);
        } else if (next || prev) {
            if (page_==Page::Root && !state.view.current.id) Click(next?Action::Next:Action::Previous);
            Repaint();
        } else if (down || up) MoveSelection(down?1:-1);
        else EditablePanel::OnKeyCodeTyped(code);
    }
    void Paint() override {
        hitCount_=0;
        interactive_=page_==Page::Root;
        Heading();
        if (state.view.current.id) {
            RoomInfo();
            TeamList();
            if (interactive_) StatusLine();
        } else {
            if (directory_) Directory();
            else HomePage();
            ActivityPanel();
        }
        if (!interactive_) {
            vgui::surface()->DrawFlushText();
            SurfaceShade(picker_.active?207:185);
            interactive_=true;
            if (picker_.active) MapList();
            else if (Settings()) Form();
            else Prompt();
        }
        vgui::surface()->DrawFlushText();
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
