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
#include "warehouse_panel.hpp"
#include "warehouse_preview.hpp"

extern vgui::IEngineVGui* g_pEngineVGui;

namespace csol::client::roomsui {
namespace {
using namespace bing::rooms;
using Clock=ULONGLONG;
using Wide=std::array<wchar_t,96>;
enum class Page { Root,Warehouse,Create,Edit,Password,Number,Address,Kick,Exit };
enum class Action { Back,Menu,Home,Directory,Warehouse,Quick,Previous,Next,Primary,Create,Join,Number,Confirm,Select,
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
        SetBgColor(::Color(0,0,0,0));
        SetFgColor(::Color(0,0,0,255));
        SetSelectionTextColor(::Color(255,255,255,255));
        SetSelectionBgColor(::Color(93,93,93,255));
        SetSelectionUnfocusedBgColor(::Color(119,119,119,255));
        // This SDK draws the text, caret and IME in PaintBackground.
        // Keep the fill transparent over the supplied nine-slice.
        SetPaintBackgroundEnabled(true);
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
            s->DrawSetColor(218,219,219,255);
            s->DrawFilledRect(x-1,2,w-2,h-2);
            s->DrawSetTextColor(60,60,60,255);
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

class LobbyPanel final:public vgui::EditablePanel,private InventoryPanel<InventoryPreview> {
    unsigned Visible{layout::ListRows};
    const cvar_t* showFps_{};
    int hoveredEntry_{-1};
    bool keyboardEntry_{};
    std::array<Hit,64> hits_{};
    unsigned hitCount_{};
    Entry *title_{},*password_{},*address_{},*number_{},*search_{};
    unsigned searchRevision_{};
    bool warehouseCapture_{};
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
            Ribbon(140+index*3,r,enabled?255:140);
            const bool start=action==Action::Primary && state.view.current.id;
            if (start && enabled)
                Art(Leader()?(hot?50:49):51,r.At(-3,-3,112,37));
            Caption(r,primary?BallotFace:SmallBallotFace,!enabled?inactiveText:hot?ballotWhite:labelText,text);
        }
        if (enabled) Region(picker_.active?r:r.At(3,0,r.w-6,r.h),action);
    }
    void CloseButton(Rect frame) {
        Rect r=interactive_ && picker_.active?frame.At(908,1,20,20):frame.At(frame.w-38,6,30,30);
        const bool hot=!state.pending && Hot(r);
        const unsigned index=hot?(vgui::input()->IsMouseDown(vgui::MOUSE_LEFT)?2:1):0;
        if (art_.Ready() && interactive_ && picker_.active) ImageAt(art_.close[index],r);
        else if (art_.HasLobby()) Art(10+index,r.At(7,7,15,15));
        else Caption(r,2,hot?gold:white,L"×");
        if (!state.pending) Region(r,Action::Back);
    }
    void WarehouseCapture() {
        const bool active=WarehouseCaptured();
        if (active==warehouseCapture_) return;
        warehouseCapture_=active;
        vgui::input()->SetMouseCapture(active?GetVPanel():vgui::VPANEL(0));
    }
    void EndDrag() {
        if (page_==Page::Warehouse) {
            WarehouseCancel();
            WarehouseCapture();
        }
        if (!dragging_) return;
        dragging_=false;
        vgui::input()->SetMouseCapture(vgui::VPANEL(0));
    }
    void Position() {
        inputsPending_=state.pending;
        auto place=[&](Entry* edit,Rect r,bool show) {
            edit->SetBounds(X(r.x+3),Y(r.y+1),X(r.Right()-3)-X(r.x+3),Y(r.Bottom()-1)-Y(r.y+1));
            edit->Face(fonts_[SmallBallotFace]);
            edit->SetVisible(show);
            edit->SetKeyBoardInputEnabled(show && !choices_.Open() && !state.pending);
            edit->SetMouseInputEnabled(show && !choices_.Open() && !state.pending);
        };
        place(title_,layout::RoomName,FormVisible());
        place(password_,Settings()?layout::Secret:layout::PromptField,
              (FormVisible() && protect_) || page_==Page::Password);
        place(address_,layout::PromptField,page_==Page::Address);
        place(number_,layout::PromptField,page_==Page::Number);
        place(search_,WarehouseSearchBounds(),page_==Page::Warehouse);
        const auto r=layout::Grid;
        clip_->SetBounds(X(r.x),Y(r.y),X(r.Right())-X(r.x),Y(r.Bottom())-Y(r.y));
        clip_->SetVisible(picker_.active);
    }
    void Sizes() {
        int w{},h{};
        vgui::surface()->GetScreenSize(w,h);
        if (w<=0 || h<=0 || (w==canvas_.width && h==canvas_.height)) return;
        EndDrag();
        canvas_.ResizeDesktop(w,h);
        Visible=layout::ListRows+unsigned(layout::Desktop(canvas_,true).extension/27);
        if (visibleCount_ && !state.view.current.id) RevealSelection();
        SetBounds(0,0,w,h);
        Fonts(GetScheme());
        PositionWarehouse();
        Position();
    }
    void Screen(Page page) {
        EndDrag();
        if (page_==Page::Warehouse) HideWarehouse();
        if (page==Page::Warehouse) {
            search_->SetText(L"");
            searchRevision_=search_->Revision();
            OpenWarehouse();
        }
        choices_.Close();
        picker_.Cancel();
        hitCount_=0;
        page_=page;
        hoveredEntry_=-1;
        keyboardEntry_=false;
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
            auto next=map_==layout::ClassicTicket(modernMap_,v.classicMaps) ? modernMap_ : map_;
            if (!v.grades[next]) {
                if (v.grades[modernMap_]) next=modernMap_;
                else for (auto i:layout::BallotOrder) if (v.grades[i]) {next=i;break;}
                if (!v.grades[next]) {Notice(L"当前服务器尚未安装现代地图。");return;}
            }
            map_=next;
            grade_=SelectGrade(v.grades,map_,modernGrade_);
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
            map_=map;grade_=SelectGrade(v.grades,map,1);limit_=10;classic_=false;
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
            if (action==Action::Warehouse && art_.inventory.Ready()) {Screen(Page::Warehouse);return;}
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
            else if (!classic_ && !FixedGrade(map_)) choices_.Show(Popup::Grade,1,v.grades[map_],grade_);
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
            if (index>=0 && Idle() && picker_.Enabled(state.view.grades,unsigned(index))) {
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

    void Heading() {
        Backdrop();
        const layout::Desktop desk(canvas_,directory_);
        ArtQuad(5,0,0,canvas_.width,Px(64));
        const bool inRoom=state.view.current.id!=0;
        const bool inventory=page_==Page::Warehouse;
        const auto profile=Rect{desk.barLeft+6,desk.top+3,310,45};
        const bool online=state.link==Link::Online;
        const int nameX=showFps_ && showFps_->value>0?
            std::max(profile.x+8,canvas_.LocalX(64)):profile.x+8;
        Label(nameX,profile.y+11,profile.x+290-nameX,DefaultTitle,labelText,nickname_[0]?nickname_.data():L"幸存者");
        if (inRoom) Label(profile.x+8,profile.y+32,289,SmallBallotFace,helpText,currentTitle_.data());
        else Label(profile.x+8,profile.y+32,289,SmallBallotFace,helpText,
                   online?L"大灾变":state.link==Link::Connecting?L"连接中":L"未连接");
        // Inactive services keep their original place and visual identity,
        // with no hit target. Reuse the icon portion for Korean-only labels.
        constexpr unsigned keys[]{20,24,26,28,44,30,32,34,36,38,40};
        constexpr const wchar_t* labels[]{L"返回",L"VIP",L"公告",L"商店",L"仓库",L"制造所",
                                          L"任务",L"家族",L"数据",L"选项",L"结束"};
        for (unsigned i=0;i<std::size(keys);++i) {
            const auto r=desk.Task(i);
            const bool usable=i==0 || (!inRoom && ((!inventory && i>=9) || (i==4 && art_.inventory.Ready())));
            const bool hot=inventory?(i==4 || (!i && desk.InventoryExit(mx_,my_) && r.Contains(mx_,my_))):
                usable && !state.pending && Hot(r);
            const auto key=keys[i]+unsigned(hot);
            const int alpha=usable?255:132;
            if (i==0 && inRoom) Art(22+unsigned(hot),r);
            else if (!art_.HasLobby() || i==2 || i==4 || i==7) {
                Art(key,r.At(0,0,62,33),alpha,33);
                Caption(r.At(0,33,62,14),SmallBallotFace,hot?ballotWhite:usable?labelText:inactiveText,labels[i]);
            } else Art(key,r,alpha);
            if (!usable || state.pending) continue;
            Region(r,i==0?Action::Back:i==4?Action::Warehouse:i==9?Action::Address:Action::Menu);
        }
    }
    void HomePage() {
        const layout::Desktop desk(canvas_,false);
        Window(60,desk.lobby);
        constexpr const wchar_t* names[]{L"大灾变",L"快速进入",L"房间列表",L"输入房间号"};
        constexpr const wchar_t* hints[][2]{
            {L"新建房间",L"选择地图和游戏难度。"},
            {L"通过推荐房间目录",L"快速进入游戏吧！"},
            {L"搜索想要进入的房间或",L"自己创建后开始游戏。"},
            {L"输入队友的房间号",L"进入指定房间。"}};
        for (int i=0;i<layout::EntranceCount;++i) {
            const auto r=desk.Card(i);
            const bool enabled=Idle() || (i==2 && !state.pending);
            const bool focus=enabled && interactive_ && focusEntry_.index==i &&
                             (keyboardEntry_ || hoveredEntry_==i);
            if (art_.HasLobby()) Art(i,r,enabled?255:145);
            else PanelBase(r);
            Caption(r.At(12,249,186,28),Normal24,labelText,names[i]);
            Label(r.x+12,r.y+295,186,DefaultMiddle2,helpText,hints[i][0],Center);
            Label(r.x+12,r.y+310,186,DefaultMiddle2,helpText,hints[i][1],Center);
            if (focus) {
                vgui::surface()->DrawFlushText();
                Window(90,r.At(0,0,r.w,r.h-7));
            }
            if (enabled) Region(r,Entrances[i]);
        }
    }
    void ActivityPanel(const layout::Desktop& desk) {
        const auto& v=state.view;
        const auto users=desk.users,chat=desk.chat,banner=desk.season;
        const bool online=state.link==Link::Online;
        const auto* selected=directory_ && page_!=Page::Warehouse?Selected():nullptr;
        Window(60,users.At(0,23,users.w,users.h-23));
        Window(80,users.At(5,33,users.w-10,users.h-40));
        for (int i=0;i<4;++i) {
            auto r=users.At(5+i*70,0,69,28);
            Ribbon(i?176:173,r);
            Art(52+i,r.At(17,2,35,23),i?143:255);
        }
        if (online) {
            Label(users.x+18,users.y+55,257,SmallBallotFace,labelText,nickname_.data());
            for (unsigned i=0;offset_+i<visibleCount_ && i<unsigned((users.h-75)/24);++i) {
                const auto slot=filtered_[offset_+i];
                const auto& room=v.list[slot];
                const auto line=users.At(9,69+24*int(i),users.w-18,23);
                if (Hot(line)) Fill(line,{155,155,155,106});
                Value(line.x+8,line.y+11,40,SmallBallotFace,helpText,L"%02u",unsigned(room.number));
                Label(line.x+49,line.y+11,158,SmallBallotFace,labelText,rooms_[slot].data());
                Value(line.x+214,line.y+11,56,SmallBallotFace,helpText,L"%u/%u",unsigned(room.count),unsigned(room.limit));
                if (Idle()) Region(line,Action::Select,room.id);
            }
        } else Label(users.x+18,users.y+55,254,SmallBallotFace,helpText,ConnectionText(state.link));
        Window(60,chat.At(0,23,chat.w,chat.h-23));
        Window(80,chat.At(5,33,chat.w-10,chat.h-69));
        constexpr const wchar_t* titles[]{L"全部",L"家族",L"密语"};
        for (int i=0;i<3;++i) {
            const auto tab=chat.At(4+96*i,0,95,28);
            Ribbon(i?176:173,tab);
            Caption(tab,SmallBallotFace,i?inactiveText:labelText,titles[i]);
        }
        const int x=chat.x+19,y=chat.y+52;
        if (online) {
            Value(x,y,470,SmallBallotFace,{246,220,180},L"[%ls]  %ls 已进入大灾变大厅。",connectedAt_.data(),nickname_.data());
            Value(x,y+23,470,SmallBallotFace,labelText,L"房间   %u / %u       公开空位   %u       地图   %u",
                  unsigned(v.count),unsigned(v.capacity),publicRooms_,availableMaps_);
            if (selected) {
                Value(x,y+46,470,SmallBallotFace,labelText,L"%02u    %ls    %ls    %ls",
                    unsigned(selected->number),art_.Title(selected->map),
                    selected->classic?L"经典难度":layout::GradeName(selected->grade),PhaseText(selected->phase));
                Label(x,y+69,465,SmallBallotFace,helpText,
                      selected->locked?L"进入需要密码":layout::CanJoin(*selected)?L"双击房间或按回车键加入":L"暂时无法进入");
            }
        } else {
            Label(x,y,462,SmallBallotFace,labelText,ConnectionText(state.link));
            if (!directory_ && page_!=Page::Warehouse && state.link!=Link::Connecting)
                Button(chat.At(14,71,126,32),endpoint.port?L"重新连接":L"设置服务器",Action::Refresh);
        }
        if (page_==Page::Root && until_ && notice_[0]) Label(x,chat.Bottom()-55,470,SmallBallotFace,red,notice_.data());
        else if (state.pending && page_==Page::Root)
            Label(x,chat.Bottom()-55,470,SmallBallotFace,labelText,L"正在等待服务器确认…");
        const auto receiver=chat.At(8,chat.h-31,108,23);
        Window(110,receiver);
        Caption(receiver,SmallBallotFace,helpText,L"系统");
        const auto status=chat.At(116,chat.h-31,372,22);
        Window(110,status);
        Label(status.x+7,status.y+11,350,SmallBallotFace,helpText,online?L"已连接":ConnectionText(state.link));
        Window(60,banner);
        if (selected) {
            MapImage(selected->map,banner.At(10,12,188,91));
            Caption(banner.At(10,117,188,21),SmallBallotFace,labelText,art_.Title(selected->map));
            Caption(banner.At(10,142,188,21),SmallBallotFace,helpText,selected->classic?L"经典难度":layout::GradeName(selected->grade));
            Button(banner.At(41,banner.h-55,128,32),L"进入房间",Action::Join,Idle() && layout::CanJoin(*selected));
        } else {
            Art(19,banner.At(10,12,188,157));
            Caption(banner.At(10,172,188,banner.h-179),BallotFace,labelText,L"赛季准备中...");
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
    void EmptyList(Rect table) {
        const auto& v=state.view;
        const auto y=table.y+table.h/2;
        const wchar_t* text=state.link!=Link::Online?ConnectionText(state.link):
            openOnly_ && v.count?L"暂无可直接加入的公开房间":
            !layout::CanCreate(v)?L"当前没有可用地图":L"暂无房间";
        Label(table.x,y,table.w,BallotFace,helpText,text,Center);
        if (state.link!=Link::Online && state.link!=Link::Connecting) {
            if (endpoint.port) {
                Button({520,y+28,115,32},L"重新连接",Action::Refresh,true,true);
                Button({650,y+28,115,32},L"更换地址",Action::Address);
            } else Button({580,y+28,134,32},L"设置服务器",Action::Address,true,true);
        }
    }
    void Directory() {
        const auto& v=state.view;
        const layout::Desktop desk(canvas_,true);
        const auto f=desk.directory,t=desk.Table();
        const bool online=state.link==Link::Online;
        const auto* selected=Selected();
        Window(60,f);
        Label(f.x+41,f.y+27,82,DefaultTitle,labelText,L"房间列表");
        const auto refresh=f.At(123,14,32,32);
        const bool reload=!state.pending && !refreshAfter_ && state.link!=Link::Connecting;
        Button(refresh,L"",Action::Refresh,reload);
        Art(6,refresh.At(8,8,16,16),reload?255:110);
        if (online) Value(f.x+169,f.y+27,140,SmallBallotFace,helpText,L"%u / %u",unsigned(v.count),unsigned(v.capacity));
        Window(80,t);
        // Keep the native leading columns. The last cells in the CS 1.6
        // catalog show difficulty and phase instead of ranking restrictions.
        constexpr int starts[]{0,21,53,322,466,673,722,864,945};
        constexpr const wchar_t* titles[]{L"",L"No",L"房间名",L"游戏模式",L"地图",L"人数",L"游戏难度",L"状态"};
        auto cell=[&](Rect row,int col) {
            return row.At(starts[col]+1,0,starts[col+1]-starts[col]-2,row.h);
        };
        for (int col=0;col<8;++col) {
            const auto head=cell(t.At(0,2,945,19),col);
            Ribbon(160,head);
            Caption(head,SmallBallotFace,labelText,titles[col]);
        }
        if (!visibleCount_) EmptyList(t);
        for (unsigned i=0;offset_+i<visibleCount_ && i<Visible;++i) {
            const auto row=t.At(0,23+int(i)*27,t.w,27);
            const auto slot=filtered_[offset_+i];
            const auto& room=v.list[slot];
            const bool chosen=room.id==selected_;
            if (chosen || Hot(row)) Fill(row,{155,155,155,chosen?106:57});
            if (chosen) Window(130,row);
            if (room.locked) Lock(row.x+5,row.y+6,gold);
            wchar_t text[24];
            swprintf_s(text,L"%02u",unsigned(room.number));
            Caption(cell(row,1),SmallBallotFace,labelText,text);
            Caption(cell(row,2).At(4,0,258,row.h),BallotFace,labelText,rooms_[slot].data(),Left);
            Caption(cell(row,3),BallotFace,labelText,L"大灾变");
            Caption(cell(row,4),BallotFace,labelText,art_.Title(room.map));
            swprintf_s(text,L"%u/%u",unsigned(room.count),unsigned(room.limit));
            Caption(cell(row,5),SmallBallotFace,room.count==room.limit?red:labelText,text);
            Caption(cell(row,6),BallotFace,room.classic?gold:labelText,room.classic?L"经典难度":layout::GradeName(room.grade));
            Caption(cell(row,7),SmallBallotFace,room.phase==Phase::Playing?gold:labelText,PhaseText(room.phase));
            if (Idle()) Region(row,Action::Select,room.id);
        }
        if (online && visibleCount_>Visible) {
            const int y=desk.Command(0).y;
            Button({f.x+200,y,54,32},L"<",Action::Previous,Idle() && offset_>0);
            Value(f.x+266,y+16,69,SmallBallotFace,labelText,L"%u / %u",offset_/Visible+1,(visibleCount_+Visible-1)/Visible);
            Button({f.x+340,y,54,32},L">",Action::Next,Idle() && offset_+Visible<visibleCount_);
        }
        Button(desk.Command(0),L"返回",Action::Back,!state.pending);
        Button(desk.Command(1),openOnly_?L"全部房间":L"只看公开空位",Action::Filter,Idle());
        Button(desk.Command(2),L"新建房间",Action::Create,Idle() && layout::CanCreate(v),true);
        Button(desk.Command(3),L"进入房间",Action::Join,Idle() && selected && layout::CanJoin(*selected));
        Button(desk.Command(4),L"输入房间号",Action::Number,Idle());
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
            Card(index,r,index==map,int(index)==hover,picker_.Enabled(state.view.grades,index));
        }
        EndClip(clip_->GetVPanel());
        if (scroll.Range()) Thumb(scroll.Thumb());
        CloseButton(f);
        Label(info.x+6,info.y+15,194,BallotFace,ballotWhite,classic_?L"经典难度 · 选择地图":L"大灾变 · 选择地图");
        MapImage(map,layout::DetailImage);
        Label(info.x+7,layout::DetailImage.Bottom()+18,192,BallotFace,ballotWhite,art_.Title(map));
        int y=layout::DetailsTextY;
        for (const auto& line:DetailsFor(map,classic_)) {
            Label(info.x+7,y,info.w-14,BallotFace,ballotWhite,line.data());
            y+=layout::DetailsStep;
        }
        Button(layout::AcceptMap,L"确认选择",Action::AcceptMap,Idle() && picker_.Enabled(state.view.grades,map));
        Button(layout::CancelMap,L"取消",Action::Back);
    }
    void Combo(Rect r,const wchar_t* value,bool hot,bool enabled=true) {
        Window(100,r);
        Label(r.x+7,r.y+11,r.w-25,SmallBallotFace,enabled?fieldText:inactiveText,value);
        if (enabled) Art(7,r.At(r.w-15,9,7,4));
        if (hot) Window(90,r);
    }
    void Selector(Rect r,const wchar_t* value,Popup kind) {
        Combo(r,value,Hot(r) || choices_.type==kind);
        if (Idle()) Region(r,kind==Popup::Limit?Action::Capacity:Action::Difficulty);
    }
    void ChoiceList() {
        const auto f=choices_.Bounds();
        vgui::surface()->DrawFlushText();
        Window(120,f.At(-2,-3,f.w+4,f.h+6));
        const bool grade=choices_.type==Popup::Grade;
        for (unsigned i=0;i<choices_.Count();++i) {
            const auto n=choices_.first+i;
            const auto r=f.At(0,int(i)*choices_.Row,f.w,choices_.Row);
            const bool cursor=choices_.cursor==n;
            if (cursor) Fill(r,{155,155,155,255});
            if (grade) Label(r.x+8,r.y+11,r.w-28,SmallBallotFace,cursor?fieldText:labelText,layout::GradeName(n));
            else Value(r.x+8,r.y+11,r.w-28,SmallBallotFace,cursor?fieldText:labelText,L"%u 人",n);
        }
        if (choices_.first>choices_.lo) Chevron(f.Right()-11,f.y+14,false,labelText);
        if (choices_.first+choices_.Count()<=choices_.hi) Chevron(f.Right()-11,f.Bottom()-14,true,labelText);
    }
    void Field(Rect r,Entry* entry) {
        Window(100,r);
        if (entry->HasFocus()) Window(90,r);
    }
    void Form() {
        const auto f=layout::Sheet;
        const bool edit=page_==Page::Edit;
        Window(60,f);
        Caption(f.At(44,42,261,20),DefaultTitle,labelText,edit?L"房间设置":L"新建房间");
        CloseButton(f);
        auto label=[&](int x,int y,int width,const wchar_t* text) {
            Caption(f.At(x,y,width,16),SmallBallotFace,labelText,text,Left);
        };
        label(44,96,59,L"房间名");
        Field(layout::RoomName,title_);
        label(44,125,98,L"游戏模式");
        // Single-mode server. Its two mutually exclusive presets share the
        // original game-mode box. Only the selected ruleset controls Grade.
        for (unsigned i=0;i<2;++i) {
            const auto r=layout::Family(i);
            const bool selected=bool(i)==classic_,available=!i || state.view.classicMaps;
            Ribbon((selected?156:Hot(r) && available?153:150),r,available?255:125);
            Caption(r,SmallBallotFace,selected?ballotWhite:available?labelText:inactiveText,
                    i?L"经典难度":L"现代难度");
            if (Idle() && available) Region(r,Action::Family,i);
        }
        label(44,156,98,L"地图");
        const auto preview=layout::Preview;
        const bool hot=Hot(layout::MapName) || Hot(preview);
        Combo(layout::MapName,art_.Title(map_),hot);
        Region(layout::MapName,Action::OpenMap);
        MapImage(map_,preview);
        if (hot) Window(90,preview);
        Region(preview,Action::OpenMap);
        label(55,330,92,L"最大玩家数");
        label(55,360,92,L"游戏难度");
        wchar_t text[32]{};
        swprintf_s(text,L"%u 人",limit_);
        Selector(layout::Capacity,text,Popup::Limit);
        if (classic_) Combo(layout::Difficulty,L"地图原始难度",false,false);
        else if (FixedGrade(map_)) {
            swprintf_s(text,L"%ls（固定）",layout::GradeName(grade_));
            Combo(layout::Difficulty,text,false,false);
        } else Selector(layout::Difficulty,layout::GradeName(grade_),Popup::Grade);
        const auto p=layout::Protect;
        Check(p.At(0,2,19,19),protect_,Hot(p));
        Label(p.x+23,p.y+11,73,SmallBallotFace,Hot(p)?white:labelText,L"设置密码");
        Region(p,Action::ToggleLock);
        if (protect_) Field(layout::Secret,password_);
        else {
            Window(110,layout::Secret);
            Region(layout::Secret,Action::ToggleLock);
        }
        const auto tip=f.At(34,415,286,23);
        if (until_ && notice_[0]) Caption(tip,SmallBallotFace,red,notice_.data());
        else if (edit && state.view.current.locked)
            Caption(tip,SmallBallotFace,gold,protect_?L"留空保留原密码":L"保存后解除密码");
        else if (edit) Caption(tip,SmallBallotFace,helpText,L"保存后，队员需要重新准备");
        else if (classic_) Caption(tip,SmallBallotFace,helpText,L"购买菜单中按 S、D 提升生命和攻击");
        Button(layout::Confirm,state.pending?L"提交中…":edit?L"保存设置":L"新建房间",Action::Confirm,Idle(),true);
        Button(layout::Cancel,L"取消",Action::Back,!state.pending);
        if (choices_.Open()) ChoiceList();
    }
    void RoomInfo() {
        const auto f=layout::Options;
        const auto& r=state.view.current;
        Window(60,f);
        Caption(f.At(14,12,72,18),DefaultTitle,labelText,L"房间信息",Left);
        Value(f.x+91,f.y+21,182,SmallBallotFace,helpText,L"No. %02u",unsigned(r.number));
        auto item=[&](int y,const wchar_t* label,const wchar_t* value,int x=114) {
            Label(f.x+10,f.y+y+11,x-13,SmallBallotFace,labelText,label);
            Window(100,f.At(x,y,272-x,23));
            Label(f.x+x+6,f.y+y+11,260-x,SmallBallotFace,fieldText,value);
        };
        item(44,L"房间名",currentTitle_.data(),75);
        item(74,L"游戏模式",r.classic?L"大灾变  经典难度":L"大灾变  现代难度");
        item(104,L"地图",art_.Title(r.map));
        MapImage(r.map,f.At(6,134,270,131));
        wchar_t text[32];
        swprintf_s(text,L"%u 人",unsigned(r.limit));
        item(272,L"最大玩家数",text);
        item(302,L"房间类型",r.locked?L"密码房间":L"公开房间");
        for (unsigned i=0;i<state.view.count;++i)
            if (state.view.players[i].id==r.leader) item(332,L"房主",players_[i].data());
        item(422,L"游戏难度",r.classic?L"地图原始难度":layout::GradeName(r.grade));
        if (Leader()) Button(f.At(23,452,107,32),L"房间设置",Action::Edit,Idle() && r.phase==Phase::Waiting);
        Button(f.At(151,452,107,32),L"离开房间",Action::Back,!state.pending);
    }
    void TeamList() {
        const auto f=layout::Team;
        const auto& v=state.view;
        const auto& r=v.current;
        const bool waiting=r.phase==Phase::Waiting,leader=Leader();
        Window(60,f);
        Label(f.x+14,f.y+21,112,DefaultTitle,labelText,L"玩家列表");
        Value(f.x+129,f.y+21,90,SmallBallotFace,helpText,L"%u / %u",unsigned(v.count),unsigned(r.limit));
        Caption(f.At(545,12,120,18),SmallBallotFace,labelText,PhaseText(r.phase),Right);
        Art(waiting?13:14,f.At(671,11,20,20));
        const auto head=f.At(9,43,680,25);
        Art(46,head);
        Caption(head,BallotFace,ballotWhite,L"人类");
        for (int col=0;col<2;++col) {
            const auto side=f.At(9+350*col,72,348,371);
            Window(80,side);
            for (unsigned row=0;row<layout::TeamRows;++row) {
                const unsigned i=row*2+col;
                const auto box=side.At(1,1+int(row)*23,346,23);
                if (i>=r.limit) continue;
                if (i>=v.count) {
                    Value(box.x+14,box.y+11,35,SmallBallotFace,inactiveText,L"%02u",i+1);
                    continue;
                }
                const auto& p=v.players[i];
                const bool self=p.id==v.self,owner=p.id==r.leader;
                if (p.id==target_) Fill(box,{155,155,155,120});
                else if (!self && Hot(box)) Fill(box,{155,155,155,62});
                if (owner) Art(16,box.At(12,2,19,19));
                else Value(box.x+14,box.y+11,35,SmallBallotFace,helpText,L"%02u",i+1);
                Label(box.x+49,box.y+11,189,SmallBallotFace,self?gold:labelText,players_[i].data());
                Label(box.x+243,box.y+11,88,SmallBallotFace,owner?gold:p.ready?mint:helpText,
                      !waiting?PhaseText(r.phase):owner?L"房主":p.ready?L"已准备":L"未准备",Center);
                if (Idle() && waiting) Region(box,Action::Select,p.id);
            }
        }
        if (leader) {
            Button(f.At(29,452,90,32),L"转让房主",Action::Transfer,Idle() && waiting && target_);
            Button(f.At(133,452,90,32),L"移出队员",Action::Kick,Idle() && waiting && target_);
        }
        Button(f.At(577,452,108,32),waiting?(leader?L"开始游戏":ready_?L"取消准备":L"准备"):
               r.phase==Phase::Starting?L"载入中…":L"进入中…",Action::Primary,Idle() && waiting && (!leader || allReady_),true);
    }
    void Prompt() {
        const auto r=layout::Dialog;
        bool address=page_==Page::Address,lock=page_==Page::Password;
        bool kick=page_==Page::Kick,number=page_==Page::Number;
        PanelBase(r,true);
        CloseButton(r);
        Label(r.x+36,r.y+46,310,DefaultTitle,labelText,address?L"房间服务器":number?L"按房号进入":lock?L"进入密码房间":
              kick?L"移出队员":L"离开房间",Center);
        Label(r.x+36,r.y+87,310,SmallBallotFace,labelText,address?L"请输入服务器的 IPv4 地址和端口":lock?L"请输入房间密码":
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
        search_=new Entry(this,"ItemSearchText");
        search_->SetAllowNonAsciiCharacters(true);
        search_->SetMaximumCharCount(int(warehouse::Title{}.size()-1));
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
        search_->SetTabPosition(5);
        // A manual launch can display the address prompt before Connect().
        art_.Prepare(LoadComponent()?library:nullptr);
        PrepareWarehouse();
        Sizes();
    }
    ~LobbyPanel() override {Hide();ReleaseWarehouse();}
    void Show() {
        if (!IsVisible()) {
            previous_=vgui::input()->GetAppModalSurface();
            SetVisible(true);
            SetKeyBoardInputEnabled(true);
            SetMouseInputEnabled(true);
            vgui::input()->SetAppModalSurface(GetVPanel());
            seenReply_=0;seenResult_=Result::Ok;
            nickname_=ToWide(player);
            showFps_=engine.pfnGetCvarPointer?engine.pfnGetCvarPointer("cl_showfps"):nullptr;
            directory_=false;
            connectedAt_={};
            focusEntry_={};
            if (art_.inventory.Ready()) SelectWarehouseProfile();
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
        if (page_==Page::Warehouse) HideWarehouse();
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
        if (art_.AdvanceDesktop(GetTickCount64())) Repaint();
        if (art_.RestoreFont()) {
            Fonts(GetScheme());
            PositionWarehouse();
            Position();
            Repaint();
        }
        if (changed) {
            if (state.link!=Link::Online && page_!=Page::Root && page_!=Page::Address && page_!=Page::Warehouse)
                Screen(Page::Root);
            Rebuild();
        }
        if (inputsPending_!=state.pending) {
            Position();
            if (!state.pending && page_==Page::Password) password_->RequestFocus();
            Repaint();
        }
        if (page_==Page::Warehouse) {
            if (searchRevision_!=search_->Revision()) {
                warehouse::Title text{};
                search_->GetText(text.data(),sizeof(text));
                searchRevision_=search_->Revision();
                WarehouseSearch(text.data());
                Repaint();
            }
            if (TickWarehouse()) Screen(Page::Root);
            else {
                WarehouseCapture();
                if (AnimatingWarehouse()) Repaint();
            }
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
        if (page_==Page::Warehouse) WarehouseMove(mx_,my_);
        else if (dragging_) picker_.scroll.Drag(my_,grip_);
        else if (choices_.Open()) choices_.Point(mx_,my_);
        else if (!state.pending && page_==Page::Root && Home()) {
            const layout::Desktop desk(canvas_,false);
            int entry=-1;
            for (int i=0;i<layout::EntranceCount;++i) {
                if (!desk.Card(i).Contains(mx_,my_) || (!Idle() && i!=2)) continue;
                entry=i;
                focusEntry_.index=i;
                break;
            }
            if (entry>=0 && entry!=hoveredEntry_) art_.Hover();
            hoveredEntry_=entry;
            keyboardEntry_=false;
        }
        Repaint();
    }
    void OnCursorExited() override {
        if (!dragging_ && !warehouseCapture_) mx_=my_=-1;
        hoveredEntry_=-1;
        Repaint();
    }
    static int WarehouseButton(vgui::MouseCode code) {
        return code==vgui::MOUSE_LEFT?0:code==vgui::MOUSE_RIGHT?1:code==vgui::MOUSE_MIDDLE?2:-1;
    }
    void OnMousePressed(vgui::MouseCode code) override {
        if (page_==Page::Warehouse) {
            const auto button=WarehouseButton(code);
            if (button<0) return;
            RequestFocus();
            if (WarehouseMouse(mx_,my_,button)) Screen(Page::Root);
            else {WarehouseCapture();Repaint();}
            return;
        }
        if (code==vgui::MOUSE_LEFT) Pointer(false);
    }
    void OnMouseDoublePressed(vgui::MouseCode code) override {
        if (page_==Page::Warehouse) OnMousePressed(code);
        else if (code==vgui::MOUSE_LEFT) Pointer(true);
    }
    void OnMouseReleased(vgui::MouseCode code) override {
        if (page_==Page::Warehouse) {
            const auto button=WarehouseButton(code);
            if (button>=0) {WarehouseUp(mx_,my_,button);WarehouseCapture();Repaint();}
            return;
        }
        if (code==vgui::MOUSE_LEFT) {EndDrag();Repaint();}
    }
    void OnMouseCaptureLost() override {
        dragging_=false;
        if (warehouseCapture_) {warehouseCapture_=false;WarehouseCancel();Repaint();}
        EditablePanel::OnMouseCaptureLost();
    }
    void OnMouseWheeled(int delta) override {
        if (page_==Page::Warehouse) {
            if (delta) {WarehouseWheel(mx_,my_,delta);Repaint();}
            return;
        }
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
        if (page_==Page::Warehouse) {
            if (code==vgui::KEY_ESCAPE) {
                if (EscapeWarehouse()) Screen(Page::Root);
                else {WarehouseCapture();RequestFocus();}
            } else if (code==vgui::KEY_TAB) search_->RequestFocus();
            else if (enter) RequestFocus();
            Repaint();
            return;
        }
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
            else if (code==vgui::KEY_LEFT || up || code==vgui::KEY_RIGHT || down || code==vgui::KEY_TAB) {
                focusEntry_.Step(code==vgui::KEY_RIGHT || down || code==vgui::KEY_TAB);
                keyboardEntry_=true;
                hoveredEntry_=-1;
            }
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
        if (page_==Page::Warehouse) {
            const layout::Desktop desk(canvas_,true);
            if (desk.extension) ActivityPanel(desk);
            PaintWarehouse(mx_,my_,!search_->HasFocus() && !search_->GetTextLength());
            return;
        }
        if (state.view.current.id) {
            RoomInfo();
            TeamList();
            if (interactive_) StatusLine();
        } else {
            if (directory_) Directory();
            else HomePage();
            ActivityPanel(layout::Desktop(canvas_,directory_));
        }
        if (!interactive_) {
            vgui::surface()->DrawFlushText();
            SurfaceShade(picker_.active?207:139);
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
