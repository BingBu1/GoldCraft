// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime.hpp"
#include "resource_refresh.hpp"
#include "menu_font.hpp"
#include "menu_input.hpp"
#include "menu_panel.hpp"
#include "../menu_layout.hpp"
#include "overlay_layers.hpp"
#include "buy_menu.hpp"
#include "hud_style.hpp"
#include "scenario/core/scenario_upgrades.hpp"
#include "command_chain.hpp"
#include "weapons/weapon_inventory.hpp"
#include "../buy_menu.hpp"
#include "../image_codec.hpp"
#include <VGUI/ISurface.h>
#include <VGUI/IInput.h>
#include <VGUI/IClientVGUI.h>
#include <IVGUI2Extension.h>
#include <SDL2/SDL_events.h>
#include <usercmd.h>
#include <in_buttons.h>
#include <vgui_controls/TextEntry.h>
#include <vgui_controls/RichText.h>
#include <vgui_controls/ScrollBar.h>
#include <vgui_controls/ScrollBarSlider.h>
#include <vgui_controls/Button.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <ostream>
#include <cwctype>
#include <cwchar>
#include <memory>
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include "warehouse_store.hpp"

namespace csol::client {
namespace {
using namespace csol::buy;
namespace classic = csol::scenario::classic;
vgui::ISurface* surface{};
vgui::ISchemeManager* schemes{};
vgui::IInput* input{};
IClientVGUI* clientUI{};
IVGUI2Extension* extension{};
vgui::HFont font{},titleFont{};
vgui::HFont tabFont{},closeFont{};
MenuFontCache menuFonts;
int fontRecipeTall{},titleRecipeTall{},tabRecipeTall{};
menu::Viewport menuViewport{640,480};
menu::Rect menuRoot;
std::array<menu::Rect,2> teamPixels;
menu::SearchPlacement searchPixels;
int screenW{},screenH{},fontScreenW{},fontScreenH{};
bool fontRefreshPending{};
HANDLE privateFont{};
Presentation presentation;
const char* negotiatedMenuResource = LegacyPresentationResource;
bool arsenalCatalog{};
const char* MenuResource(bool) { return negotiatedMenuResource; }
bool capability{},equipmentCatalog{},loaded{},visible{},catalogReady{},swallowMouse{},restoreMouse{};
bool inputSuspended{};
bool quickShop{}, awaitingShop{}, groupedOffers{}, prepared{};
bool receivedBegin{};
bool classicOffer{};
constexpr int ClassicFirst = 42;
constexpr MenuRect ClassicRow(int row) { return {375, 50 + row * 45, 210, 40}; }
constexpr classic::Stat ClassicStat(int row)
{
    return row ? classic::Stat::Attack : classic::Stat::Health;
}
struct ClassicLabel
{
    std::wstring_view text;
    int width{},height{};
    void Measure(const wchar_t* label)
    {
        text = label;
        surface->GetTextSize(font,label,width,height);
    }
};
struct ClassicLine
{
    wchar_t level[24]{}, value[32]{};
    int displayed{};
    // Views refer only to the fixed buffers above or to string literals.
    ClassicLabel title,preview,price,action;
    vgui::HFont measuredFont{};
    bool enabled{};
};
std::array<ClassicLine,2> classicLines{};
unsigned upgradeRequests{};
MenuButtonInput leftInput,rightInput;
int team=2;
cvar_t* favoriteCvars[2]{};
Favorites favorites{};
std::wstring query;
vgui::DHANDLE<vgui::TextEntry> searchEntry;
class WeaponDescription;
std::unique_ptr<MenuLayerPanel> menuLayer;
MenuPaintPanel* detailPanel{};
WeaponDescription* descriptionPanel{};
int detailLayoutItem=-1,detailLayoutW{},detailLayoutH{};
int menuLayerScreenW{},menuLayerScreenH{};
vgui::HFont detailLayoutFont{};
std::uint16_t request{};
// Host CSOBuy acknowledgements are independent of the original local Close.
// The wire token is 16-bit: fixed 128 KiB storage bounds every outstanding
// ordinary reply without allocating or locking subsequent menu input.
std::array<std::uint16_t,1u<<16> submittedPurchases{};
int category=-1,page{},hover=-1,balance{},fontHeight{},left{},top{};
float scale=1,angles[3]{};
double requestedAt{};
std::wstring status,menuTitle,listTitle,favoriteDescription,balanceText=L"0";
std::array<std::wstring,2> teamLabels;
std::unordered_map<int,std::wstring> itemNames,searchNames,priceText;
struct CachedWeaponInfo {std::wstring description;std::array<std::wstring,10> values;};
std::unordered_map<int,CachedWeaponInfo> infoItems;
std::array<std::wstring,10> attributeLabels;
std::array<std::wstring,3> gradeLabels;
std::wstring priceLabel;
int detailItem{};
std::unordered_map<int,Packet> offers;
std::unordered_map<std::string,int> textures;
std::unordered_map<const MenuTexture*,int> imageRefs;
std::vector<const Item*> visibleRows;
int rowsCategory=-2;
xcommand_t oldBuy{},oldCancel{},oldRebuy{};
pfnUserMsgHook oldVGUI{},oldShowMenu{};
unsigned rejected{},purchases{},draws{},restores{};
constexpr const wchar_t* categories[]{L"手枪",L"霰弹枪",L"微型冲锋枪",L"自动步枪",L"机枪",L"主武器弹药",L"副武器弹药",L"装备",L"近身武器",L"结束武器选择"};
constexpr char favoriteKeys[]="sdfgzxcv";
void Layout();
void PrepareImages();
void PrepareDetailControls();
void UpdateDetail();
void SuspendInput();
void LoadFavorites()
{
    favorites = ParseFavorites(favoriteCvars[team-1] ? favoriteCvars[team-1]->string : "");
    for (auto& id : favorites)
    {
        if (const auto* item = Find(id); item && !IsDirectPurchaseItem(*item))
            id = 0;
    }
}
void SaveFavorites(){const auto text=SerializeFavorites(favorites);engine.Cvar_Set(favoriteCvars[team-1]->name,text.c_str());}
std::wstring Wide(const std::string& text){int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);if(n<=0)return{};std::wstring s(n,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),s.data(),n);return s;}
bool Focused(){DWORD pid{};GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId();}
void RestoreMouse()
{
    if(!restoreMouse||!Focused()||(engine.Con_IsVisible&&engine.Con_IsVisible()))return;
    if(input){input->SetMouseCapture(0);input->SetCursorOveride(0);}
    if(surface){surface->SetCursor(1);surface->LockCursor();}
    if(downstream.IN_ClearStates)downstream.IN_ClearStates();
    if(downstream.IN_ActivateMouse)downstream.IN_ActivateMouse();
    restoreMouse=false;++restores;
}
void Close(bool gameplay=true)
{
    const bool hadMenu=visible;
    visible=false;catalogReady=false;classicOffer=false;
    awaitingShop=false;groupedOffers=false;receivedBegin=false;
    if(menuLayer)menuLayer->SetVisible(false);
    if(!hadMenu)return;
    hover=-1;swallowMouse=true;inputSuspended=false;leftInput.Reset();rightInput.Reset();
    if(searchEntry){searchEntry->SetVisible(false);searchEntry->SetKeyBoardInputEnabled(false);}
    // A stock VGUI Buy panel can own SDL/VGUI input after its children close.
    // Hide that owner before handing the cursor back to native game input.
    if(clientUI)clientUI->HideAllVGUIMenu();
    if(input){input->SetMouseCapture(0);input->SetCursorOveride(0);}
    restoreMouse=gameplay;if(gameplay)RestoreMouse();
}
bool Load()
{
    if(loaded)return true;
    try{const auto bytes=ReadResource(MenuResource(equipmentCatalog));presentation=ParsePresentation({reinterpret_cast<const char*>(bytes.data()),bytes.size()});fontScreenW=fontScreenH=0;
        menuTitle=Wide(presentation.title);listTitle=Wide(presentation.listTitle);favoriteDescription=Wide(presentation.favoriteDescription);
        for(int i=0;i<2;++i)teamLabels[i]=Wide(presentation.teamNames[i]);
        itemNames.clear();searchNames.clear();
        for(const auto& item:Catalog()){
            const auto original=presentation.weaponInfo.items.find(item.id);
            itemNames.emplace(item.id,Wide(original==presentation.weaponInfo.items.end()?item.name:original->second.name));
            auto search=itemNames.at(item.id)+L" "+Wide(item.alias);std::transform(search.begin(),search.end(),search.begin(),std::towlower);searchNames.emplace(item.id,std::move(search));
        }
        infoItems.clear();priceLabel=Wide(presentation.weaponInfo.priceLabel);
        for(int i=0;i<10;++i)attributeLabels[i]=Wide(presentation.weaponInfo.attributeLabels[i]);
        for(int i=0;i<3;++i)gradeLabels[i]=Wide(presentation.weaponInfo.gradeLabels[i]);
        for(const auto& [id,detail]:presentation.weaponInfo.items){CachedWeaponInfo cached;cached.description=Wide(detail.description);for(int i=0;i<10;++i)cached.values[i]=Wide(detail.values[i]);infoItems.emplace(id,std::move(cached));}
        PrepareImages();loaded=true;return true;}
    catch(const std::exception& e){engine.Con_Printf("CSOL 购买菜单资源：%s\n",e.what());return false;}
}
void RequestOffers(bool open)
{
    if(++request==0)++request;
    submittedPurchases[request]=0;
    classicOffer=false;
    offers.clear();priceText.clear();catalogReady=false;rowsCategory=-2;
    awaitingShop=open;groupedOffers=false;receivedBegin=false;
    requestedAt=engine.GetClientTime();
    char command[40];
    std::snprintf(command,sizeof(command),"%s %u\n",open ? "csol_weapon_shop" : "csol_buy_menu",unsigned(request));
    engine.pfnServerCmd(command);
}
void Refresh()
{
    RequestOffers(false);
}
bool ExpireRequest()
{
    if(!visible||catalogReady||engine.GetClientTime()-requestedAt<=5)return false;
    classicOffer=false;catalogReady=false;status=L"购买请求超时；请关闭后重试";
    return true;
}
void ResumeInput()
{
    inputSuspended=false;
    if (menuLayer)
    {
        menuLayer->SetMouseInputEnabled(true);
        surface->MovePopupToFront(menuLayer->GetVPanel());
    }
    if(searchEntry)searchEntry->SetMouseInputEnabled(true);
    leftInput.Reset(input->IsMouseDown(vgui::MOUSE_LEFT));
    rightInput.Reset(input->IsMouseDown(vgui::MOUSE_RIGHT));
    if(downstream.IN_DeactivateMouse)downstream.IN_DeactivateMouse();
    surface->UnlockCursor();
    surface->SetCursor(2);
}
void OpenMenu(bool fallback,bool admitted=false)
{
    if(visible){Close();return;}
    if(!capability||!surface||!input||!extension||!Load()){if(fallback){if(oldBuy)oldBuy();else engine.pfnServerCmd("buy\n");}return;}
    Close(false);
    if(clientUI)clientUI->HideAllVGUIMenu();
    ClearNativeWeaponSelection();
    if(oldShowMenu){unsigned char clear[5]{};oldShowMenu("ShowMenu",sizeof(clear),clear);}
    if (engine.pfnGetCvarString)
        warehouse::Profiles().Select(warehouse::LocalPlayer(engine.pfnGetCvarString("name")));
    warehouse::Profiles().Poll();
    visible=true;restoreMouse=false;detailItem=0;category=-1;page=0;hover=-1;rowsCategory=-2;query.clear();status=L"正在获取商品与余额…";LoadFavorites();
    if(!searchEntry&&g_pVGuiInput2&&g_pVGuiSurface2&&g_pVGui&&g_pVGuiPanel){
        searchEntry=new vgui::TextEntry(nullptr,"CSOLBuySearch");searchEntry->SetParent(surface->GetEmbeddedPanel());
        if(font)searchEntry->SetFont(font);
        searchEntry->SetAllowNonAsciiCharacters(true);
        searchEntry->SetMaximumCharCount(48);searchEntry->SetCatchEnterKey(true);searchEntry->SetZPos(300);
    }
    // SetParent inherits the parent's keyboard flag. Open with no active edit.
    PrepareDetailControls();
    if(searchEntry){searchEntry->SetText(L"");searchEntry->SetVisible(true);searchEntry->SetKeyBoardInputEnabled(false);}
    Layout();UpdateDetail();
    engine.GetViewAngles(angles);
    if(Focused())ResumeInput();
    else SuspendInput();
    if (!admitted) Refresh();
}
void Open()
{
    if (visible) { Close(); return; }
    if (!capability) { OpenMenu(true); return; }
    // The server checks the buy bit (MP 11410A07). Only a matching Begin
    // can take input. Legacy servers still send a separate VGUI 28 / #Buy.
    if (quickShop) {
        if (awaitingShop && engine.GetClientTime()-requestedAt <= 5) {
            awaitingShop=false;
            return;
        }
        RequestOffers(true);
        return;
    }
    engine.pfnServerCmd("csol_weapon_shop\n");
}
void Cancel(){if(visible||awaitingShop)Close();else if(oldCancel)oldCancel();}
const std::vector<const Item*>& Rows()
{
    if(rowsCategory!=category){visibleRows.clear();visibleRows.reserve(Catalog().size()+warehouse::PageSize);rowsCategory=category;
        auto needle=query;std::transform(needle.begin(),needle.end(),needle.begin(),std::towlower);
        for (const auto& item:Catalog()) {
            if ((!query.empty() || item.category==category) && warehouse::Eligible(item) &&
                (item.source!=WeaponSource::Csol || offers.contains(item.id)) &&
                (arsenalCatalog || !guest::cof::arsenal::Find(item.id)) &&
                (equipmentCatalog || !guest::cof::light::Find(item.id)) && InTeamList(item,team) &&
                (needle.empty() || searchNames.at(item.id).find(needle)!=std::wstring::npos))
                visibleRows.push_back(&item);
        }
        // Only remap rows already admitted by this menu revision, team and
        // quote. Leave unassigned shortcuts empty. Keep the original search
        // and offer order for everything that did not fit on the first page.
        if (query.empty()) if (const auto* slots=warehouse::Profiles().Current().order.Edited(team,category)) {
            std::array<const Item*,warehouse::PageSize> first{};
            std::erase_if(visibleRows,[&](const Item* item) {
                bool pinned=false;
                for (int i=0;i<warehouse::PageSize;++i) if ((*slots)[i]==item->id) {
                    first[i]=item;
                    pinned=true;
                }
                return pinned;
            });
            visibleRows.insert(visibleRows.begin(),first.begin(),first.end());
        }
    }
    return visibleRows;
}
void Purchase(const Item& item)
{
    if (!visible || !catalogReady || !IsDirectPurchaseItem(item)) return;
    auto it=offers.find(item.id);if(it==offers.end()||it->second.result!=Result::Available){status=L"此商品当前不可购买";return;}
    if(balance<it->second.price){status=L"金钱不足";return;}
    submittedPurchases[request]=item.id;
    std::string command="csol_buy "+std::to_string(request)+" "+std::to_string(item.id)+"\n";engine.pfnServerCmd(command.data());
    // Original mode15 state0: 18130B754 sends, 18130B75D closes on the same
    // stack. A later authority reply must not keep input/cursor ownership.
    Close();
}
// Mode 15 replaces the favorites panel. Reserve its input even while the
// level message and the menu quote are arriving, or an upgrade is disabled.
bool ClassicPanel()
{
    return classicOffer || ClassicUpgrades().has_value();
}
bool ClassicShop()
{
    return visible && classicOffer && ClassicUpgrades().has_value();
}
void UpdateClassicShop()
{
    if (!ClassicShop()) return;
    const auto levels = *ClassicUpgrades();
    const auto wallet = HudStyleMoneyState();
    if (wallet.known && wallet.amount >= 0 && wallet.amount != balance)
    {
        balance = wallet.amount;
        balanceText = std::to_wstring(balance);
    }
    for (int i=0; i<2; ++i)
    {
        auto& line = classicLines[i];
        const int level = levels.Get(ClassicStat(i));
        if (line.displayed == level) continue;
        line.displayed = level;
        line.measuredFont = 0;
        const auto value = i ? classic::AttackPercent : classic::MaxHealth;
        std::swprintf(line.level,std::size(line.level),L"%ls  Lv.%d",i ? L"攻击力" : L"生命值",level);
        if (level == classic::Limit)
            std::swprintf(line.value,std::size(line.value),i ? L"%d%%" : L"%d HP",value(level));
        else
            std::swprintf(line.value,std::size(line.value),i ? L"%d%%  →  %d%%" : L"%d  →  %d HP",
                value(level),value(level+1));
    }
}
void BuyLevel(int row)
{
    if (!ClassicShop() || ExpireRequest() || row < 0 || row >= 2 || inputSuspended || view.health <= 0 ||
        view.spectator || (engine.Con_IsVisible && engine.Con_IsVisible())) return;
    // A Money message may have arrived since the last HUD frame.
    UpdateClassicShop();
    if (!ClassicUpgrades()->Available(ClassicStat(row),balance)) return;
    char command[32];
    std::snprintf(command,sizeof(command),"%s %u\n",row ? "dmgup" : "hup",unsigned(request));
    classicOffer = false;
    ++upgradeRequests;
    surface->PlaySound("zombi/TD_Heal.wav");
    engine.pfnServerCmd(command);
    Close();
}
void Select(int row)
{
    if(row<0||row>=10)return;
    if(row==9){if(category<0&&query.empty())Close();else{category=-1;query.clear();if(searchEntry)searchEntry->SetText(L"");page=0;rowsCategory=-2;}return;}
    if(category<0&&query.empty()){if(row==5||row==6){const auto* item=Find(row==5?2001:2002);if(item)Purchase(*item);}else{category=row+1;page=0;hover=-1;}return;}
    const auto& rows=Rows();const int index=page*9+row;if(index<int(rows.size())&&rows[index])Purchase(*rows[index]);
}
void StartRebuy()
{
    if(!visible)return;
    // Original menu command18130B455..B4C6 is distinct from the F2 wrapper.
    engine.pfnServerCmd("rebuy_in\n");
    Close();
}
void Rebuy()
{
    if(!capability){if(oldRebuy)oldRebuy();else engine.pfnServerCmd("rebuy\n");return;}
    // Human-requested deviation2026-11-10: omit the original shared0.1s
    // input interval. Each invocation reaches the authoritative server.
    // The server owns the equipment snapshot and completes its entire replay.
    engine.pfnServerCmd("cl_rebuy\n");
}
void AcceptItem(const Packet& p)
{
    const auto* item = Find(p.id);
    if (!item || !IsDirectPurchaseItem(*item)) return;
    // Only verified CSOL knife selections carry a zero quote.
    if (item->source == WeaponSource::Csol && (p.price == 0) != (item->extendedPrice == 0)) {
        offers.erase(p.id);
        priceText.erase(p.id);
        rowsCategory = -2;
        return;
    }
    offers[p.id] = p;
    priceText[p.id] = L"$" + std::to_wstring(p.price);
}
int Receive(const char*,int size,void* data)
{
    SynchronizeSession();Packet p;
    if (!data || size!=MessageBytes) {++rejected;return 0;}
    const std::span<const std::uint8_t> bytes(static_cast<const std::uint8_t*>(data),MessageBytes);
    if (bytes[0]==2) {
        OfferGroup items;
        if (!DecodeOfferGroup(bytes,items)) {++rejected;return 0;}
        if (!visible || !groupedOffers || !receivedBegin || catalogReady ||
            items.front().request!=request || ExpireRequest()) return 1;
        for (auto& offer:items) {
            offer.balance=balance;
            AcceptItem(offer);
        }
        return 1;
    }
    if (!Decode(bytes,p)) {++rejected;return 0;}
    if(p.kind==Kind::Capability){
        const bool withArsenal = p.id == ArsenalPresentationRevision || p.id == 30 || p.id == 27 || p.id == 24 || p.id == 21 || p.id == LegacyArsenalPresentationRevision;
        const bool withEquipment = withArsenal || p.id == EquipmentPresentationRevision || p.id == 29 || p.id == 26 || p.id == 23 || p.id == 20 ||
            p.id == LegacyEquipmentPresentationRevision;
        const char* resource;
        switch (p.id)
        {
        case PresentationRevision: resource = PresentationResource; break;
        case EquipmentPresentationRevision: resource = EquipmentPresentationResource; break;
        case ArsenalPresentationRevision: resource = ArsenalPresentationResource; break;
        case 28: resource = R15PresentationResource; break;
        case 29: resource = R15EquipmentPresentationResource; break;
        case 30: resource = R15ArsenalPresentationResource; break;
        case 25: resource = R14PresentationResource; break;
        case 26: resource = R14EquipmentPresentationResource; break;
        case 27: resource = R14ArsenalPresentationResource; break;
        case 22: resource = R13PresentationResource; break;
        case 23: resource = R13EquipmentPresentationResource; break;
        case 24: resource = R13ArsenalPresentationResource; break;
        case 19: resource = PreviousPresentationResource; break;
        case 20: resource = PreviousEquipmentPresentationResource; break;
        case 21: resource = PreviousArsenalPresentationResource; break;
        case LegacyEquipmentPresentationRevision: resource = LegacyEquipmentPresentationResource; break;
        case LegacyArsenalPresentationRevision: resource = LegacyArsenalPresentationResource; break;
        default: resource = LegacyPresentationResource; break;
        }
        if (negotiatedMenuResource != resource && (loaded || prepared)) InvalidateBuyResources();
        quickShop = p.request == ShopQuoteVersion;
        negotiatedMenuResource = resource;
        arsenalCatalog = withArsenal; equipmentCatalog = withEquipment; capability = true; return 1;
    }
    if(p.kind==Kind::Result && p.result!=Result::Available && p.id && submittedPurchases[p.request]==p.id)
    {
        submittedPurchases[p.request]=0;
        if(p.result==Result::Success)++purchases;
        return 1;
    }
    if (awaitingShop && p.request==request) {
        if (p.kind==Kind::Result) {awaitingShop=false;return 1;}
        if (p.kind!=Kind::Begin) return 1;
        awaitingShop=false;
        if (p.id || p.result!=Result::Available || p.team!=2 ||
            (p.price && p.price!=classic::Price) || engine.GetClientTime()-requestedAt>5 ||
            view.health<=0 || view.spectator || (engine.Con_IsVisible && engine.Con_IsVisible())) return 1;
        OpenMenu(false,true);
        groupedOffers=visible;
    }
    if(!visible||p.request!=request)return 1;
    if(ExpireRequest())return 1;
    if(p.kind==Kind::Result)
    {
        if(p.result==Result::Unavailable && !p.id){Close();return 1;}
        return 1;
    }
    if(balance!=p.balance){balance=p.balance;balanceText=std::to_wstring(balance);}
    switch(p.kind){
    case Kind::Begin:
        classicOffer = p.id==0 && p.price==classic::Price && p.result==Result::Available;
        receivedBegin=true;
        offers.clear();priceText.clear();catalogReady=false;rowsCategory=-2;
        UpdateClassicShop();
        break;
    case Kind::Item:
        AcceptItem(p);
        break;
    case Kind::End:catalogReady=true;rowsCategory=-2;status=L"";UpdateClassicShop();break;
    default:break;
    }
    return 1;
}
int VGUI(const char* name,int size,void* data)
{
    if(capability&&data&&size>0){const auto id=*static_cast<const unsigned char*>(data);if(id>=28&&id<=34){if(!visible)OpenMenu(false);return visible?1:(oldVGUI?oldVGUI(name,size,data):1);}if(visible)Close(false);}
    return oldVGUI?oldVGUI(name,size,data):1;
}
int ShowMenu(const char* name,int size,void* data)
{
    const auto* b=static_cast<const unsigned char*>(data);
    if(capability&&b&&size==9&&b[3]==0&&!std::memcmp(b+4,"#Buy\0",5)){if(!visible)OpenMenu(false);if(visible)return 1;}
    return oldShowMenu?oldShowMenu(name,size,data):1;
}
float HorizontalScale(){return presentation.normalizedLayout?menuViewport.XScale():scale;}
int X(int x){return left+int(x*HorizontalScale());}int Y(int y){return top+int(y*scale);}
menu::Rect PixelBounds(const MenuRect& r){return {X(r.x),Y(r.y),int(r.w*HorizontalScale()),int(r.h*scale)};}
menu::Rect FavoriteBounds(int index)
{
    if(!presentation.normalizedLayout)return PixelBounds(presentation.favorites[index]);
    const auto& parent=presentation.favoritePanel;const auto root=menuViewport.Child(menuRoot,parent.x,parent.y,parent.w,parent.h);
    const auto& r=presentation.favorites[index];return menuViewport.Child(root,r.x,r.y,r.w,r.h);
}
std::array<menu::Rect,2> TeamBounds()
{
    if(!presentation.normalizedLayout)return {PixelBounds(presentation.teams[0]),PixelBounds(presentation.teams[1])};
    return teamPixels;
}
menu::SearchPlacement SearchBounds()
{
    if(!presentation.normalizedLayout)return {{},PixelBounds(presentation.search),{}};
    return searchPixels;
}
menu::Rect CloseBounds()
{
    return presentation.normalizedLayout?menu::CloseButton(menuRoot,screenH):
        PixelBounds({presentation.width-25,5,20,20});
}
void PrepareImage(const MenuTexture& image)
{
    if(image.path.empty())return;
    auto[it,inserted]=textures.try_emplace(image.path,0);
    if(inserted)try{
        const auto decoded=DecodeTGA(ReadResource(image.path.c_str()));
        if(decoded.Width!=image.width||decoded.Height!=image.height)throw std::runtime_error("buy image dimensions changed");
        it->second=surface->CreateNewTextureID(true);surface->DrawSetTextureRGBA(it->second,decoded.RGBA.data(),decoded.Width,decoded.Height,1,true);
    }catch(const std::exception& error){engine.Con_Printf("CSOL buy image: %s\n",error.what());}
    imageRefs.emplace(&image,it->second);
}
void PrepareImages()
{
    // Called while loading presentation, before visibility; Paint only uses
    // immutable handles and never performs disk reads, decoding or uploads.
    imageRefs.clear();
    for(const auto& image:presentation.frame)PrepareImage(image);
    for(const auto& group:presentation.buttons)for(const auto& image:group)PrepareImage(image);
    for(const auto& group:presentation.tabs)for(const auto& image:group)PrepareImage(image);
    for(const auto& image:presentation.close)PrepareImage(image);
    for(const auto& image:presentation.slotBackground)PrepareImage(image);
    PrepareImage(presentation.keyboard);PrepareImage(presentation.favoriteBackground);
    PrepareImage(presentation.weaponInfo.background);PrepareImage(presentation.weaponInfo.divider);
    for(const auto& [id,image]:presentation.weaponInfo.grades)PrepareImage(image);
    for(const auto& image:presentation.weaponInfo.scroll.slider)PrepareImage(image);
    for (const auto& [id, image] : presentation.images)
        if (const auto* item = Find(id); item && IsDirectPurchaseItem(*item)) PrepareImage(image);
}
void ImagePixels(const MenuTexture& image,const menu::Rect& r,int alpha=255)
{
    const auto it=imageRefs.find(&image);if(it==imageRefs.end()||!it->second)return;
    surface->DrawSetColor(255,255,255,alpha);surface->DrawSetTexture(it->second);surface->DrawTexturedRect(r.x,r.y,r.x+r.w,r.y+r.h);
}
void Image(const MenuTexture& t,const MenuRect& r,int alpha=255){ImagePixels(t,PixelBounds(r),alpha);}
using NameColor = std::array<int,4>;
void Text(int x,int y,std::wstring_view s,const NameColor& color,bool title=false)
{
    surface->DrawSetTextFont(title?titleFont:font);
    surface->DrawSetTextColor(color[0],color[1],color[2],color[3]);
    surface->DrawSetTextPos(X(x),Y(y));surface->DrawPrintText(s.data(),int(s.size()));
}
void Text(int x,int y,std::wstring_view s,const char* color="basetext",bool title=false)
{
    Text(x,y,s,MenuColor(presentation.colors,color),title);
}
// BuyNewButton sets only the name's TextImage foreground from ItemGrade.
// Key caps, background images and the three detail badges are independent.
constexpr NameColor ItemNameColor(int grade,bool enabled,bool search)
{
    constexpr NameColor colors[]{
        {255,255,255,255}, {255,255,255,255}, {105,179,151,255},
        {105,185,228,255}, {205,81,81,255}, {237,169,25,255},
        {255,0,180,255}, {171,117,81,255}, {170,90,240,255}
    };
    if(!enabled)return search ? NameColor{200,200,200,255} : NameColor{255,255,255,51};
    return colors[grade>=0 && grade<=EpicGrade ? grade : 0];
}
void Tab(int index)
{
    const int hit=20+index;const bool selected=team==index+1||leftInput.Selected(hit);
    const bool depressed=team==index+1||leftInput.Depressed(hit);
    const auto& images=presentation.tabs[TabVisualGroup(selected,leftInput.Armed(hit),depressed)];
    const auto rect=TeamBounds()[index];const auto pieces=menu::TabSlices(rect,images[0].width);
    for(int i=0;i<3;++i)ImagePixels(images[i],pieces[i]);
    const auto& label=teamLabels[index];int width{},height{};surface->GetTextSize(tabFont,label.c_str(),width,height);
    const auto color=selected?(index?std::array<int,4>{183,202,229,255}:std::array<int,4>{229,188,188,255}):presentation.colors.at("basetext");
    surface->DrawSetTextFont(tabFont);surface->DrawSetTextColor(color[0],color[1],color[2],color[3]);
    surface->DrawSetTextPos(rect.x+(rect.w-width)/2,rect.y+(rect.h-height)/2);surface->DrawPrintText(label.c_str(),int(label.size()));
}
void ButtonBackground(const MenuRect& r,int hit,bool enabled)
{
    const int state=enabled&&hover==hit?(leftInput.Depressed(hit)?2:1):0;const auto& b=presentation.buttons[state];
    Image(b[0],{r.x,r.y,b[0].width,r.h},enabled?255:100);Image(b[1],{r.x+b[0].width,r.y,r.w-b[0].width-b[2].width,r.h},enabled?255:100);Image(b[2],{r.x+r.w-b[2].width,r.y,b[2].width,r.h},enabled?255:100);
}
void Button(const MenuRect& r,std::wstring_view label,int hit,bool enabled=true)
{
    ButtonBackground(r,hit,enabled);
    Text(r.x+7,r.y+int((r.h-fontHeight/scale)/2),label,enabled&&hover==hit?"brightcontroltext":enabled?"basetext":"labeldimtext");
}
void Slot(const MenuRect& r,std::wstring_view label,int hit,bool enabled=true,const Item* item=nullptr){
    if(presentation.keyboard.path.empty()){Button(r,std::to_wstring((hit+1)%10)+L"  "+std::wstring(label),hit,enabled);return;}
    Image(presentation.slotBackground[enabled&&hover==hit?1:0],r,enabled?255:110);
    Image(presentation.keyboard,{r.x+3,r.y+4,17,17},enabled?255:110);
    constexpr std::wstring_view keys=L"1234567890";
    Text(r.x+10,r.y+7,keys.substr(hit,1),enabled?"basetext":"labeldimtext");
    if(item && item->itemGrade>=0)
        Text(r.x+32,r.y+7,label,ItemNameColor(item->itemGrade,enabled,!query.empty()));
    else
        Text(r.x+32,r.y+7,label,enabled?"basetext":"labeldimtext");
}
void ItemImage(const Item& item,MenuRect area,int alpha=255){
    const auto it=presentation.images.find(item.id);if(it==presentation.images.end())return;
    const auto& image=it->second;const float fit=std::min(float(area.w)/image.width,float(area.h)/image.height);
    const int w=int(image.width*fit),h=int(image.height*fit);Image(image,{area.x+(area.w-w)/2,area.y+(area.h-h)/2,w,h},alpha);
}
bool CanPurchase(const Item& item){const auto offer=offers.find(item.id);return catalogReady&&offer!=offers.end()&&offer->second.result==Result::Available&&balance>=offer->second.price;}
void Layout()
{
    int w,h;surface->GetScreenSize(w,h);screenW=w;screenH=h;
    if(presentation.normalizedLayout){
        menuViewport=menu::Viewport(w,h);const auto& r=presentation.root;menuRoot=menuViewport.Root(r.x,r.y,r.w,r.h);
        left=menuRoot.x;top=menuRoot.y;scale=menuViewport.YScale();
    }else{scale=std::max(.1f,std::min(float(w)/presentation.width,float(h)/presentation.height));left=(w-int(presentation.width*scale))/2;top=(h-int(presentation.height*scale))/2;}
    if(!schemes || !extension)return;
    if(!privateFont){
        try{const auto bytes=ReadResource(MenuFontResource);DWORD count{};privateFont=RegisterResourceFont(privateFont,MenuFontResource,presentation.font.c_str(),bytes,&count);}
        catch(const std::exception& error){engine.Con_DPrintf("CSOL menu font: %s\n",error.what());return;}
        if(!privateFont)return;
    }
    if(fontRefreshPending){
        menuFonts.RebindFamily(font,presentation.font);
        menuFonts.RebindFamily(titleFont,presentation.font);
        menuFonts.RebindFamily(tabFont,presentation.font);
        fontRefreshPending=false;
    }
    if(font && titleFont && tabFont && closeFont && fontScreenW==w && fontScreenH==h)return;
    const auto body=menuFonts.GetCSOScaled(*surface,presentation.font,9,0,vgui::FONTFLAG_ANTIALIAS);
    const auto title=menuFonts.GetCSOScaled(*surface,presentation.font,12,0,vgui::FONTFLAG_ANTIALIAS);
    const auto tab=menuFonts.GetCSOScaled(*surface,presentation.font,8,0,vgui::FONTFLAG_ANTIALIAS);
    const auto close=menuFonts.GetCSOScaled(*surface,"Marlett",11,0,vgui::FONTFLAG_SYMBOL);
    font=body.handle;titleFont=title.handle;fontHeight=body.tall;
    for (auto& line : classicLines) line.measuredFont = 0;
    tabFont=tab.handle;closeFont=close.handle;fontRecipeTall=body.recipeTall;titleRecipeTall=title.recipeTall;tabRecipeTall=tab.recipeTall;
    fontScreenW=w;fontScreenH=h;
    if(presentation.normalizedLayout){
        std::array<int,2> widths{};for(int i=0;i<2;++i){int height{};const auto& text=teamLabels[i];surface->GetTextSize(tabFont,text.c_str(),widths[i],height);}
        teamPixels=menu::TeamTabs(menuViewport,menuRoot,16,40,17,widths);
        int width{},height{};const auto& text=listTitle;surface->GetTextSize(font,text.c_str(),width,height);
        searchPixels=menu::BuySearch(menuViewport,menuRoot,width,height,presentation.controlScale);
    }
    if(searchEntry){searchEntry->SetFont(font);const auto r=SearchBounds().search;searchEntry->SetBounds(r.x-(menuLayer?left:0),r.y-(menuLayer?top:0),r.w,r.h);}
}
MenuRect CloseRect(){return {presentation.width-25,5,20,20};}
int Hit(int x,int y)
{
    if (ClassicShop())
        for (int i=0; i<2; ++i)
            if (PixelBounds(ClassicRow(i)).Contains(x,y) && ClassicUpgrades()->Available(ClassicStat(i),balance))
                return ClassicFirst+i;
    if(presentation.normalizedLayout){
        for(int i=0;i<10;++i)if(PixelBounds(presentation.slots[i]).Contains(x,y))return i;
        if(PixelBounds(presentation.previous).Contains(x,y))return 10;
        if(PixelBounds(presentation.next).Contains(x,y))return 11;
        if(CloseBounds().Contains(x,y))return 12;
        const auto teams=TeamBounds();for(int i=0;i<2;++i)if(teams[i].Contains(x,y))return 20+i;
        if (!ClassicPanel())
            for(int i=0;i<8;++i)if(FavoriteBounds(i).Contains(x,y))return 30+i;
        if(SearchBounds().search.Contains(x,y))return 40;
        if(PixelBounds(presentation.rebuy).Contains(x,y))return 41;
        return -1;
    }
    const float px=(x-left)/scale,py=(y-top)/scale;
    for(int i=0;i<10;++i)if(presentation.slots[i].Contains(px,py))return i;
    if(presentation.previous.Contains(px,py))return 10;if(presentation.next.Contains(px,py))return 11;
    if(CloseRect().Contains(px,py))return 12;
    for(int i=0;i<2;++i)if(presentation.teams[i].Contains(px,py))return 20+i;
    if (!ClassicPanel())
        for(int i=0;i<8;++i)if(presentation.favorites[i].Contains(px,py))return 30+i;
    if(presentation.search.Contains(px,py))return 40;
    if(presentation.rebuy.Contains(px,py))return 41;
    return -1;
}
void Click(int hit)
{
    if(searchEntry&&hit!=40)searchEntry->SetKeyBoardInputEnabled(false);
    if(hit>=0&&hit<10)Select(hit);
    else if(hit==12)Close();
    else if(hit==20||hit==21){surface->PlaySound(MenuTabClickSound);team=hit-19;page=0;rowsCategory=-2;LoadFavorites();}
    else if(hit>=30&&hit<38&&!ClassicPanel()){if(const auto* item=Find(favorites[hit-30]))Purchase(*item);}
    else if(hit==40){if(searchEntry){searchEntry->SetKeyBoardInputEnabled(true);searchEntry->RequestFocus();}}
    else if(hit==41)StartRebuy();
    else if(hit==ClassicFirst||hit==ClassicFirst+1)BuyLevel(hit-ClassicFirst);
    else if((category>=0||!query.empty())&&(hit==10||hit==11)){const auto& rows=Rows();page=std::clamp(page+(hit==10?-1:1),0,std::max(0,(int(rows.size())-1)/9));}
}
void LeftButton(bool down,int hit,bool event)
{
    // Blank space has no Click command, but still ends an active search.
    if (down && !leftInput.Held() && hit < 0 && searchEntry)
        searchEntry->SetKeyBoardInputEnabled(false);
    const int clicked = event ? leftInput.Event(down,hit) : leftInput.Poll(down,hit);
    if (clicked >= 0) Click(clicked);
}
void EditFavorite(int hit){
    if (ClassicPanel()) return;
    if(hit>=30&&hit<38){favorites[hit-30]=0;SaveFavorites();return;}
    if(hit<0||hit>=9||(category<0&&query.empty()))return;
    const auto& rows=Rows();if(page*9+hit>=int(rows.size())||!rows[page*9+hit])return;const auto id=rows[page*9+hit]->id;
    const auto found=std::find(favorites.begin(),favorites.end(),id);
    if(found!=favorites.end()){*found=0;status=L"已取消收藏";}
    else if(auto empty=std::find(favorites.begin(),favorites.end(),0);empty!=favorites.end()){*empty=id;status=L"已加入收藏";}
    else{status=L"收藏已满，右键点击收藏武器可移除";return;}
    SaveFavorites();
}
void DetailText(const menu::Rect& rect,const std::wstring& value,int alignment=3,bool dim=false,vgui::HFont selectedFont=0)
{
    const auto handle=selectedFont?selectedFont:font;int width{},height{};surface->GetTextSize(handle,value.c_str(),width,height);
    surface->DrawSetTextFont(handle);const int color=dim?168:255;surface->DrawSetTextColor(color,color,color,255);
    const int x=alignment==5?rect.x+rect.w-width:alignment==4?rect.x+(rect.w-width)/2:rect.x;
    surface->DrawSetTextPos(x,rect.y+(rect.h-height)/2);surface->DrawPrintText(value.c_str(),int(value.size()));
}
Color ScrollColor(std::string_view name)
{
    const auto& c=MenuColor(presentation.weaponInfo.scroll.colors,name);
    return {c[0],c[1],c[2],c[3]};
}
class WeaponInfoSlider final:public vgui::ScrollBarSlider {
public:
    explicit WeaponInfoSlider(vgui::Panel* parent):vgui::ScrollBarSlider(parent,"WeaponInfoSlider",true){}
protected:
    void ApplySchemeSettings(vgui::IScheme* scheme) override
    {
        vgui::Panel::ApplySchemeSettings(scheme);
        SetFgColor(ScrollColor("sliderFg"));SetBgColor(ScrollColor("sliderBg"));SetBorder(nullptr);
    }
    void Paint() override
    {
        int minimum{},maximum{};GetRange(minimum,maximum);
        if(maximum-minimum<=GetRangeWindow())return;
        int first{},last{};GetNobPos(first,last);
        const int height=last-first;
        if(height<=0)return;
        const int cap=height<24?height/2:12;
        const auto& images=presentation.weaponInfo.scroll.slider;
        ImagePixels(images[0],{0,first,GetWide()-1,cap});
        if(height>24)ImagePixels(images[1],{0,first+12,GetWide()-1,height-24});
        ImagePixels(images[2],{0,last-12,GetWide()-1,cap});
    }
    void PaintBackground() override {}
};
class WeaponInfoArrow final:public vgui::Button {
public:
    WeaponInfoArrow(const char* glyph,int insetY):vgui::Button(nullptr,"WeaponInfoArrow",glyph)
    {
        SetButtonActivationType(ACTIVATE_ONPRESSED);SetContentAlignment(vgui::Label::a_center);
        SetTextInset(1,insetY);SetKeyBoardInputEnabled(false);
    }
    void SetArrowFont(vgui::HFont value) {font_=value;if(font_)SetFont(font_);}
    void OnMouseFocusTicked() override {CallParentFunction(new KeyValues("MouseFocusTicked"));}
    void OnMousePressed(vgui::MouseCode code) override
    {
        if(!IsEnabled()||!IsMouseClickEnabled(code)||!IsUseCaptureMouseEnabled())return;
        SetSelected(true);Repaint();input->SetMouseCapture(GetVPanel());
    }
    void OnMouseReleased(vgui::MouseCode code) override
    {
        if(!IsEnabled()||!IsMouseClickEnabled(code)||!IsUseCaptureMouseEnabled())return;
        SetSelected(false);Repaint();input->SetMouseCapture(0);
    }
protected:
    void ApplySchemeSettings(vgui::IScheme* scheme) override
    {
        vgui::Button::ApplySchemeSettings(scheme);
        SetDefaultBorder(nullptr);SetDepressedBorder(nullptr);SetBorder(nullptr);
        SetDefaultColor(ScrollColor("arrowFg"),ScrollColor("arrowBg"));
        SetArmedColor(ScrollColor("arrowArmedFg"),ScrollColor("arrowArmedBg"));
        SetDepressedColor(ScrollColor("arrowDepressedFg"),ScrollColor("arrowDepressedBg"));
        if(font_)SetFont(font_);
    }
private:
    vgui::HFont font_{};
};
class WeaponInfoBar final:public vgui::ScrollBar {
public:
    explicit WeaponInfoBar(vgui::Panel* parent):vgui::ScrollBar(parent,"WeaponInfoScrollBar",true)
    {
        auto* old=GetSlider();SetSlider(new WeaponInfoSlider(this));delete old;
        for(int index=0;index<2;++index){
            auto* button=GetButton(index);
            arrows_[index]=new WeaponInfoArrow(index?"u":"t",index?-1:1);
            SetButton(arrows_[index],index);delete button;
        }
        SetKeyBoardInputEnabled(false);
    }
    void SetArrowFont(vgui::HFont value)
    {
        for(auto* arrow:arrows_)arrow->SetArrowFont(value);
    }
    void CancelPointerInput()
    {
        GetSlider()->OnMouseReleased(vgui::MOUSE_LEFT);
        for(auto* arrow:arrows_){
            arrow->SetSelected(false);
            arrow->SetArmed(false);
        }
    }
protected:
    void ApplySchemeSettings(vgui::IScheme* scheme) override
    {
        // The original ScrollablePanel owns a literal 12px bar. The host
        // ScrollBar scheme's forced 18px width belongs to a different skin.
        vgui::Panel::ApplySchemeSettings(scheme);SetBgColor(ScrollColor("barBg"));SetBorder(nullptr);
    }
    void PerformLayout() override
    {
        const int width=GetWide(),height=GetTall();
        GetSlider()->SetBounds(2,width,width,height-2*width+1);
        arrows_[0]->SetBounds(0,0,width,width);
        arrows_[1]->SetBounds(0,height-width,width,width);
        GetSlider()->InvalidateLayout();vgui::Panel::PerformLayout();
    }
private:
    std::array<WeaponInfoArrow*,2> arrows_{};
};
class WeaponInfoText final:public vgui::RichText {
public:
    explicit WeaponInfoText(vgui::Panel* parent):vgui::RichText(parent,"DescText")
    {
        SetVerticalScrollbar(false);SetMouseInputEnabled(false);SetKeyBoardInputEnabled(false);
    }
    void Prepare(const std::wstring& text,vgui::HFont value,int width,int insetX,int insetY)
    {
        font_=value;insetX_=insetX;insetY_=insetY;
        ApplyAppearance();SetSize(width,GetTall());SetText(text.c_str());
        // Host RichText defers line breaks to OnThink; the original explicitly
        // lays them out before SizeToContents. Resolve them at content changes.
        vgui::RichText::OnThink();SetToFullHeight();vgui::RichText::OnThink();
    }
protected:
    void ApplySchemeSettings(vgui::IScheme* scheme) override
    {
        vgui::RichText::ApplySchemeSettings(scheme);ApplyAppearance();
    }
private:
    void ApplyAppearance()
    {
        if(font_)SetFont(font_);
        SetDrawOffsets(insetX_,insetY_);SetFgColor(ScrollColor("richTextFg"));
        SetBgColor(ScrollColor("richTextBg"));SetBorder(nullptr);
    }
    vgui::HFont font_{};
    int insetX_{},insetY_{};
};
class WeaponDescription final:public vgui::Panel {
public:
    explicit WeaponDescription(vgui::Panel* parent):vgui::Panel(parent,"WeaponDescription")
    {
        SetPaintEnabled(false);SetPaintBackgroundEnabled(false);SetPaintBorderEnabled(false);
        SetKeyBoardInputEnabled(false);
        canvas_=new vgui::Panel(this,"ScrollableCanvas");
        canvas_->SetPaintEnabled(false);canvas_->SetPaintBackgroundEnabled(false);canvas_->SetPaintBorderEnabled(false);
        canvas_->SetMouseInputEnabled(false);canvas_->SetKeyBoardInputEnabled(false);
        text_=new WeaponInfoText(canvas_);bar_=new WeaponInfoBar(this);bar_->AddActionSignalTarget(this);
        SetVisible(false);
    }
    void Prepare(const menu::Rect& bounds,const std::wstring& text)
    {
        SetBounds(bounds.x,bounds.y,bounds.w,bounds.h);
        int baseWidth{},baseHeight{};surface->GetProportionalBase(baseWidth,baseHeight);
        if(baseWidth<=0)return;
        const float ratio=float(screenW)/float(baseWidth);
        text_->MakeReadyForUse();
        text_->Prepare(text,font,bounds.w-10,int(3.0f*ratio),int(ratio));
        const int contentHeight=text_->GetTall();
        canvas_->SetBounds(0,0,bounds.w-10,contentHeight);
        text_->SetPos(0,0);
        bar_->MakeReadyForUse();bar_->SetArrowFont(closeFont);
        bar_->SetBounds(bounds.w-12,-1,12,bounds.h+1);
        step_=int(float(bounds.h)*0.1f);bar_->SetButtonPressedScrollValue(step_);
        bar_->SetRange(0,contentHeight);bar_->SetRangeWindow(std::min(bounds.h,contentHeight));
        bar_->SetValue(0);bar_->SetVisible(contentHeight>bounds.h);bar_->InvalidateLayout(true);
        SetVisible(true);
    }
    void OnMessage(const KeyValues* message,vgui::VPANEL from) override
    {
        if(!std::strcmp(message->GetName(),"ScrollBarSliderMoved")){canvas_->SetPos(0,-bar_->GetValue());return;}
        vgui::Panel::OnMessage(message,from);
    }
    void CancelPointerInput() {bar_->CancelPointerInput();}
protected:
    void OnMouseWheeled(int delta) override {bar_->SetValue(bar_->GetValue()-delta*step_);}
private:
    vgui::Panel* canvas_{};
    WeaponInfoText* text_{};
    WeaponInfoBar* bar_{};
    int step_{};
};
void SuspendInput()
{
    if(inputSuspended)return;
    inputSuspended=true;
    hover=-1;
    leftInput.Reset();
    rightInput.Reset();
    if(menuLayer)menuLayer->SetMouseInputEnabled(false);
    if(searchEntry){
        searchEntry->SetMouseInputEnabled(false);
        searchEntry->SetKeyBoardInputEnabled(false);
    }
    if(descriptionPanel)descriptionPanel->CancelPointerInput();
    input->SetMouseCapture(0);
    input->SetCursorOveride(0);
}
void PaintWeaponInfo();
void PrepareDetailControls()
{
    if(!presentation.normalizedLayout||!g_pVGuiInput2||!g_pVGuiSurface2||!g_pVGui||!g_pVGuiPanel)return;
    if(!menuLayer){
        menuLayer=std::make_unique<MenuLayerPanel>(surface->GetEmbeddedPanel(),"CSOLBuyControls");
        menuLayer->SetZPos(300);
        // The host dispatches text to the focused popup. An embedded child
        // alone can have local navigation focus yet never receive KeyTyped.
        menuLayer->MakePopup(false);
        detailPanel=new MenuPaintPanel(menuLayer.get(),"WeaponInfo",PaintWeaponInfo);
        detailPanel->SetMouseInputEnabled(true);
        descriptionPanel=new WeaponDescription(detailPanel);
    }
    if(searchEntry)searchEntry->SetParent(menuLayer.get());
    detailLayoutItem=-1;menuLayerScreenW=menuLayerScreenH=0;
}
void UpdateDetail()
{
    const auto& rows=Rows();
    if((category>=0||!query.empty())&&hover>=0&&hover<9&&page*9+hover<int(rows.size()))detailItem=rows[page*9+hover]?rows[page*9+hover]->id:0;
    else if(hover>=30&&hover<38 && !ClassicPanel() && Find(favorites[hover-30]))detailItem=favorites[hover-30];
    if(!menuLayer)return;
    menuLayer->SetVisible(visible);
    const auto root=menuRoot;
    if(menuLayerScreenW!=screenW||menuLayerScreenH!=screenH){
        menuLayer->SetBounds(root.x,root.y,root.w,root.h);
        menuLayerScreenW=screenW;menuLayerScreenH=screenH;
    }
    const auto found=presentation.weaponInfo.items.find(detailItem);
    const auto cached=infoItems.find(detailItem);
    const bool show=found!=presentation.weaponInfo.items.end()&&cached!=infoItems.end();
    detailPanel->SetVisible(show);
    if(!show)return;
    if(detailLayoutItem==detailItem&&detailLayoutW==screenW&&detailLayoutH==screenH&&detailLayoutFont==font)return;
    const auto& r=presentation.info;
    const auto bounds=menuViewport.Child({0,0,root.w,root.h},r.x,r.y,r.w,r.h);
    detailPanel->SetBounds(bounds.x,bounds.y,bounds.w,bounds.h);
    const auto& detail=found->second;
    if(detail.table&&!*detail.table){
        const bool grade=presentation.weaponInfo.grades.contains(detail.grade[0]);
        descriptionPanel->Prepare(menuViewport.Child({0,0,bounds.w,bounds.h},8.125f,grade?110.0f:74.375f,142.5f,grade?110.0f:145.625f),cached->second.description);
    }else descriptionPanel->SetVisible(false);
    detailLayoutItem=detailItem;detailLayoutW=screenW;detailLayoutH=screenH;detailLayoutFont=font;
}
void PaintWeaponInfo()
{
    const auto found=presentation.weaponInfo.items.find(detailItem);const auto cached=infoItems.find(detailItem);
    if(found==presentation.weaponInfo.items.end()||cached==infoItems.end())return;
    const auto& detail=found->second;const auto& cache=cached->second;const auto& info=presentation.weaponInfo;
    const menu::Rect root{0,0,detailPanel->GetWide(),detailPanel->GetTall()};
    const auto rect=[&](float x,float y,float w,float h){return menuViewport.Child(root,x,y,w,h);};
    // Current client 181307150 constructs these controls in code. The ver7
    // ItemInfo resource belongs to a separate menu and is not this consumer.
    const auto image=rect(5,0,147,51);ImagePixels(info.background,image);
    if(const auto found= presentation.images.find(detailItem);found!=presentation.images.end())ImagePixels(found->second,image);
    DetailText(rect(51.25f,56.25f,43.75f,10),priceLabel,5);
    if(const auto price=priceText.find(detailItem);price!=priceText.end())DetailText(rect(103.125f,56.25f,43.75f,10),price->second,5);
    const bool hasGrade=info.grades.contains(detail.grade[0]);
    if(hasGrade){
        for(int i=0;i<3;++i){
            if(const auto grade=info.grades.find(detail.grade[i]);grade!=info.grades.end())ImagePixels(grade->second,rect((27+74*i)*0.625f,74.375f,29.375f,16.25f));
            DetailText(rect((17+74*i)*0.625f,91.875f,43.125f,7.5f),gradeLabels[i],4,true,tabFont);
        }
        ImagePixels(info.divider,rect(54.375f,74.375f,1.25f,24.375f));
        ImagePixels(info.divider,rect(100.625f,74.375f,1.25f,24.375f));
    }
    if(detail.table && *detail.table){
        for(int i=0;i<10;++i){
            DetailText(rect(10,(176+15*i)*0.625f,65.625f,8.125f),attributeLabels[i],5,true);
            DetailText(rect(82.5f,(176+15*i)*0.625f,65.625f,8.125f),cache.values[i]);
        }
    }
}
void PaintFavorites()
{
    const int savedLeft=left,savedTop=top;
    if(presentation.normalizedLayout){const auto& r=presentation.favoritePanel;const auto origin=menuViewport.Child(menuRoot,r.x,r.y,r.w,r.h);left=origin.x;top=origin.y;}
    if(!presentation.normalizedLayout)Text(414,32,L"收藏武器");
    for(int i=0;i<8;++i){const auto& r=presentation.favorites[i];const auto* item=Find(favorites[i]);
        Image(presentation.favoriteBackground,r);if(hover==30+i)Image(presentation.slotBackground[1],r,130);
        Image(presentation.keyboard,{r.x+3,r.y+7,17,17});Text(r.x+9,r.y+11,std::wstring(1,wchar_t(std::towupper(favoriteKeys[i]))));
        if(item)ItemImage(*item,{r.x+24,r.y+2,r.w-27,r.h-4},CanPurchase(*item)?255:110);
    }
    left=savedLeft;top=savedTop;
    Text(375,202,presentation.normalizedLayout?std::wstring_view(favoriteDescription):L"右键点击武器可收藏，右键点击收藏可移除。","labeldimtext");
}
// The original upgrade control has a level pane and a separate price and
// action pane. Its background is the same prepared image as the item info.
void PaintClassicShop()
{
    if (!ClassicShop()) return;
    const auto levels = *ClassicUpgrades();
    const auto center = [](MenuRect area, const ClassicLabel& label, NameColor color) {
        const auto rect = PixelBounds(area);
        surface->DrawSetTextColor(color[0],color[1],color[2],color[3]);
        surface->DrawSetTextPos(rect.x+(rect.w-label.width)/2,rect.y+(rect.h-label.height)/2);
        surface->DrawPrintText(label.text.data(),int(label.text.size()));
    };
    const auto dim = MenuColor(presentation.colors,"labeldimtext");
    const auto& background = presentation.weaponInfo.background;
    Text(375,35,L"升级",NameColor{163,163,163,255});
    for (int i=0; i<2; ++i)
    {
        const auto r = ClassicRow(i);
        auto& line = classicLines[i];
        const int hit = ClassicFirst+i;
        const bool enabled = levels.Available(ClassicStat(i),balance);
        if (line.measuredFont != font || line.enabled != enabled)
        {
            const bool capped = levels.Get(ClassicStat(i)) >= classic::Limit;
            line.title.Measure(line.level);
            line.preview.Measure(line.value);
            line.price.Measure(capped ? L"已满级" : enabled ? L"$3000" : L"$3000  金钱不足");
            line.action.Measure(i ? L"升级(D)" : L"升级(S)");
            line.measuredFont = font;
            line.enabled = enabled;
        }
        const bool armed = enabled && hover == hit;
        const auto color = MenuColor(presentation.colors,armed ? "brightcontroltext" : "basetext");
        Image(background,{r.x,r.y,117,40});
        Image(background,{r.x+120,r.y,96,40});
        center({r.x,r.y,117,20},line.title,color);
        center({r.x,r.y+18,117,20},line.preview,{253,238,154,255});
        center({r.x+120,r.y,96,20},line.price,enabled ? color : dim);
        const MenuRect button{r.x+128,r.y+18,80,20};
        ButtonBackground(button,hit,enabled);
        center(button,line.action,enabled ? color : dim);
    }
}
void Paint()
{
    if(!visible||!loaded||!surface)return;Layout();if(!font||!titleFont)return;const auto root=surface->GetEmbeddedPanel();if(!root)return;surface->PushMakeCurrent(root,false);
    int screenWidth,screenHeight;surface->GetScreenSize(screenWidth,screenHeight);surface->DrawSetColor(0,0,0,100);surface->DrawFilledRect(0,0,screenWidth,screenHeight);
    const auto& f=presentation.frame;const int xs[]{0,f[0].width,presentation.width-f[2].width,presentation.width},ys[]{0,f[0].height,presentation.height-f[6].height,presentation.height};
    for(int i=0;i<9;++i){int x=i%3,y=i/3;Image(f[i],{xs[x],ys[y],xs[x+1]-xs[x],ys[y+1]-ys[y]});}
    const auto& title=menuTitle;int titleWidth{},titleHeight{};surface->GetTextSize(titleFont,title.c_str(),titleWidth,titleHeight);
    if(presentation.normalizedLayout){
        const auto& color=presentation.colors.at("basetext");surface->DrawSetTextFont(titleFont);surface->DrawSetTextColor(color[0],color[1],color[2],color[3]);
        surface->DrawSetTextPos(left+(menuRoot.w-titleWidth)/2,top+12);surface->DrawPrintText(title.c_str(),int(title.size()));
        const auto& heading=listTitle;const auto place=SearchBounds();surface->DrawSetTextFont(font);surface->DrawSetTextPos(place.title.x,place.title.y);surface->DrawPrintText(heading.c_str(),int(heading.size()));
        for(int i=0;i<2;++i)Tab(i);
        const auto close=CloseBounds();const auto& closeColor=presentation.colors.at("borderbright");
        surface->DrawSetTextFont(closeFont);surface->DrawSetTextColor(closeColor[0],closeColor[1],closeColor[2],closeColor[3]);
        surface->DrawSetTextPos(close.x+int(std::ceil(2.0f*screenH/480.0f)),close.y+int(std::ceil(float(screenH)/480.0f)));surface->DrawPrintText(L"r",1);
    }else{
        const int closeState=hover==12?(leftInput.Depressed(12)?2:1):0;Image(presentation.close[closeState],CloseRect());
        Text((presentation.width-int(titleWidth/scale))/2,3,title,"basetext",true);Text(14,24,L"玩家武器列表");
        for(int i=0;i<2;++i)Button(presentation.teams[i],i?L"查看CT阵营武器":L"查看T阵营武器",20+i);
    }
    const auto& rows=Rows();
    for(int i=0;i<10;++i){
        if(category<0&&query.empty())Slot(presentation.slots[i],categories[i],i,i==9||catalogReady);
        else if(i==9)Slot(presentation.slots[i],L"返回武器分类",i);
        else if(page*9+i<int(rows.size())&&rows[page*9+i]){const auto* item=rows[page*9+i];Slot(presentation.slots[i],itemNames.at(item->id),i,CanPurchase(*item),item);}
    }
    if(category>=0||!query.empty()){if(page>0)Button(presentation.previous,L"上一页",10);if((page+1)*9<int(rows.size()))Button(presentation.next,L"下一页",11);if(rows.empty())Text(presentation.info.x,presentation.info.y,L"暂无可用武器","labeldimtext");}
    const Item* selected=nullptr;if((category>=0||!query.empty())&&hover>=0&&hover<9&&page*9+hover<int(rows.size()))selected=rows[page*9+hover];
    else if((category>=0||!query.empty())&&!rows.empty()&&page*9<int(rows.size()))selected=rows[page*9];
    if(hover>=30&&hover<38&&!ClassicPanel())selected=Find(favorites[hover-30]);
    if(!presentation.normalizedLayout&&selected){
        const auto& r=presentation.info;ItemImage(*selected,{r.x,r.y,r.w,r.h-35});
        Text(presentation.info.x,presentation.info.y+presentation.info.h-25,Wide(selected->name),"brightcontroltext");
        auto offer=offers.find(selected->id);if(offer!=offers.end())Text(presentation.info.x,presentation.info.y+presentation.info.h-7,L"价格：$"+std::to_wstring(offer->second.price));
    }
    if (ClassicPanel()) PaintClassicShop();
    else PaintFavorites();
    const auto& account=presentation.account;surface->DrawSetColor(0,0,0,130);surface->DrawFilledRect(X(account.x),Y(account.y),X(account.x+account.w),Y(account.y+account.h));
    Text(account.x+2,account.y+4,L"当前金钱");int moneyWidth,moneyHeight;surface->GetTextSize(font,balanceText.c_str(),moneyWidth,moneyHeight);Text(account.x+account.w-4-int(moneyWidth/scale),account.y+4,balanceText,"brightcontroltext");
    Button(presentation.rebuy,L"重新购买（R）",41,true);
    Text(16,presentation.height-28,status,"labeldimtext");surface->DrawFlushText();surface->PopMakeCurrent(root);
    if(menuLayer)menuLayer->PaintOverlay();
    else if(searchEntry)vgui::ipanel()->PaintTraverse(searchEntry->GetVPanel(),true);
    ++draws;
}
class Overlay final:public IVGUI2Extension_BaseUICallbacks {
public:
    int GetAltitude()const override{return 31;}
    void Initialize(CreateInterfaceFn*,int)override{}void Start(cl_enginefuncs_s*,int)override{}void Shutdown()override{Close(false);}
    void Key_Event(int& down,int& key,const char*& binding,VGUI2Extension_CallbackContext* context)override{
        if(!visible||context->IsPost)return;
        if(!inputSuspended&&!Focused())SuspendInput();
        if(!inputSuspended){
            // Reserve input from the press through native focus delivery.
            // Only a focused TextEntry can safely receive the underlying binding.
            if (key != 27 && key != 241 && key != 242 && searchEntry &&
                (leftInput.Captured() == 40 || searchEntry->IsKeyBoardInputEnabled()))
            {
                if (searchEntry->IsKeyBoardInputEnabled() && searchEntry->HasFocus()) return;
            }
            else if(binding&&(!std::strcmp(binding,"toggleconsole")||!std::strcmp(binding,"snapshot")||!std::strcmp(binding,"screenshot"))){if(down){if(!std::strcmp(binding,"toggleconsole"))Close(false);std::string command=std::string(binding)+"\n";engine.pfnClientCmd(command.data());}}
            else if (key == 241 || key == 242)
            {
                int x,y;
                input->GetCursorPos(x,y);
                hover = Hit(x,y);
                if (key == 241) LeftButton(down != 0,hover,true);
                else if (const int clicked = rightInput.Event(down != 0,hover); clicked >= 0)
                    EditFavorite(clicked);
            }
            else if (down)
            {
                if (key == 27 || (binding && !std::strcmp(binding,"buy"))) Close();
                else if (key >= '0' && key <= '9') Select(key == '0' ? 9 : key - '1');
                else if (key == 149 || key == 150) Click(key == 149 ? 11 : 10);
                else if (key == 'j') Click(team == 1 ? 21 : 20);
                else if (key == 'r') Click(41);
                else if (key == 8) Select(9);
                else if (ClassicPanel())
                {
                    if (key == 's' || key == 'S') BuyLevel(0);
                    else if (key == 'd' || key == 'D') BuyLevel(1);
                }
                else if (key > 0 && key < 128)
                {
                    if (const auto* slot = std::strchr(favoriteKeys,key))
                        Click(30 + int(slot-favoriteKeys));
                }
            }
        }
        if(context->pPluginReturnValue)*static_cast<int*>(context->pPluginReturnValue)=1;context->Result=VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS;
    }
    void CallEngineSurfaceAppProc(void*& event,void*&,VGUI2Extension_CallbackContext* context)override
    {
        if(!visible||context->IsPost||!event)return;
        const auto& sdl=*static_cast<const SDL_Event*>(event);
        if(sdl.type==SDL_WINDOWEVENT&&sdl.window.event==SDL_WINDOWEVENT_FOCUS_LOST)SuspendInput();
    }
    void CallEngineSurfaceWndProc(void*&,unsigned int& message,unsigned int& wparam,long&,VGUI2Extension_CallbackContext* context)override
    {
        if(visible&&!context->IsPost&&(message==WM_KILLFOCUS||(message==WM_ACTIVATEAPP&&!wparam)))SuspendInput();
    }
    void Paint(int&,int&,int&,int&,VGUI2Extension_CallbackContext* context)override{if(context->IsPost)QueueOverlayPaint(OverlayLayer::BuyMenu,csol::client::Paint);}
    void HideGameUI(VGUI2Extension_CallbackContext*)override{}void HideConsole(VGUI2Extension_CallbackContext*)override{}
    void ActivateGameUI(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)Close(false);}
    void ShowConsole(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)Close(false);}
} overlay;

void ReleaseBuyVgui()
{
    ResetBuyMenu();
    // The root owns its children. A legacy search entry can instead be
    // parented directly to the engine's embedded panel.
    menuLayer.reset();
    detailPanel=nullptr;descriptionPanel=nullptr;
    if(searchEntry)searchEntry->MarkForDeletion();
    searchEntry=nullptr;
    input=nullptr;surface=nullptr;clientUI=nullptr;schemes=nullptr;
}
class BuyClientLifetime final : public IVGUI2Extension_ClientVGUICallbacks {
public:
    int GetAltitude()const override{return 31;}
    void Initialize(CreateInterfaceFn*,int)override{}
    void Start()override{}
    void SetParent(vgui::VPANEL)override{}
    void UseVGUI1(VGUI2Extension_CallbackContext*)override{}
    void HideScoreBoard(VGUI2Extension_CallbackContext*)override{}
    void HideAllVGUIMenu(VGUI2Extension_CallbackContext*)override{}
    void ActivateClientUI(VGUI2Extension_CallbackContext*)override{}
    void HideClientUI(VGUI2Extension_CallbackContext*)override{}
    void Shutdown()override{ReleaseBuyVgui();}
} buyClientLifetime;
bool callbacksRegistered{};
}
void InitializeBuyMenu()
{
    warehouse::Profiles().Select(warehouse::LocalPlayer(engine.pfnGetCvarString?engine.pfnGetCvarString("name"):nullptr));
    favoriteCvars[0]=engine.pfnRegisterVariable("csol_buy_favorites_t","0,0,0,0,0,0,0,0",FCVAR_ARCHIVE);
    favoriteCvars[1]=engine.pfnRegisterVariable("csol_buy_favorites_ct","0,0,0,0,0,0,0,0",FCVAR_ARCHIVE);
    engine.pfnHookUserMsg(csol::buy::Message,Receive);
    InstallChainedCommand("buy",Open,oldBuy,true);
    InstallChainedCommand("cancelselect",Cancel,oldCancel);
    InstallChainedCommand("rebuy",Rebuy,oldRebuy,true);
    engine.pfnAddCommand("csol_buymenu",Open);
    const auto previousVGUI=api->HookUserMsg("VGUIMenu",VGUI);
    if(previousVGUI!=VGUI)oldVGUI=previousVGUI;
    const auto previousShowMenu=api->HookUserMsg("ShowMenu",ShowMenu);
    if(previousShowMenu!=ShowMenu)oldShowMenu=previousShowMenu;
    const auto factory=api->GetEngineFactory();surface=factory?static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)):nullptr;
    const auto clientFactory=api->GetClientFactory();clientUI=clientFactory?static_cast<IClientVGUI*>(clientFactory(CLIENTVGUI_INTERFACE_VERSION,nullptr)):nullptr;
    auto module=GetModuleHandleA("vgui2.dll");const auto inputFactory=module?Sys_GetFactory(reinterpret_cast<HINTERFACEMODULE>(module)):nullptr;input=inputFactory?static_cast<vgui::IInput*>(inputFactory(VGUI_INPUT_INTERFACE_VERSION,nullptr)):nullptr;
    schemes=inputFactory?static_cast<vgui::ISchemeManager*>(inputFactory(VGUI_SCHEME_INTERFACE_VERSION,nullptr)):nullptr;
    const auto plugin=api->GetPluginModuleHandleByBaseFileName("VGUI2Extension");const auto pluginFactory=plugin?Sys_GetFactory(plugin):nullptr;extension=pluginFactory?static_cast<IVGUI2Extension*>(pluginFactory(VGUI2_EXTENSION_INTERFACE_VERSION,nullptr)):nullptr;
    if(!callbacksRegistered&&extension&&surface&&input){
        extension->RegisterBaseUICallbacks(&overlay);
        extension->RegisterClientVGUICallbacks(&buyClientLifetime);
        callbacksRegistered=true;
    }
}
void ResetBuyMenu()
{
    Close(false);quickShop=false;prepared=false;capability=false;equipmentCatalog=false;arsenalCatalog=false;negotiatedMenuResource=LegacyPresentationResource;loaded=false;offers.clear();visibleRows.clear();rowsCategory=-2;restoreMouse=false;swallowMouse=false;request=0;submittedPurchases={};presentation={};query.clear();priceText.clear();
    if(surface)for(const auto& [path,texture]:textures)if(texture)surface->DeleteTextureByID(texture);textures.clear();imageRefs.clear();fontScreenW=fontScreenH=0;
}
void InvalidateBuyResources()
{
    Close(false);prepared=false;loaded=false;visibleRows.clear();rowsCategory=-2;presentation={};
    menuFonts.InvalidateFailures();fontRefreshPending=true;fontScreenW=fontScreenH=0;
    if(surface)for(const auto& [path,texture]:textures)if(texture)surface->DeleteTextureByID(texture);
    textures.clear();imageRefs.clear();
}
void PrepareBuyResourceFonts(ResourceFontPreparation& output)
{
    if(!surface||!font||!ResourceFontIsTracked(&privateFont))return;
    const auto bytes=ReadResource(MenuResource(equipmentCatalog));
    const auto next=ParsePresentation({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
    output.sources.push_back({&privateFont,MenuFontResource,next.font});
    output.recipes.push_back({font,next.font,fontRecipeTall,0,0,0,vgui::FONTFLAG_ANTIALIAS,0,0xffff});
    if(titleFont && titleFont!=font)output.recipes.push_back({titleFont,next.font,titleRecipeTall,0,0,0,vgui::FONTFLAG_ANTIALIAS,0,0xffff});
    if(tabFont && tabFont!=font && tabFont!=titleFont)output.recipes.push_back({tabFont,next.font,tabRecipeTall,0,0,0,vgui::FONTFLAG_ANTIALIAS,0,0xffff});
}
void ShutdownBuyMenu()
{
    warehouse::Profiles().Shutdown();
    ReleaseBuyVgui();
    if(extension&&callbacksRegistered){
        extension->UnregisterClientVGUICallbacks(&buyClientLifetime);
        extension->UnregisterBaseUICallbacks(&overlay);
    }
    callbacksRegistered=false;extension=nullptr;
    if(privateFont)RemoveFontMemResourceEx(privateFont);
    privateFont=nullptr;menuFonts.Invalidate();font=titleFont=tabFont=closeFont=0;fontScreenW=fontScreenH=0;
}
void BuyMenuFrame()
{
    // Never swap a player's row mapping while the menu owns input.
    if (!visible) {
        warehouse::Profiles().Poll();
        // Sign-on selects the layout. Prime the resource generation once,
        // without creating a popup or acquiring input before admission.
        if (!prepared && capability && surface && extension && ResourceReadsAllowed()) {
            prepared=true;
            if (Load()) Layout();
        }
        if (awaitingShop && (view.health<=0 || view.spectator ||
            engine.GetClientTime()-requestedAt>5)) awaitingShop=false;
        return;
    }
    if(view.health<=0||view.spectator){Close();return;}
    const bool requestExpired=ExpireRequest();
    // The shop is still drawn while unfocused. Synchronize the labels
    // with the same wallet and levels used by Paint, without taking input.
    UpdateClassicShop();
    if(!Focused()){SuspendInput();return;}
    if(inputSuspended){ResumeInput();return;}
    if(requestExpired)return;
    Layout();
    if(downstream.IN_DeactivateMouse)downstream.IN_DeactivateMouse();surface->UnlockCursor();surface->SetCursor(2);
    int x,y;input->GetCursorPos(x,y);hover=Hit(x,y);
    LeftButton(input->IsMouseDown(vgui::MOUSE_LEFT),hover,false);
    if(!visible)return;
    UpdateDetail();
    const int rightClick=rightInput.Poll(input->IsMouseDown(vgui::MOUSE_RIGHT),hover);if(rightClick>=0)EditFavorite(rightClick);
    if(searchEntry){wchar_t value[49]{};searchEntry->GetText(value,sizeof(value));if(query!=value){query=value;rowsCategory=-2;page=0;}}
}
void BuyMenuCreateMove(usercmd_t* cmd,int active)
{
    if(!cmd)return;
    if(!visible){if(active)RestoreMouse();if(swallowMouse){cmd->buttons&=~(IN_ATTACK|IN_ATTACK2);if(!input||(!input->IsMouseDown(vgui::MOUSE_LEFT)&&!input->IsMouseDown(vgui::MOUSE_RIGHT)))swallowMouse=false;}return;}
    cmd->buttons=0;cmd->forwardmove=cmd->sidemove=cmd->upmove=0;
    if(inputSuspended)return;
    std::copy_n(angles,3,cmd->viewangles);engine.SetViewAngles(angles);
}
bool BuyMenuVisible(){return visible;}
void BuyMenuLeaveZone(){if (visible || awaitingShop) Close();}
bool PrepareBuyMenuItem(int id)
{
    if (!ResourceReadsAllowed() || !surface || !extension || !Load()) return false;
    const auto found = presentation.images.find(id);
    if (found == presentation.images.end() || !presentation.weaponInfo.items.contains(id)) return false;
    const auto image = imageRefs.find(&found->second);
    return image != imageRefs.end() && image->second != 0;
}
void CloseBuyMenuForOverlay(){Close(false);restoreMouse=false;}
void BuyMenuDiagnostics(std::ostream& out){out<<",\"buyMenu\":{\"capability\":"<<capability<<",\"visible\":"<<visible<<",\"inputSuspended\":"<<inputSuspended<<",\"loaded\":"<<loaded<<",\"team\":"<<team<<",\"category\":"<<category<<",\"search\":"<<bool(searchEntry)<<",\"offers\":"<<offers.size()<<",\"classicOffer\":"<<ClassicShop()<<",\"cash\":"<<balance<<",\"upgradeRequests\":"<<upgradeRequests<<",\"purchases\":"<<purchases<<",\"rejected\":"<<rejected<<",\"draws\":"<<draws<<",\"mouseRestores\":"<<restores<<'}';}
}
