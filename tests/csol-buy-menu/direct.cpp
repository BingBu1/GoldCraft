// SPDX-License-Identifier: GPL-3.0-or-later
// Complete production translation unit, pinned SDK and real upstream controls.
// Engine/VGUI boundaries are controlled; this is not a visual or gameplay test.
#include <windows.h>
static HWND BuyFixtureForeground(){return reinterpret_cast<HWND>(1);}
static bool buyFixtureFocused=true;
static DWORD BuyFixtureWindowProcess(HWND,DWORD* process){*process=buyFixtureFocused?GetCurrentProcessId():0;return 1;}
#define GetForegroundWindow BuyFixtureForeground
#define GetWindowThreadProcessId BuyFixtureWindowProcess
#include "tests/csol-hud-style/allocation_probe.hpp"
#include "native/csol/client/buy_menu.cpp"
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
#include "tests/csol-hud-style/surface_stub.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <source_location>
#include <tuple>
#include <type_traits>
#include "native_panel.hpp"
#include <vgui_controls/EditablePanel.h>
#include "native/csol/client/warehouse_editor.hpp"
#include "native/csol/client/rooms/warehouse_layout.hpp"

vgui::IInput2* g_pVGuiInput2{};
vgui::ISurface2* g_pVGuiSurface2{};
vgui::ISchemeManager2* g_pVGuiSchemeManager2{};
CreateInterfaceFn Sys_GetFactory(HINTERFACEMODULE){return nullptr;}

namespace fixture {
using namespace csol;
using namespace csol::buy;
using namespace csol::client;
unsigned checks{},failures{},reads{},uploads{},deletes{},syncs{},clears{},activates{},deactivates{};
unsigned nativeBuys{},nativeAutoBuys{},nativeDrops{},healSounds{};
std::optional<scenario::classic::Levels> classicTest;
hud_style::Money testMoney;
bool observePurchase{},dispatchVisible{};
double time{};
std::filesystem::path resources,resourceOverlay;
bool legacyOnly{};
std::filesystem::path ResourcePath(const char* path)
{
 if(legacyOnly && (std::string_view(path)==PresentationResource ||
     std::string_view(path)==EquipmentPresentationResource ||
     std::string_view(path)==ArsenalPresentationResource))return {};
 if(!resourceOverlay.empty() && std::filesystem::is_regular_file(resourceOverlay/path))return resourceOverlay/path;
 return resources/path;
}
std::vector<std::string> commands;
std::array<cvar_t,2> cvars{};
std::array<std::string,2> favoriteStrings;
void Check(bool value,const char* text,std::source_location at=std::source_location::current())
{++checks;if(!value){++failures;std::cerr<<"FAIL "<<at.line()<<' '<<text<<'\n';}}
void Log(const char*,...){}
struct Surface final:vgui::HudTestSurface {
 struct Label {std::wstring text;std::array<int,4> color;int x,y;};
 std::vector<Label> labels;
 std::array<int,4> ink{};int textX{},textY{};bool recordLabels{};
 void PlaySound(const char* path)override{if(std::string_view(path)=="zombi/TD_Heal.wav")++healSounds;}
 void DrawSetTextColor(int r,int g,int b,int a)override{ink={r,g,b,a};}
 void DrawSetTextPos(int x,int y)override{textX=x;textY=y;}
 void DrawPrintText(const wchar_t* text,int n)override{
  if(recordLabels)labels.push_back({std::wstring(text,n),ink,textX,textY});
 }
 int next=10,w=1280,h=720;std::set<int> live;vgui::VPANEL embedded{1};
 struct Image {int texture,x0,y0,x1,y1;};std::vector<Image> images;int selectedTexture{};bool recordImages{};
 vgui::VPANEL GetEmbeddedPanel()override{return embedded;}
 void GetScreenSize(int& x,int& y)override{x=w;y=h;}
 int CreateNewTextureID(bool)override{live.insert(++next);return next;}
 void DrawSetTextureRGBA(int id,const unsigned char*,int,int,int,bool)override{++uploads;Check(live.contains(id),"upload owns real surface texture ID");}
 bool DeleteTextureByID(int id)override{++deletes;Check(live.erase(id)==1,"texture deleted once");return true;}
 unsigned textMeasures{};
 void GetTextSize(vgui::HFont,const wchar_t* text,int& x,int& y)override{++textMeasures;x=int(std::wcslen(text))*7;y=13;}
 int GetFontTall(vgui::HFont)override{return 13;}
 void GetProportionalBase(int& x,int& y)override{x=640;y=480;}
 void DrawSetTexture(int id)override{selectedTexture=id;}
 void DrawTexturedRect(int x0,int y0,int x1,int y1)override{if(recordImages)images.push_back({selectedTexture,x0,y0,x1,y1});}
} capture;
struct Input final:vgui::IInput {
 bool left{},right{};int x=-1,y=-1;vgui::VPANEL captured{};unsigned captureCalls{};
 void SetMouseFocus(vgui::VPANEL)override{}void SetMouseCapture(vgui::VPANEL p)override{captured=p;++captureCalls;}
 void GetKeyCodeText(vgui::KeyCode,char*,int)override{}
 vgui::VPANEL GetFocus()override{return 0;}vgui::VPANEL GetMouseOver()override{return 0;}
 void SetCursorPos(int a,int b)override{x=a;y=b;}void GetCursorPos(int& a,int& b)override{a=x;b=y;}
 bool WasMousePressed(vgui::MouseCode)override{return false;}bool WasMouseDoublePressed(vgui::MouseCode)override{return false;}
 bool IsMouseDown(vgui::MouseCode c)override{return c==vgui::MOUSE_LEFT?left:c==vgui::MOUSE_RIGHT?right:false;}
 void SetCursorOveride(vgui::HCursor)override{}vgui::HCursor GetCursorOveride()override{return 0;}
 bool WasMouseReleased(vgui::MouseCode)override{return false;}bool WasKeyPressed(vgui::KeyCode)override{return false;}
 bool IsKeyDown(vgui::KeyCode)override{return false;}bool WasKeyTyped(vgui::KeyCode)override{return false;}bool WasKeyReleased(vgui::KeyCode)override{return false;}
 vgui::VPANEL GetAppModalSurface()override{return 0;}void SetAppModalSurface(vgui::VPANEL)override{}void ReleaseAppModalSurface()override{}
 void GetCursorPosition(int& a,int& b)override{GetCursorPos(a,b);}
} inputCapture;
void Setup(){
 engine.Con_Printf=engine.Con_DPrintf=Log;
 engine.GetClientTime=[](){return float(time);};
 engine.Con_IsVisible=[](){return 0;};
 engine.GetViewAngles=[](float* out){out[0]=1;out[1]=2;out[2]=3;};engine.SetViewAngles=[](float*){};
 engine.pfnServerCmd=[](const char* text){if(observePurchase&&(!std::strncmp(text,"csol_buy ",9)||!std::strcmp(text,"rebuy_in\n")))dispatchVisible=visible;commands.emplace_back(text);return 1;};
 engine.pfnClientCmd=[](const char*){return 1;};
 engine.Cvar_Set=[](const char* name,const char* text){const int i=!std::strcmp(name,"ct");favoriteStrings[i]=text;cvars[i].string=favoriteStrings[i].data();};
 downstream.IN_ClearStates=[](){++clears;};downstream.IN_ActivateMouse=[](){++activates;};downstream.IN_DeactivateMouse=[](){++deactivates;};
 surface=&capture;input=&inputCapture;schemes=nullptr;extension=reinterpret_cast<IVGUI2Extension*>(1);
 for(int i=0;i<2;++i){cvars[i].name=const_cast<char*>(i?"ct":"t");favoriteStrings[i]="0,0,0,0,0,0,0,0";cvars[i].string=favoriteStrings[i].data();favoriteCvars[i]=&cvars[i];}
 view.health=100;view.spectator=0;
}
void Deliver(Kind kind,int id=0,Result result=Result::Available,int req=-1,int money=32000,int price=100){
 auto bytes=Encode({kind,req<0?request:std::uint16_t(req),std::uint16_t(id),price,money,result,2});
 Check(Receive(Message,int(bytes.size()),bytes.data())==1,"real protocol consumer accepts encoded packet");
}
void Offers(){Deliver(Kind::Begin);for(const auto& item:Catalog())Deliver(Kind::Item,item.id,Result::Available,-1,32000,item.source==WeaponSource::Csol && item.slot==WeaponSlot::Melee?0:100);Deliver(Kind::End);}
void Fresh(){
 Close(false);submittedPurchases={};observePurchase=dispatchVisible=false;visible=true;capability=true;catalogReady=false;request=7;requestedAt=time=0;balance=32000;
 category=-1;page=0;hover=-1;detailItem=0;query.clear();rowsCategory=-2;commands.clear();offers.clear();status.clear();leftInput.Reset();rightInput.Reset();swallowMouse=restoreMouse=false;inputCapture.left=inputCapture.right=false;Offers();commands.clear();
}
void Key(int key,bool down){int d=down,k=key,value{};const char* binding=nullptr;VGUI2Extension_CallbackContext context{};context.pPluginReturnValue=&value;overlay.Key_Event(d,k,binding,&context);Check(value==1,"real overlay consumes menu input");}
void LoseFocus(unsigned message)
{
 void* window{};unsigned wparam{};long lparam{};VGUI2Extension_CallbackContext context{};
 overlay.CallEngineSurfaceWndProc(window,message,wparam,lparam,&context);
}
void EquipmentCatalogTests(){
 using namespace guest::cof::light;
 if(!std::filesystem::is_regular_file(ResourcePath(EquipmentPresentationResource)))return;
 Deliver(Kind::Capability);
 Fresh();Select(7);
 const auto& baseRows=Rows();
 Check(std::none_of(baseRows.begin(),baseRows.end(),[](const Item* item){return guest::cof::light::Find(item->id)!=nullptr;}),
       "base signon excludes lantern and flares from equipment");
 Deliver(Kind::Capability,EquipmentPresentationRevision);
 Check(Load(),"equipment signon loads actual alternative catalogue");
 for(const auto& gear:{Lantern,Flare}){
  Fresh();Select(7);
  const auto& rows=Rows();
  const auto row=std::find_if(rows.begin(),rows.end(),[&](const Item* item){return item->id==gear.id;});
  Check(row!=rows.end() && presentation.images.contains(gear.id) && presentation.weaponInfo.items.contains(gear.id),
        "listed equipment has a menu image and detail card");
  if(row==rows.end())continue;
  Check((*row)->extendedPrice==gear.price,"equipment uses its configured shop price");
  const int index=int(row-rows.begin());page=index/9;
  const auto count=purchases;
  Select(index%9);
  Check(!visible && commands.size()==1 && commands.front()=="csol_buy 7 "+std::to_string(gear.id)+"\n",
        "selecting the actual equipment row submits the correct item once");
  Deliver(Kind::Result,gear.id,Result::Success,7,32000-gear.price,gear.price);
  Check(purchases==count+1,"equipment records the server purchase acknowledgement");
 }
 Deliver(Kind::Capability);
 Check(Load() && !presentation.images.contains(Lantern.id) && !presentation.images.contains(Flare.id),
       "return to a base-catalogue server releases both equipment cards");
}
void ClickSlot(int slot)
{
 const auto r=PixelBounds(presentation.slots[slot]);
 inputCapture.SetCursorPos(r.x+r.w/2,r.y+r.h/2);
 Check(Hit(inputCapture.x,inputCapture.y)==slot,"pointer resolves to the painted slot");
 Key(241,true);
 inputCapture.left=true;
 BuyMenuFrame();
 Check(visible && commands.empty(),"press and polling alone do not submit an order");
 Key(241,false);
 inputCapture.left=false;
 BuyMenuFrame();
}

void MachinegunCatalogTests()
{
 if(resourceOverlay.empty() && !std::filesystem::is_regular_file(ResourcePath(PresentationResource)))return;
 struct Quote {int id,price;const char* alias;const char* image;};
 constexpr Quote quotes[]{
  {45,5750,"mg3","mg3"}, {77,5750,"mg3xmas","mg3_xmas"},
  {59,7000,"m134","m134"}, {76,7000,"m134xmas","m134_xmas"}
 };
 int selections{};
 for(auto revision:{PresentationRevision,EquipmentPresentationRevision,ArsenalPresentationRevision})
 {
  Deliver(Kind::Capability,revision);
  Check(Load(),"negotiated machinegun catalogue loads");
  for(auto [id,price,alias,image]:quotes)
  {
   Fresh();Layout();
   ClickSlot(4);
   Check(category==5 && visible && commands.empty(),"clicking the machinegun category only changes pages");
   const auto& rows=Rows();
   const auto row=std::find_if(rows.begin(),rows.end(),[&](const Item* item){return item->id==id;});
   Check(row!=rows.end() && std::count(rows.begin(),rows.end(),Find(id))==1,
         "each machinegun appears once in its category");
   if(row==rows.end())continue;
   const auto& item=**row;
   Check(item.extendedPrice==price && item.scenarioGrade==0 && item.itemGrade==2 &&
         std::string_view(item.alias)==alias && std::string_view(item.image)==image,
         "each machinegun has the expected price, grade and image key");
   Check(presentation.images.contains(id) && presentation.weaponInfo.items.contains(id) &&
         PrepareBuyMenuItem(id),"actual card has a ready texture and weapon details");
   const int index=int(row-rows.begin());
   for(int i=0;i<index/9;++i)Key(149,true);
   Check(page==index/9,"wheel reaches the requested listing");
   const auto before=purchases;
   Deliver(Kind::Item,id,Result::Unavailable,7,32000,price);
   ClickSlot(index%9);
   Check(!CanPurchase(item) && commands.empty() && visible && purchases==before,
         "unavailable quote rejects an actual release");
   Deliver(Kind::Item,id,Result::Available,7,price-1,price);
   ClickSlot(index%9);
   Check(!CanPurchase(item) && commands.empty() && visible && purchases==before,
         "cash one below the quote rejects an actual release");
   Deliver(Kind::Item,id,Result::Available,7,price,price);
   Check(CanPurchase(item) && priceText.at(id)==L"$"+std::to_wstring(price),
         "exact cash enables the authoritative quoted price");
   ClickSlot(index%9);
   Check(!visible && commands.size()==1 && commands.front()=="csol_buy 7 "+std::to_string(id)+"\n" &&
         purchases==before,"release submits the selected id exactly once and closes before acknowledgement");
   Deliver(Kind::Result,id,Result::Success,6,0,price);
   Check(purchases==before,"stale reply ignored");
   Deliver(Kind::Result,id,Result::Success,7,0,price);
   Deliver(Kind::Result,id,Result::Success,7,0,price);
   Check(purchases==before+1,"duplicate success counted once");
   ++selections;
  }
 }
 Check(selections==12,"all four variants tested across three catalogues");
 std::cout<<"machinegun selections="<<selections<<" controlled quotes and SDK pointer events\n";
 Deliver(Kind::Capability);
 Check(Load(),"legacy catalogue still loads after the current revisions");
}

void MeleeCatalogTests()
{
 if(legacyOnly)return;
 int selections{};
 for(auto revision:{PresentationRevision,EquipmentPresentationRevision,ArsenalPresentationRevision})
 {
  Deliver(Kind::Capability,revision);
  Check(Load(),"negotiated melee catalogue loads");
  for(int id:{1020,1021,1022,1023})
  {
   Fresh();Layout();ClickSlot(8);
   Check(visible && category==9 && commands.empty(),"knife category opens without a purchase");
   const auto* knife=Find(id);
   const auto& rows=Rows();
   const auto row=std::find(rows.begin(),rows.end(),knife);
   Check(knife && row!=rows.end() && std::count(rows.begin(),rows.end(),knife)==1,
         "each new melee item has a unique row");
   if(!knife || row==rows.end())continue;
   Check(knife->extendedPrice==0 && presentation.images.contains(id) &&
         presentation.weaponInfo.items.contains(id) && PrepareBuyMenuItem(id),
         "free melee item has a real image and detail card");
   const int index=int(row-rows.begin());
   for(int i=0;i<index/9;++i)Key(149,true);
   Check(page==index/9,"melee listing is reachable");
   Deliver(Kind::Item,id,Result::Unavailable,7,0,0);
   ClickSlot(index%9);
   Check(!CanPurchase(*knife) && commands.empty() && visible,"beginner lock rejects even a free knife");
   Deliver(Kind::Item,id,Result::Available,7,0,0);
   Check(CanPurchase(*knife) && priceText.at(id)==L"$0","free item selectable at zero balance");
   ClickSlot(index%9);
   Check(!visible && commands==std::vector<std::string>{"csol_buy 7 "+std::to_string(id)+"\n"},
         "melee slot dispatches the exact purchase id once");
   Fresh();query.assign(knife->alias,knife->alias+std::strlen(knife->alias));rowsCategory=-2;
   const auto& found=Rows();
   Check(std::find(found.begin(),found.end(),knife)!=found.end(),"search finds each knife by alias");
   Deliver(Kind::Item,id,Result::Available,7,32000,1);
   Purchase(*knife);
   Check(!CanPurchase(*knife) && !offers.contains(id) && visible && commands.empty(),
         "a forged positive knife quote cannot replace the zero-price offer");
   Deliver(Kind::Begin);Deliver(Kind::End);Purchase(*knife);
   Check(visible && commands.empty(),"withdrawn knife cannot be purchased");
   ++selections;
  }
 }
 Check(selections==12,"four free melee items across all three new catalogues");
 std::cout<<"melee selections="<<selections<<'\n';
 Deliver(Kind::Capability);Check(Load(),"restore fallback catalogue after melee listings");
}
void QuoteLifecycle()
{
 struct Revision {int id;const char* file;bool equipment,arsenal;};
 constexpr Revision choices[]{
  {0,LegacyPresentationResource,false,false}, {16,LegacyPresentationResource,false,false},
  {17,LegacyEquipmentPresentationResource,true,false}, {18,LegacyArsenalPresentationResource,true,true},
  {19,PreviousPresentationResource,false,false}, {20,PreviousEquipmentPresentationResource,true,false},
  {21,PreviousArsenalPresentationResource,true,true}, {22,R13PresentationResource,false,false},
  {23,R13EquipmentPresentationResource,true,false}, {24,R13ArsenalPresentationResource,true,true},
  {25,R14PresentationResource,false,false}, {26,R14EquipmentPresentationResource,true,false},
  {27,R14ArsenalPresentationResource,true,true},
  {28,R15PresentationResource,false,false}, {29,R15EquipmentPresentationResource,true,false},
  {30,R15ArsenalPresentationResource,true,true},
  {31,PresentationResource,false,false}, {32,EquipmentPresentationResource,true,false},
  {33,ArsenalPresentationResource,true,true},
  {65535,LegacyPresentationResource,false,false}
 };
 for(auto [id,file,gear,arsenal]:choices){
  Deliver(Kind::Capability,id);
  Check(std::string_view(MenuResource(gear))==file && equipmentCatalog==gear && arsenalCatalog==arsenal,
        "negotiation chooses matching images and item categories");
 }
 Check(Load(),"fallback catalogue reloads after negotiation");
 Fresh();
 category=5;
 const auto* gun=Find(45);
 auto listed=[&]{const auto& rows=Rows();return std::find(rows.begin(),rows.end(),gun)!=rows.end();};
 Check(gun && listed(),"server quote exposes the machinegun");
 Deliver(Kind::Begin);
 Check(!listed() && !CanPurchase(*gun) && !priceText.contains(45),"refresh withdraws the previous offer before new items arrive");
 Deliver(Kind::Item,45,Result::Available,6,32000,5750);
 Deliver(Kind::End);
 Check(!listed() && !CanPurchase(*gun),"a stale quote cannot revive a missing offer");
 Purchase(*gun);
 Check(visible && commands.empty(),"missing offer cannot be ordered from an old favourite");
 Deliver(Kind::Begin);
 Deliver(Kind::Item,45,Result::Available,7,5750,5750);
 Check(!CanPurchase(*gun),"partial catalogue cannot be purchased");
 Deliver(Kind::End,0,Result::Available,7,5750);
 Check(listed() && balance==5750 && CanPurchase(*gun),"final quote with exact funds is usable");
 Deliver(Kind::Item,45,Result::Available,7,5750,0);
 Purchase(*gun);
 Check(!CanPurchase(*gun) && !listed() && !priceText.contains(45) && visible && commands.empty(),"a zero CSOL quote cannot be used or retain the old offer");
 Deliver(Kind::Begin);
 Deliver(Kind::Item,45,Result::Available,7,5749,5750);
 Deliver(Kind::End,0,Result::Available,7,5749);
 Purchase(*gun);
 Check(listed() && balance==5749 && !CanPurchase(*gun) && visible && commands.empty(),"one unit short cannot submit an order");
 Deliver(Kind::Item,22,Result::Available,7,0,0);
 Check(balance==0 && CanPurchase(*Find(22)),"a native zero-price offer still follows the server");
}

void DirectPurchaseFilter()
{
 Fresh();
 constexpr int csolRifle = 112, csolKnife = 1022, stockRifle = 22;
 Check(offers.contains(csolRifle) && offers.contains(csolKnife) && offers.contains(stockRifle),
       "priced firearms and approved free melee selections enter the catalog");
 for (const int section : {4, 9})
 {
  category = section;
  const auto& rows = Rows();
  Check(std::all_of(rows.begin(), rows.end(), [](const Item* item) { return IsDirectPurchaseItem(*item); }),
        "firearm and knife categories only contain direct-purchase items");
 }
 query = L"skull";
 rowsCategory = -2;
 Check(std::any_of(Rows().begin(), Rows().end(), [](const Item* item) { return item->id == csolRifle; }),
       "search finds an offered CSOL firearm by alias");
 const auto saved = favoriteStrings[team - 1];
 favoriteStrings[team - 1] = "112,1022,22,0,0,0,0,0";
 cvars[team - 1].string = favoriteStrings[team - 1].data();
 LoadFavorites();
 Check(favorites[0] == csolRifle && favorites[1] == csolKnife && favorites[2] == stockRifle,
       "favorites keep approved melee selections alongside firearms");
 favoriteStrings[team - 1] = saved;
 cvars[team - 1].string = favoriteStrings[team - 1].data();
 LoadFavorites();
 Deliver(Kind::Item,csolRifle,Result::Unavailable);
 Purchase(*Find(csolRifle));
 Check(visible && commands.empty(), "difficulty-locked server quote never dispatches");
 Deliver(Kind::Item,csolRifle,Result::Available);
 Purchase(*Find(csolRifle));
 Check(!visible && commands.size()==1 && commands.front()=="csol_buy 7 112\n",
       "the same item dispatches once when the server authorizes it");

 const Item ordinary = *Find(csolRifle);
 for (int grade : {5,6,7,8,9})
 {
  Item sample=ordinary;
  sample.itemGrade=grade;
  for (int level : {0,1,2,3,4,7,8})
   Check(DirectPurchaseAllowed(sample,level)==((grade==5 || grade==6 || grade==8) && level>=(grade==5?2:4) && level<=7),
         "grade threshold is inclusive and invalid difficulties stay closed");
 }
 const Item legendary = *Find(725);
 Item unknown = ordinary;unknown.itemGrade=-1;
 for (int difficulty=1;difficulty<=7;++difficulty)
 {
  Check(DirectPurchaseAllowed(ordinary,difficulty)==(difficulty>=2),"rated CSOL opens at Normal");
  Check(DirectPurchaseAllowed(legendary,difficulty)==(difficulty>=4),"Legendary opens at Nightmare");
  Check(!DirectPurchaseAllowed(unknown,difficulty),"unverified grade never bypasses the gate");
  Check(DirectPurchaseAllowed(*Find(stockRifle),difficulty),"CS 1.6 stays available at every difficulty");
 }
}

void GradeRows()
{
 using Rgba=std::array<int,4>;
 constexpr Rgba white{255,255,255,255},pink{255,0,180,255},gold{237,169,25,255};
 constexpr Rgba faded{255,255,255,51},gray{200,200,200,255};
 constexpr Rgba colors[]{white,white,{105,179,151,255},{105,185,228,255},
    {205,81,81,255},gold,pink,{171,117,81,255},{170,90,240,255}};
 for(int i=-1;i<=9;++i)
  Check(ItemNameColor(i,true,false)==colors[i>=0 && i<=8 ? i : 0],"foreground palette and white fallback");
 const auto inspect=[&](int id,Rgba expected,bool enabled){
  const auto& rows=Rows();
  const auto it=std::find(rows.begin(),rows.end(),Find(id));
  Check(it!=rows.end(),"priced item remains visible in the menu");
  if(it==rows.end())return;
  const int index=int(it-rows.begin()),slot=index%9;
  page=index/9;
  const auto r=presentation.slots[slot];
  const auto inspectLabel=[&](int x,std::wstring_view text,const Rgba& color){
   return std::count_if(capture.labels.begin(),capture.labels.end(),[&](const Surface::Label& draw){
    return draw.x==X(r.x+x)&&draw.y==Y(r.y+7)&&draw.text==text&&draw.color==color;
   })==1;
  };
  for(int focus:{-1,slot}){
   hover=focus;capture.labels.clear();capture.recordLabels=true;Paint();capture.recordLabels=false;
   Check(inspectLabel(32,itemNames.at(id),expected),"actual item foreground survives pagination and hover");
   Check(inspectLabel(10,std::to_wstring(slot+1),presentation.colors.at(enabled?"basetext":"labeldimtext")),
         "key cap foreground is independent of the item grade");
  }
 };
 for(int revision:{16,17,18,22,23,24,25,26,27,28,29,30,31,32,33}){
  if(legacyOnly && revision>=22)continue;
  Deliver(Kind::Capability,revision);Check(Load(),"grade test uses negotiated catalogue");
  Fresh();font=11;titleFont=12;tabFont=13;closeFont=14;Layout();
  category=8;inspect(144,gold,true);inspect(725,pink,true);inspect(726,pink,true);
  for(int id:{725,726}){
   Deliver(Kind::Item,id,Result::Unavailable,7,16000,6100);
   inspect(id,faded,false);
   Purchase(*Find(id));Check(visible&&commands.empty(),"locked legendary click sends nothing");
   query=L"beamgun";rowsCategory=-2;
   inspect(id,gray,false);
   Deliver(Kind::Item,id,Result::Available,7,6099,6100);
   inspect(id,gray,false);
   Deliver(Kind::Item,id,Result::Available,7,6100,6100);
   inspect(id,pink,true);
   query.clear();rowsCategory=-2;
  }
  category=1;inspect(130,colors[3],true);inspect(244,colors[4],true);
  inspect(16,white,true);inspect(896,presentation.colors.at("basetext"),true);
  category=4;inspect(112,colors[3],true);inspect(181,colors[4],true);
  category=5;inspect(45,colors[2],true);inspect(197,white,true);
  category=8;inspect(144,gold,true);
  Check(presentation.weaponInfo.items.at(725).grade==std::array<int,3>{4,6,6} &&
        presentation.weaponInfo.items.at(144).grade==std::array<int,3>{4,3,4},
        "overall name foreground leaves all detail grades intact");
  std::cout<<"grade catalogue "<<revision<<" verified category/search/hover/key caps and locked rows\n";
 }
 Deliver(Kind::Capability);Check(Load(),"restore default catalogue after name-color checks");
 Fresh();
}

#include "../csol-warehouse/direct.hpp"
void StateTests(){
 Fresh();visible=false;capability=false;oldBuy=[](){++nativeBuys;};const auto nativeBefore=nativeBuys;OpenMenu(true);Check(!visible&&nativeBuys==nativeBefore+1,"ordinary server falls back through chained native buy");
 Deliver(Kind::Capability);OpenMenu(false);Check(visible&&!catalogReady&&request==8&&commands.size()==1,"capable open requests authoritative catalog");OpenMenu(false);Check(!visible,"buy toggle closes visible menu");
 unsigned char malformed[1]{};const auto rejectedBefore=rejected;Check(Receive(Message,1,malformed)==0&&rejected==rejectedBefore+1,"malformed protocol rejected");
 Fresh();const auto* item=Find(22);Check(item!=nullptr,"catalog lookup actual M4A1");
 const auto before=purchases;observePurchase=true;Purchase(*item);observePurchase=false;
 Check(dispatchVisible&&!visible&&commands.size()==1,"ordinary send precedes same-stack close without reply wait");
 Check(commands[0]=="csol_buy 7 22\n"&&purchases==before,"ordinary dispatch does not invent authoritative success");
 Purchase(*item);Purchase(*Find(16));Check(commands.size()==1,"closed menu cannot dispatch extra direct purchases");
 time=100;BuyMenuFrame();Deliver(Kind::Result,22,Result::Success,7,123);
 Check(!visible&&purchases==before+1,"delayed ordinary authority success is recorded after local close");
 const auto closedBalance=balance;Deliver(Kind::Result,22,Result::Success,7,5);
 Check(purchases==before+1&&balance==closedBalance,"duplicate detached success neither recounts nor updates UI balance");
 // Compare current UI/transaction state around detached or invalid receipts.
 // Legitimate ordinary success updates only detached authority accounting.
 const auto ui=[](){return std::tuple{visible,catalogReady,request,balance,balanceText,status,category,page,query,offers.size(),commands.size()};};
 Fresh();Purchase(*item);OpenMenu(false);Offers();category=4;page=1;query=L"new search";status=L"new menu state";
 const auto freshUI=ui();const auto freshCount=purchases;
 Deliver(Kind::Result,16,Result::Success,7,1);Check(ui()==freshUI&&purchases==freshCount,"wrong item cannot consume detached ordinary token");
 Deliver(Kind::Result,22,Result::Success,999,2);Check(ui()==freshUI&&purchases==freshCount,"wrong token cannot acknowledge ordinary purchase");
 Deliver(Kind::Result,22,Result::Available,7,3);Check(ui()==freshUI&&purchases==freshCount,"availability packet is not ordinary completion");
 Deliver(Kind::Result,22,Result::Success,7,4);
 Check(ui()==freshUI&&purchases==freshCount+1,"old ordinary ack preserves reopened UI catalog balance query and status");
 Deliver(Kind::Result,22,Result::Success,7,5);Check(ui()==freshUI&&purchases==freshCount+1,"duplicate ordinary ack cannot close reopened UI");
 Deliver(Kind::Result,16,Result::Success,request,6);Check(ui()==freshUI&&purchases==freshCount+1,"unrequested current-token result cannot mutate UI or history");
 for(const auto failure:{Result::Insufficient,Result::Failed,Result::Unavailable}){
   Fresh();Purchase(*item);OpenMenu(false);Offers();status=L"unrelated menu";const auto failureUI=ui();const auto count=purchases;
   Deliver(Kind::Result,22,failure,7,7);Check(ui()==failureUI&&purchases==count,"detached rejection consumes request without changing reopened UI");
   Deliver(Kind::Result,22,Result::Success,7,8);Check(ui()==failureUI&&purchases==count,"success after completed rejection is ignored");
 }
 Fresh();const auto rapidBefore=purchases;Purchase(*item);OpenMenu(false);Offers();Purchase(*Find(16));OpenMenu(false);Offers();
 Check(visible&&request==9&&commands.size()==4,"rapid reopen dispatches independent purchases without waiting gate");
 const auto rapidUI=ui();Deliver(Kind::Result,16,Result::Success,8,9);Deliver(Kind::Result,22,Result::Success,7,10);
 Check(ui()==rapidUI&&purchases==rapidBefore+2,"out-of-order ordinary acknowledgements preserve both purchases and current menu");
 Fresh();balance=0;Purchase(*item);Check(commands.empty(),"insufficient cached balance sends nothing");
 Fresh();offers[item->id].result=Result::Unavailable;Purchase(*item);Check(commands.empty(),"unavailable offer sends nothing");
 Fresh();Refresh();Check(!catalogReady&&offers.empty()&&request==8&&commands.size()==1,"fresh request clears previous offers");
 Deliver(Kind::End,0,Result::Available,7);Check(!catalogReady,"stale catalog end ignored");
 time=6;Check(ExpireRequest()&&!catalogReady&&visible,"timed out request remains visibly unavailable");
 Fresh();request=65534;Purchase(*item);OpenMenu(false);Offers();Purchase(*Find(16));OpenMenu(false);Offers();
 const auto wrapUI=ui();const auto wrapCount=purchases;
 Check(request==1,"request wrap skips zero after maximum-token purchase");
 Deliver(Kind::Result,22,Result::Success,65534,11);Deliver(Kind::Result,16,Result::Success,65535,12);
 Check(ui()==wrapUI&&purchases==wrapCount+2,"high-end token acknowledgements remain independent across wrap");
 Fresh();request=1;Purchase(*item);request=65535;OpenMenu(false);Offers();const auto reuseUI=ui();const auto reuseCount=purchases;
 Deliver(Kind::Result,22,Result::Success,1,13);Check(ui()==reuseUI&&purchases==reuseCount,"reused token retires old request before new submission");
 Purchase(*Find(16));Deliver(Kind::Result,22,Result::Success,1,14);Check(purchases==reuseCount,"wrong old item cannot acknowledge a reused token");
 Deliver(Kind::Result,16,Result::Success,1,15);Check(purchases==reuseCount+1,"reused token accepts its newly submitted matching item");
 Fresh();Purchase(*item);OpenMenu(false);Offers();Purchase(*Find(16));const auto resetCount=purchases;ResetBuyMenu();
 Check(!capability&&!visible&&request==0,"session reset retires UI ownership and detached purchase tokens");
 Deliver(Kind::Result,22,Result::Success,7,16);Deliver(Kind::Result,16,Result::Success,8,17);
 Check(purchases==resetCount&&!visible&&!capability,"session reset discards all detached old acknowledgements");Check(Load(),"resources reload after real session reset");
 Fresh();category=4;Rows();Layout();const auto r=PixelBounds(presentation.slots[0]);inputCapture.x=r.x+r.w/2;inputCapture.y=r.y+r.h/2;
 Key(241,true);Check(commands.empty(),"mouse press does not buy");inputCapture.left=true;BuyMenuFrame();Key(241,false);inputCapture.left=false;BuyMenuFrame();Check(commands.size()==1,"event plus polling release purchases exactly once");
 Fresh();usercmd_t cmd{};cmd.buttons=IN_ATTACK|IN_ATTACK2;cmd.forwardmove=123;cmd.sidemove=234;cmd.upmove=345;BuyMenuCreateMove(&cmd,1);Check(!cmd.buttons&&!cmd.forwardmove&&!cmd.sidemove&&!cmd.upmove&&cmd.viewangles[2]==angles[2],"real create move freezes menu gameplay input");
 Close();cmd.buttons=IN_ATTACK|IN_ATTACK2;inputCapture.left=true;BuyMenuCreateMove(&cmd,1);Check(cmd.buttons==0&&swallowMouse,"close swallows held attacks");inputCapture.left=false;BuyMenuCreateMove(&cmd,1);Check(!swallowMouse,"release ends swallow state");
 Fresh();view.health=0;BuyMenuFrame();Check(!visible,"death closes menu");view.health=100;
 Fresh();category=4;const auto& favoritesRows=Rows();const auto expected=favoritesRows.front()->id;EditFavorite(0);Check(favorites[0]==expected,"actual favorite editor saves visible item");EditFavorite(30);Check(favorites[0]==0,"actual favorite editor removes saved slot");
 Fresh();const auto unsolicitedUI=ui();const auto countBefore=purchases;Deliver(Kind::Result,16,Result::Success);
 Check(ui()==unsolicitedUI&&purchases==countBefore,"unrequested result leaves ordinary UI and authority accounting untouched");
}
void WindowFocusTests()
{
 font=11;titleFont=12;tabFont=13;closeFont=14;
 for(unsigned message:{0u,unsigned(WM_KILLFOCUS),unsigned(WM_ACTIVATEAPP)}){
  Fresh();category=4;Rows();Layout();
  const auto slot=PixelBounds(presentation.slots[0]);
  inputCapture.x=slot.x+slot.w/2;inputCapture.y=slot.y+slot.h/2;
  inputCapture.left=inputCapture.right=true;
  Key(241,true);Key(242,true);
  const auto state=std::tuple{request,category,page,favorites};
  const auto drawBefore=draws,deactivateBefore=deactivates,captureBefore=inputCapture.captureCalls;
  buyFixtureFocused=false;
  if(message)LoseFocus(message);
  else Key('r',true); // Input may arrive before HUD_Frame observes focus loss.
  BuyMenuFrame();Paint();BuyMenuFrame();Paint();
  Check(visible&&catalogReady&&draws==drawBefore+2,"background buy menu continues drawing with its catalog");
  Check(deactivates==deactivateBefore&&inputCapture.captureCalls==captureBefore+1,"focus loss clears capture once without taking the background cursor");
  Key('r',true);Key(241,false);Key(242,false);
  Check(commands.empty()&&std::tuple{request,category,page,favorites}==state,"background events do not purchase or edit selection");
  buyFixtureFocused=true;
  BuyMenuFrame();Key(241,true);Key(242,true);
  inputCapture.left=inputCapture.right=false;
  Key(241,false);Key(242,false);
  BuyMenuFrame();
  Check(visible&&commands.empty()&&favorites==std::get<3>(state),"release of focus click cannot buy or edit a favorite");
  Key(241,true);Key(241,false);
  Check(!visible&&commands.size()==1&&commands.front().starts_with("csol_buy 7 "),"fresh click after focus restoration purchases exactly once");
 }
 Fresh();
 SDL_Event lost{};
 lost.type=SDL_WINDOWEVENT;
 lost.window.event=SDL_WINDOWEVENT_FOCUS_LOST;
 void* event=&lost;
 void* userData=nullptr;
 VGUI2Extension_CallbackContext context{};
 overlay.CallEngineSurfaceAppProc(event,userData,&context);
 Check(visible&&inputSuspended,"SDL focus event suspends the active purchase menu before the input frame");
 Key('r',true);
 Check(commands.empty(),"queued keys after SDL focus loss cannot rebuy");
 Close(false);buyFixtureFocused=false;
 const auto before=deactivates;
 OpenMenu(false);Offers();Paint();
 Check(visible&&catalogReady&&deactivates==before,"server-requested purchase menu opens in background without capture");
 view.health=0;BuyMenuFrame();view.health=100;buyFixtureFocused=true;
 Check(!visible,"death closes an unfocused buy menu");
}
void RebuyTests(){
 // The registered command wrapper is tested directly; a physical F2 binding
 // and original special HW state are separate runtime/evidence boundaries.
 ResetBuyMenu();capability=true;commands.clear();time=0;
 const auto beforeReads=reads,beforeUploads=uploads;
 Rebuy();
 Check(commands==std::vector<std::string>{"cl_rebuy\n"}&&!visible&&!loaded&&!catalogReady&&request==0&&offers.empty(),"F2 command needs no local history catalog resources or open menu");
 Check(reads==beforeReads&&uploads==beforeUploads,"F2 command performs no resource reads or uploads");
 for(int i=0;i<16;++i)Rebuy();
 Check(commands.size()==17&&std::all_of(commands.begin(),commands.end(),[](const auto& command){return command=="cl_rebuy\n";}),
  "user-requested no interval forwards every same-time F2 command");
 time=-1;Rebuy();Check(commands.size()==18,"backward client time cannot suppress F2 dispatch");
 view.health=0;Rebuy();Check(commands.size()==19,"F2 forwards death-state request for server authority rather than inventing client gate");
 view.health=100;view.spectator=1;Rebuy();Check(commands.size()==20,"F2 forwards spectator-state request for server authority");view.spectator=0;
 ResetBuyMenu();capability=true;commands.clear();time=0;Rebuy();
 Check(commands==std::vector<std::string>{"cl_rebuy\n"},"host session reset retains immediate F2 command dispatch");
 Check(Load(),"resources reload after F2 reset cases");
 Fresh();capability=false;visible=false;
 // A non-capturing callback is required by the real command ABI.
 oldRebuy=[](){++nativeBuys;};const auto originalBefore=nativeBuys;time=3;Rebuy();
 Check(nativeBuys==originalBefore+1&&commands.empty()&&!visible,"ordinary server F2 calls chained original command");
 oldRebuy=nullptr;time=4;Rebuy();
 Check(commands==std::vector<std::string>{"rebuy\n"}&&!visible,"ordinary server missing original callback sends native rebuy command");
 Fresh();time=10;const auto ui=[](){return std::tuple{visible,catalogReady,request,balance,balanceText,status,category,page,query,offers.size()};};
 const auto beforeUI=ui();Rebuy();Check(commands==std::vector<std::string>{"cl_rebuy\n"}&&ui()==beforeUI,"F2 sends once without acquiring or closing an existing menu");
 commands.clear();observePurchase=true;dispatchVisible=false;Click(41);observePurchase=false;
 Check(dispatchVisible&&!visible&&commands==std::vector<std::string>{"rebuy_in\n"},"menu rebuy follows F2 at the same time then closes in the same stack");
 Fresh();catalogReady=false;StartRebuy();Check(commands==std::vector<std::string>{"rebuy_in\n"}&&!visible,"visible menu rebuy does not require a client catalog");
 commands.clear();StartRebuy();Check(commands.empty(),"closed menu cannot send an additional menu rebuy");
 Fresh();Purchase(*Find(22));const auto ordinaryRequest=request;const auto purchaseBefore=purchases;
 time=20;Rebuy();Check(commands.size()==2&&commands.back()=="cl_rebuy\n"&&!visible,"F2 does not wait for detached ordinary purchase authority");
 const auto rebuyCommands=commands;Deliver(Kind::Result,22,Result::Success,ordinaryRequest,2);
 Check(purchases==purchaseBefore+1&&commands==rebuyCommands&&!visible,"ordinary authority result does not restart or advance an F2 queue");
 Deliver(Kind::Result,22,Result::Success,ordinaryRequest,1);Check(purchases==purchaseBefore+1&&commands==rebuyCommands,"duplicate ordinary result remains isolated from F2 command");
 Fresh();time=30;Rebuy();const auto unsolicitedBefore=purchases;const auto f2UI=ui();
 Deliver(Kind::Result,16,Result::Success);Check(purchases==unsolicitedBefore&&ui()==f2UI&&commands.size()==1,"F2 creates no fake pending per-item result entitlement");
 ResetBuyMenu();Check(Load(),"resources reload before immediate command entry tests");Fresh();visible=false;commands.clear();
 const auto token=request;time=0;const auto oldReads=reads,oldDeactivates=deactivates,oldClears=clears;
 Rebuy();Open();
 Check(!visible && request==token && commands==std::vector<std::string>({"cl_rebuy\n","csol_weapon_shop\n"}) &&
       reads==oldReads && deactivates==oldDeactivates && clears==oldClears,
       "B only requests server permission, with no local reads or input capture");
 usercmd_t move{};move.buttons=IN_ATTACK;move.forwardmove=125;
 BuyMenuCreateMove(&move,1);
 Check(move.buttons==IN_ATTACK && move.forwardmove==125 && !visible,"denied B does not consume movement or attacks");
 unsigned char menu=28;
 Check(VGUI("VGUIMenu",1,&menu)==1 && visible && request==token+1 && commands.size()==3 &&
       commands.back()=="csol_buy_menu "+std::to_string(token+1)+"\n","server admission opens one real catalog");
 BuyMenuLeaveZone();Check(!visible,"leaving the buy zone closes the custom menu");
 Open();Rebuy();
 Check(!visible && request==token+1 && commands.size()==5 && commands.back()=="cl_rebuy\n",
       "same-frame F2 still dispatches while B awaits admission");
 VGUI("VGUIMenu",1,&menu);Check(visible && request==token+2,"later admission opens the menu");
 Open();Check(!visible && commands.size()==6,"B closes the visible menu locally");
 capability=false;visible=false;const auto buyBefore=nativeBuys;commands.clear();
 oldBuy=[](){++nativeBuys;};oldRebuy=[](){++nativeBuys;};
 for(int i=0;i<2;++i){Open();Rebuy();}
 Check(nativeBuys==buyBefore+4&&commands.empty(),"ordinary-server native buy and rebuy callbacks preserve repeated same-time input");
 oldRebuy=nullptr;
}
void RefreshTests(){
 Fresh();font=11;titleFont=12;tabFont=13;fontRecipeTall=13;titleRecipeTall=18;tabRecipeTall=13;privateFont=reinterpret_cast<HANDLE>(1);
 ResourceFontPreparation prepared;PrepareBuyResourceFonts(prepared);Check(prepared.sources.size()==1&&prepared.recipes.size()==3,"refresh ON prepares body title tab font recipes from current resource");
 const auto caps=capability;const auto textureCount=capture.live.size();InvalidateBuyResources();
 Check(!visible&&!loaded&&presentation.images.empty()&&textures.empty()&&imageRefs.empty()&&capture.live.empty(),"resource invalidation retires all presentation textures");
 Check(capability==caps&&textureCount>0,"resource invalidation preserves session capability");
 Check(Load(),"real resource reload succeeds after invalidation");privateFont=nullptr;
}
void HotPath(){
 Fresh();font=11;titleFont=12;tabFont=13;closeFont=14;category=4;Rows();Layout();Paint();
 const auto readBefore=reads,uploadBefore=uploads;allocation_probe::calls=0;allocation_probe::active=true;for(int i=0;i<100;++i)Paint();allocation_probe::active=false;
 std::cout<<"hotpath paint100 allocations="<<allocation_probe::calls<<" reads="<<reads-readBefore<<" uploads="<<uploads-uploadBefore<<'\n';
 Check(!allocation_probe::calls && reads==readBefore && uploads==uploadBefore,"warm paint has no new allocations, resource reads or uploads");
 allocation_probe::calls=0;allocation_probe::active=true;for(int i=0;i<100;++i)Text(0,0,L"x","brightcontroltext");allocation_probe::active=false;
 std::cout<<"hotpath brightcolor100 allocations="<<allocation_probe::calls<<'\n';
 allocation_probe::calls=0;allocation_probe::active=true;for(int i=0;i<100;++i)BuyMenuFrame();allocation_probe::active=false;
 std::cout<<"hotpath frame100 allocations="<<allocation_probe::calls<<" reads="<<reads-readBefore<<" uploads="<<uploads-uploadBefore<<'\n';
 const auto drawBefore=draws;resource_refresh_detail::readsAllowed=false;int x{},y{},w{},h{};VGUI2Extension_CallbackContext context{};context.IsPost=true;overlay.Paint(x,y,w,h,&context);resource_refresh_detail::readsAllowed=true;Check(draws==drawBefore,"refresh read gate blocks actual overlay painting");
}
void ClassicShopTests(){
 Fresh();
 font=11;titleFont=12;tabFont=13;closeFont=14;
 Layout();
 const auto quote=[](int cash){
  Deliver(Kind::Begin,0,Result::Available,-1,cash,3000);
  Check(!catalogReady && ClassicShop()==classicTest.has_value(),"level quote and levels are independent of weapon completion");
  Deliver(Kind::End,0,Result::Available,-1,cash,0);
 };
 quote(7500);
 Check(!ClassicShop(),"no upgrade controls without an authoritative level packet");
 classicTest=scenario::classic::Levels{1,2};
 UpdateClassicShop();
 Check(ClassicShop() && balance==7500,"cash quote and classic levels activate together");
 const auto hit=[](int i){
  const auto r=PixelBounds(ClassicRow(i));return Hit(r.x+r.w/2,r.y+r.h/2);
 };
 Check(hit(0)==ClassicFirst && hit(1)==ClassicFirst+1,"each visible upgrade has its own hitbox");
 Check(std::wstring_view(classicLines[0].value)==L"100  →  120 HP" &&
       std::wstring_view(classicLines[1].value)==L"110%  →  120%","next health and attack amounts");
 testMoney={2999,0,true};
 UpdateClassicShop();
 const auto sounds=healSounds;
 Click(ClassicFirst);Click(ClassicFirst+1);
 Check(balance==2999 && hit(0)==-1 && hit(1)==-1 && commands.empty() && visible && sounds==healSounds,
       "insufficient money disables touch and dispatch without closing");
 buyFixtureFocused=false;
 testMoney.amount=3000;classicTest->health=41;
 BuyMenuFrame();
 Check(inputSuspended && balance==3000 && std::wstring_view(classicLines[0].value)==L"900 HP"
       && visible && commands.empty(),"background levels and cash stay current without taking input");
 buyFixtureFocused=true;
 BuyMenuFrame();
 Check(hit(0)==-1 && hit(1)==ClassicFirst+1,"health cap is separate from attack");
 Paint();
 const auto measured=capture.textMeasures;
 for(int i=0;i<100;++i)PaintClassicShop();
 std::cout<<"classic paint100 text measurements="<<capture.textMeasures-measured<<'\n';
 Check(capture.textMeasures==measured,"stable upgrade labels do not remeasure text each paint");
 const auto cold=std::pair{reads,uploads};
 allocation_probe::calls=0;allocation_probe::active=true;
 for(int i=0;i<100;++i){UpdateClassicShop();Paint();}
 allocation_probe::active=false;
 Check(!allocation_probe::calls && std::pair{reads,uploads}==cold,"classic warm frames need no allocations, file reads or uploads");
 const auto attackButton=PixelBounds(ClassicRow(1));
 inputCapture.x=attackButton.x+attackButton.w-15;
 inputCapture.y=attackButton.y+attackButton.h/2;
 inputCapture.left=true;BuyMenuFrame();
 Check(visible && commands.empty(),"pressing a level button does not spend cash");
 inputCapture.left=false;BuyMenuFrame();BuyMenuFrame();
 Click(ClassicFirst+1);
 Check(!visible && !ClassicShop() && commands.size()==1 && commands[0]=="dmgup 7\n" && healSounds==sounds+1,
       "one attack dispatch and one sound close the shop even on a second click");
 Fresh();
 Check(!ClassicShop(),"ordinary quote rejects stale classic levels");
 classicTest=scenario::classic::Levels{40,41};
 quote(3000);
 Check(hit(1)==-1 && hit(0)==ClassicFirst,"attack cap is separate from health");
 Click(ClassicFirst);
 Check(!visible && commands.size()==1 && commands[0]=="hup 7\n" && healSounds==sounds+2,
       "health sends the current request and closes");
 classicTest.reset();testMoney={};
 Fresh();Check(!ClassicShop(),"modern room does not show upgrade controls");
}
void ClassicShortcutTests(){
 const auto saved=favorites;
 const auto savedConfig=favoriteStrings;
 const auto press=[](int key,bool down=true,bool post=false){
  const char* binding=key=='s'?"+back":"+moveright";
  int state=down,value{};
  VGUI2Extension_CallbackContext ctx{};
  ctx.IsPost=post;ctx.pPluginReturnValue=&value;
  overlay.Key_Event(state,key,binding,&ctx);
  return value==1 && ctx.Result==VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS;
 };
 const auto begin=[](int cash){
  Fresh();
  favorites={22,16,112,22,16,112,22,16};
  Deliver(Kind::Begin,0,Result::Available,-1,cash,3000);
  for(int id:{22,16,112})Deliver(Kind::Item,id,Result::Available,-1,cash,100);
 };
 const auto finish=[](int cash){Deliver(Kind::End,0,Result::Available,-1,cash,0);};
 const auto paint=[]{
  capture.labels.clear();capture.recordLabels=true;Paint();capture.recordLabels=false;
 };
 const auto count=[](std::wstring_view label){
  return std::count_if(capture.labels.begin(),capture.labels.end(),[&](const auto& draw){return draw.text==label;});
 };
 const auto sounds=healSounds;
 begin(7500);finish(7500);
 press('s');press('d');
 Check(visible&&commands.empty(),"a classic quote without levels cannot buy a saved weapon");
 classicTest=scenario::classic::Levels{1,1};
 begin(7500);
 paint();
 Check(!catalogReady && count(L"升级(S)")==1 && count(L"升级(D)")==1,
       "classic rows are drawn as soon as levels and quote arrive");
 Purchase(*Find(22));
 Check(commands.empty() && visible,"partial weapon catalog still cannot buy a gun");
 Check(press('s') && !visible && commands==std::vector<std::string>{"hup 7\n"},
       "S buys exactly once before the weapon tail");
 finish(7500);
 Check(!visible && !catalogReady && commands.size()==1 && healSounds==sounds+1,
       "a late catalog end cannot reopen or replay the upgrade");
 begin(7500);finish(7500);
 paint();
 Check(count(L"升级(S)")==1&&count(L"升级(D)")==1&&count(L"$3000")==2,
       "the two visible upgrade buttons advertise their own key and cost");
 Check(count(L"S")==0&&count(L"D")==0&&count(L"F")==0,"classic menu removes competing favorite hints");
 testMoney={2999,0,true};UpdateClassicShop();paint();
 Check(count(L"$3000  金钱不足")==2&&!count(L"$3000"),"wallet change refreshes both prices");
 classicTest->health=41;UpdateClassicShop();paint();
 Check(count(L"已满级")==1&&count(L"900 HP")==1&&count(L"$3000  金钱不足")==1,
       "a disabled level becoming capped changes only its own price and preview");
 const auto originalFont=font;
 ++font;const auto used=capture.textMeasures;PaintClassicShop();
 Check(capture.textMeasures>used,"a new font reflows cached upgrade labels");
 font=originalFont;testMoney={};classicTest->health=1;
 begin(7500);finish(7500);paint();
 Check(count(L"$3000")==2&&count(L"100  →  120 HP")==1&&!count(L"已满级"),"new room resets cap labels and preview");
 for(int i=0;i<8;++i){
  const auto r=FavoriteBounds(i);
  const int hit=Hit(r.x+r.w/2,r.y+r.h/2);
  Check(hit<30||hit>=38,"hidden favorite cannot receive a mouse click");
 }
 const auto slots=favorites;
 category=4;EditFavorite(30);EditFavorite(0);
 Check(favorites==slots&&favoriteStrings==savedConfig,"classic right click cannot change hidden favorites");
 for(int key:std::string_view("fgzxcv"))press(key);
 Check(visible&&commands.empty(),"classic does not route other hidden favorites");
 begin(7500);finish(7500);
 Check(press('s',false)&&press('d',false)&&!press('s',true,true)&&visible&&commands.empty(),
       "key-up and the post callback never submit a purchase");
 for(int key:{'s','d','S','D'}){
  begin(7500);finish(7500);
  const bool health=key=='s'||key=='S';
  if(!health)Select(3);
  const auto previous=upgradeRequests;
  const auto sound=healSounds;
  const auto before=favorites;
  Check(press(key)&&!visible&&upgradeRequests==previous+1&&healSounds==sound+1,
        "one key-down buys one level and closes from the root or weapon page");
  Check(!press(key)&&!press(key,false)&&!press(key,true,true)&&!press(health?'d':'s'),
        "closed shop leaves repeated input, release and movement bindings to the game");
  Check(commands==std::vector<std::string>{health?"hup 7\n":"dmgup 7\n"}&&favorites==before,
        "upgrade consumes only the current quote even with overlapping favorites");
 }
 begin(3000);finish(3000);
 testMoney={2999,0,true};
 press('s');press('d');
 Check(visible&&commands.empty(),"a wallet change before the next frame disables both shortcuts");
 testMoney={};classicTest=scenario::classic::Levels{41,1};
 begin(3000);finish(3000);press('s');
 Check(visible&&commands.empty()&&press('d')&&commands==std::vector<std::string>{"dmgup 7\n"},
       "max health never spills into favorites and attack remains independent");
 classicTest=scenario::classic::Levels{1,41};
 begin(3000);finish(3000);press('d');
 Check(visible&&commands.empty()&&press('s')&&commands==std::vector<std::string>{"hup 7\n"},
       "max attack never spills into favorites and health remains independent");
 begin(7500);finish(7500);
 buyFixtureFocused=false;press('s');buyFixtureFocused=true;press('s');
 Check(inputSuspended&&visible&&commands.empty(),"loss of focus suppresses queued upgrade keys");
 BuyMenuFrame();
 view.health=0;press('s');view.health=100;
 view.spectator=1;press('s');view.spectator=0;
 engine.Con_IsVisible=[](){return 1;};press('s');engine.Con_IsVisible=[](){return 0;};
 Check(commands.empty(),"death, spectating and the console block upgrade presses before HUD_Frame");
 BuyMenuLeaveZone();
 Check(!press('s')&&!press('d')&&commands.empty(),"leaving the buy zone restores native keys");
 begin(7500);finish(7500);
 Refresh();commands.clear();press('s');Deliver(Kind::End,0,Result::Available,7);
 Check(visible&&commands.empty()&&!catalogReady,"refresh discards old shortcuts and late catalog end");
 Deliver(Kind::Begin,0,Result::Available,8,7500,3000);finish(7500);press('s');
 Check(commands==std::vector<std::string>{"hup 8\n"},"reopening uses the new request id");
 classicTest.reset();
 for(int key:{'s','d'}){
  Fresh();favorites[0]=22;favorites[1]=16;paint();
  Check(count(L"S")==1&&count(L"D")==1&&!count(L"升级(S)")&&!count(L"升级(D)"),"modern favorites return on mode switch");
  Check(press(key)&&!visible&&commands==std::vector<std::string>{key=='s'?"csol_buy 7 22\n":"csol_buy 7 16\n"},
        "modern S and D retain their saved weapon commands");
 }
 favorites=saved;
 Check(favoriteStrings==savedConfig,"switching modes preserves the saved favorite configuration");
 Fresh();
}
void QuickShopTests(){
 ResetBuyMenu();time=0;commands.clear();view.health=100;view.spectator=0;
 Deliver(Kind::Capability,legacyOnly?16:ArsenalPresentationRevision,Result::Available,ShopQuoteVersion);
 const auto before=std::tuple{reads,uploads,clears,deactivates};
 resource_refresh_detail::readsAllowed=false;
 BuyMenuFrame();
 Check(!loaded && before==std::tuple{reads,uploads,clears,deactivates},"cold preparation waits for resource refresh");
 resource_refresh_detail::readsAllowed=true;
 BuyMenuFrame();
 Check(loaded && !visible && std::get<2>(before)==clears && std::get<3>(before)==deactivates &&
       commands.empty(),"sign-on prepares menu assets without input or a purchase");
 const auto ready=std::pair{reads,uploads};
 classicTest=scenario::classic::Levels{1,2};
 auto admit=[](int token){Deliver(Kind::Begin,0,Result::Available,token,7500,3000);};
 Open();Check(!visible && awaitingShop && commands==std::vector<std::string>{"csol_weapon_shop 1\n"},
              "B requests one authorised catalog");
 Open();admit(1);
 Check(!visible && !awaitingShop,"double B cancels a late admission");
 Open();BuyMenuLeaveZone();admit(2);
 Check(!visible,"leaving before Begin rejects the pending B");
 Open();Cancel();admit(3);
 Check(!visible,"cancel before Begin releases the admission");
 Open();Deliver(Kind::Result,0,Result::Unavailable,4);admit(4);
 Check(!visible && !awaitingShop,"denied request cannot open");
 Open();time=6;admit(5);
 Check(!visible,"expired admission cannot capture movement");
 Open();view.health=0;admit(6);view.health=100;
 Check(!visible,"an admission received while dead cannot capture movement");
 Open();admit(6);Check(!visible && awaitingShop,"stale reply cannot cancel a newer B");
 const auto count=commands.size();
 admit(7);
 Check(visible && !catalogReady && ClassicShop() && commands.size()==count && ready==std::pair{reads,uploads},
       "the admission frame has S/D, no second request and no reads or uploads");
 OfferGroup group{{
  {Kind::Item,7,22,3100,7500,Result::Available,2},
  {Kind::Item,7,16,0,7500,Result::Unavailable,2},
  {Kind::Item,7,2001,65535,7500,Result::Available,2}}};
 BuyBytes bytes;
 Check(EncodeOfferGroup(group,bytes),"three independent item quotes in one frame");
 auto invalid=bytes;invalid[12]=invalid[13]=0;
 Check(!Receive(Message,int(invalid.size()),invalid.data()) && offers.empty(),"reject a malformed group without exposing its prefix");
 Check(Receive(Message,int(bytes.size()),bytes.data()) && offers.size()==3 && offers.at(22).price==3100 &&
       offers.at(16).result==Result::Unavailable && offers.at(2001).price==65535 && balance==7500,
       "grouped availability and price preserve the admitted wallet");
 group.back().price=65536;
 BuyBytes extra;
 Check(!EncodeOfferGroup(group,extra),"unrepresentable prices must use the full width item message");
 Purchase(*Find(22));Check(visible && commands.size()==count,"no gun before End");
 Key('d',true);
 Check(!visible && commands.size()==count+1 && commands.back()=="dmgup 7\n","an early D works before End");
 Deliver(Kind::End,0,Result::Available,7);
 Check(!visible && !catalogReady,"discard the retired catalog");
 Open();admit(8);Receive(Message,int(bytes.size()),bytes.data());
 Check(offers.empty() && visible,"stale groups do not mix with a new request");
 time+=6;Key('s',true);Check(visible && !ClassicShop(),"an unfinished expired catalog cannot spend");
 Close();classicTest.reset();
 Open();Deliver(Kind::Begin,0,Result::Available,9,7500,0);
 for(auto& p:group)p.request=9;
 group.back().price=100;
 Check(EncodeOfferGroup(group,bytes) && Receive(Message,int(bytes.size()),bytes.data()),"modern compact offers received");
 Deliver(Kind::End,0,Result::Available,9,7500,0);
 Purchase(*Find(22));
 Check(!visible && commands.back()=="csol_buy 9 22\n","modern gun still buys against a complete catalog");
 ResetBuyMenu();commands.clear();Deliver(Kind::Capability,16,Result::Available,0);Open();
 Check(!awaitingShop && !visible && commands==std::vector<std::string>{"csol_weapon_shop\n"},"old server retains VGUI gate");
 ResetBuyMenu();Check(Load(),"restore legacy layout after compatibility check");Fresh();
}
void NativeControls(){
 using namespace buy_native;
 Host host;Gui gui(host);Keys keys;buy_native::Input nativeInput;Schemes nativeSchemes;Localize localize;vgui::SystemBoundary system;
 buy_native::Surface nativeSurface(host,gui,capture.w,capture.h);
 g_pVGui=&gui;g_pVGuiPanel=&host;g_pKeyValuesSystem=&keys;g_pVGuiInput2=&nativeInput;g_pVGuiSurface2=&nativeSurface;
 g_pVGuiSchemeManager2=&nativeSchemes;g_pVGuiSystem=&system;g_pVGuiLocalize=&localize;
 struct Cleanup {~Cleanup(){
   menuLayer.reset();detailPanel=nullptr;descriptionPanel=nullptr;searchEntry=nullptr;
   g_pVGui=nullptr;g_pVGuiPanel=nullptr;g_pKeyValuesSystem=nullptr;g_pVGuiInput2=nullptr;g_pVGuiSurface2=nullptr;
   g_pVGuiSchemeManager2=nullptr;g_pVGuiSystem=nullptr;g_pVGuiLocalize=nullptr;
 }} cleanup;
 Fresh();font=11;titleFont=12;tabFont=13;closeFont=14;category=4;Rows();Layout();
 const auto coldReads=reads,coldUploads=uploads;allocation_probe::calls=0;allocation_probe::active=true;
 PrepareDetailControls();UpdateDetail();allocation_probe::active=false;
 std::cout<<"native cold construction allocations="<<allocation_probe::calls<<" reads="<<reads-coldReads<<" uploads="<<uploads-coldUploads<<'\n';
 Check(reads==coldReads&&uploads==coldUploads,"native cold construction reuses prepared resources");
 Check(menuLayer&&detailPanel&&descriptionPanel,"construct actual native buy controls");
 Check(!detailPanel->IsVisible()&&!descriptionPanel->IsVisible(),"native detail initially hidden before any valid hover");
 int textItem=0,tableItem=0;size_t longest=0;
 for(const auto& [id,info]:presentation.weaponInfo.items){
   const auto* item = Find(id);
   if (!item || !IsDirectPurchaseItem(*item) || !InTeamList(*item, team)) continue;
   if(info.table&&!*info.table){const auto found=infoItems.find(id);if(found!=infoItems.end()&&found->second.description.size()>longest){textItem=id;longest=found->second.description.size();}}
   else if(info.table&&*info.table&&!tableItem)tableItem=id;
 }
 Check(textItem&&tableItem,"real fixture supplies both description and table weapons");
 // The buy05 resource subset's longest real text is short. Retain it as the
 // input sentence and repeat it only in this controlled overflow boundary.
 const auto originalDescription=infoItems.at(textItem).description;
 for(int i=0;i<20;++i)infoItems.at(textItem).description+=L"\n"+originalDescription;
 std::cout<<"native controlled overflow sourceChars="<<longest<<" inputChars="<<infoItems.at(textItem).description.size()<<'\n';
 category=Find(textItem)->category;rowsCategory=-2;const auto& textRows=Rows();
 const auto textRow=std::find_if(textRows.begin(),textRows.end(),[&](const auto* item){return item->id==textItem;});
 Check(textRow!=textRows.end(),"description weapon belongs to actual visible catalog");
 const auto textIndex=int(textRow-textRows.begin());page=textIndex/9;Layout();
 const auto textSlot=PixelBounds(presentation.slots[textIndex%9]);
 inputCapture.x=textSlot.x+textSlot.w/2;inputCapture.y=textSlot.y+textSlot.h/2;
 BuyMenuFrame();gui.RunFrame();
 Check(hover==textIndex%9&&detailItem==textItem,"actual cursor hit and controller hover select native description");
 Check(detailPanel->IsVisible()&&descriptionPanel->IsVisible(),"actual native description is visible for explicit text mode");
 const auto root=menuLayer->GetVPanel(),detail=detailPanel->GetVPanel(),desc=descriptionPanel->GetVPanel();
 const auto canvas=host.Named(desc,"ScrollableCanvas"),rich=host.Named(desc,"DescText"),bar=host.Named(desc,"WeaponInfoScrollBar");
 Check(canvas&&rich&&bar,"find actual SDK canvas RichText and original-style scrollbar");
 Check(host.GetParent(detail)==root&&host.GetParent(desc)==detail&&host.GetParent(canvas)==desc&&host.GetParent(rich)==canvas,"actual native detail hierarchy preserves all parents");
 Check(host.IsMouseInputEnabled(desc)&&host.IsMouseInputEnabled(bar)&&!host.IsMouseInputEnabled(canvas)&&!host.IsMouseInputEnabled(rich),"scroll owner accepts input while text canvas remains passive");
 auto* actualText=dynamic_cast<vgui::RichText*>(host.Client(rich));
 auto* actualBar=dynamic_cast<vgui::ScrollBar*>(host.Client(bar));
 Check(actualText&&actualBar,"controls are real SDK instances");
 nativeSurface.SolveTraverse(root,true);
 nativeSurface.record=true;menuLayer->PaintOverlay();nativeSurface.record=false;
 Check(nativeSurface.stack.empty()&&nativeSurface.pushes>0,"actual controls paint with balanced native panel contexts");
 Check(actualBar->GetWide()==12,"native description scrollbar retains literal original width");
 const int fullHeight=actualText->GetTall();
 Check(fullHeight>0&&host.nodes[canvas].h==fullHeight,"real RichText computed height owns canvas height");
 std::cout<<"native description item="<<textItem<<" chars="<<longest<<" contentHeight="<<fullHeight<<" viewport="<<descriptionPanel->GetTall()<<'\n';
 Check(actualBar->IsVisible()&&fullHeight>descriptionPanel->GetTall(),"real long description exposes native scrolling");
 std::array<int,4> richClip{};host.GetClipRect(rich,richClip[0],richClip[1],richClip[2],richClip[3]);
 unsigned richDraws=0;
 for(const auto& draw:nativeSurface.text)if(draw.panel==rich){++richDraws;Check(draw.clip==richClip,"actual RichText draw consumes its native ancestor clip");}
 Check(richDraws>0,"actual RichText Paint emitted text under the canvas clip");
 Check(richClip[3]-richClip[1]<=descriptionPanel->GetTall()&&richClip[3]>richClip[1],"actual long text clip remains bounded by the viewport");
 int bx,by,bw,bh;descriptionPanel->GetBounds(bx,by,bw,bh);
 descriptionPanel->Prepare({bx,by,bw,bh},originalDescription);gui.RunFrame();
 Check(!actualBar->IsVisible()&&actualText->GetTall()<bh,"actual short resource description hides native scrollbar");
 descriptionPanel->Prepare({bx,by,bw,bh},infoItems.at(textItem).description);gui.RunFrame();nativeSurface.SolveTraverse(root,true);
 auto* wheel=new KeyValues("MouseWheeled","delta",-1);descriptionPanel->OnMessage(wheel,0);wheel->deleteThis();gui.RunFrame();
 const int step=int(float(descriptionPanel->GetTall())*.1f);
 Check(actualBar->GetValue()==step&&host.nodes[canvas].y==-step,"actual wheel callback and queued slider message move canvas");
 auto* arrow=dynamic_cast<WeaponInfoArrow*>(actualBar->GetButton(1));
 Check(arrow!=nullptr,"native scrollbar owns actual original-style arrow adapter");
 Check(arrow->GetFont()==closeFont,"actual down arrow keeps selected font");
 Check(actualText->GetFgColor()==ScrollColor("richTextFg")&&actualText->GetBgColor()==ScrollColor("richTextBg")&&actualText->GetBorder()==nullptr,"actual RichText uses original resource colors and no fallback border");
 Check(actualBar->GetBgColor()==ScrollColor("barBg")&&actualBar->GetSlider()->GetFgColor()==ScrollColor("sliderFg"),"actual bar and slider apply original resource colors");
 const auto priorFocus=nativeInput.focus;arrow->SetArmed(true);arrow->OnMousePressed(vgui::MOUSE_LEFT);
 Check(inputCapture.captured==arrow->GetVPanel()&&nativeInput.focus==priorFocus,"actual arrow captures mouse without requesting focus");
 arrow->OnMouseFocusTicked();gui.RunFrame();Check(actualBar->GetValue()==2*step&&host.nodes[canvas].y==-2*step,"native arrow tick scrolls through actual SDK bar action");
 arrow->OnMouseReleased(vgui::MOUSE_LEFT);Check(inputCapture.captured==0&&!arrow->IsSelected(),"native arrow release clears capture and selection");
 arrow->SetEnabled(false);const auto captureBefore=inputCapture.captureCalls;arrow->OnMousePressed(vgui::MOUSE_LEFT);
 Check(inputCapture.captureCalls==captureBefore&&!arrow->IsSelected(),"disabled native arrow rejects capture");arrow->SetEnabled(true);
 arrow->OnMousePressed(vgui::MOUSE_RIGHT);Check(inputCapture.captureCalls==captureBefore,"native arrow ignores unconfigured mouse button");
 int sx,sy;actualBar->GetSlider()->GetPos(sx,sy);
 Check(sx==2&&sy==12&&actualBar->GetSlider()->GetWide()==12,"actual slider uses original x2 and square arrow layout");
 int first,last;actualBar->GetSlider()->GetNobPos(first,last);capture.images.clear();capture.images.reserve(64);capture.recordImages=true;
 host.PaintTraverse(actualBar->GetSlider()->GetVPanel(),true);capture.recordImages=false;
 Check(capture.images.size()==(last-first>24?3:2),"actual original-style thumb emits expected cap/body images");
 if(capture.images.size()>=2){
   const auto& topImage=capture.images.front();const auto& bottomImage=capture.images.back();
   Check(topImage.y0==first&&bottomImage.y0==last-12&&topImage.x1==actualBar->GetSlider()->GetWide()-1,"actual short thumb retains original bottom-end12 crop and one-pixel right margin");
 }
 const auto slider=actualBar->GetSlider()->GetVPanel();int ax,ay;host.GetAbsPos(slider,ax,ay);
 nativeInput.SetCursorPos(ax+1,ay+(first+last)/2);nativeInput.left=true;
 auto* press=new KeyValues("MousePressed","code",int(vgui::MOUSE_LEFT));host.Client(slider)->OnMessage(press,0);press->deleteThis();
 Check(nativeInput.capture==slider,"actual SDK slider press captures native input");
 auto* move=new KeyValues("OnCursorMoved","x",1,"y",actualBar->GetSlider()->GetTall()+100);host.Client(slider)->OnMessage(move,0);move->deleteThis();gui.RunFrame();
 int minimum,maximum;actualBar->GetRange(minimum,maximum);
 Check(actualBar->GetValue()==maximum-actualBar->GetRangeWindow()&&host.nodes[canvas].y==-actualBar->GetValue(),"actual SDK thumb drag clamps at bottom and updates canvas");
 auto* release=new KeyValues("MouseReleased","code",int(vgui::MOUSE_LEFT));host.Client(slider)->OnMessage(release,0);release->deleteThis();nativeInput.left=false;
 Check(nativeInput.capture==0,"actual SDK slider release frees native capture");
 actualBar->SetValue(step);gui.RunFrame();
 actualBar->GetSlider()->GetNobPos(first,last);
 nativeInput.SetCursorPos(ax+1,ay+(first+last)/2);nativeInput.left=true;
 actualBar->GetSlider()->OnMousePressed(vgui::MOUSE_LEFT);
 Check(nativeInput.capture==slider,"native slider is captured before focus loss");
 arrow->SetArmed(true);arrow->OnMousePressed(vgui::MOUSE_LEFT);
 buyFixtureFocused=false;LoseFocus(WM_KILLFOCUS);BuyMenuFrame();
 Check(menuLayer->IsVisible()&&!menuLayer->IsMouseInputEnabled()&&inputCapture.captured==0&&nativeInput.capture==0&&!arrow->IsSelected(),
       "focus loss preserves painted controls and releases native thumb and arrow input");
 const auto scrolled=actualBar->GetValue();
 actualBar->GetSlider()->OnCursorMoved(1,actualBar->GetSlider()->GetTall()+100);
 arrow->OnMouseFocusTicked();gui.RunFrame();
 Check(actualBar->GetValue()==scrolled,"cancelled native drag and arrow cannot scroll after focus loss");
 nativeInput.left=false;buyFixtureFocused=true;BuyMenuFrame();
 Check(menuLayer->IsMouseInputEnabled(),"focused menu restores native pointer routing");
 hover=-1;detailItem=tableItem;UpdateDetail();Check(!descriptionPanel->IsVisible(),"table mode hides description scroller");
 detailItem=textItem;UpdateDetail();const auto kept=detailItem;hover=-1;UpdateDetail();Check(detailItem==kept&&descriptionPanel->IsVisible(),"hover exit retains the last valid description");
 const auto readBefore=reads,uploadBefore=uploads;
 nativeSurface.SolveTraverse(root,true);menuLayer->PaintOverlay();gui.RunFrame();
 allocation_probe::calls=0;allocation_probe::active=true;
 for(int i=0;i<50;++i){UpdateDetail();menuLayer->PaintOverlay();}
 allocation_probe::active=false;
 std::cout<<"native detail paint50 allocations="<<allocation_probe::calls<<" reads="<<reads-readBefore<<" uploads="<<uploads-uploadBefore<<'\n';
 Check(reads==readBefore&&uploads==uploadBefore,"stable actual native detail reads and uploads stay zero");
 Check(allocation_probe::calls==0,"stable actual native detail performs no global C++ new");
 inputCapture.x=inputCapture.y=-100;BuyMenuFrame();Paint();gui.RunFrame();
 allocation_probe::calls=0;allocation_probe::active=true;
 for(int i=0;i<50;++i){BuyMenuFrame();Paint();}
 allocation_probe::active=false;
 std::cout<<"native full frame+paint50 allocations="<<allocation_probe::calls<<" reads="<<reads-readBefore<<" uploads="<<uploads-uploadBefore<<'\n';
 Check(allocation_probe::calls==0&&reads==readBefore&&uploads==uploadBefore,"stable full actual controller and native paint allocate/read/upload nothing");
 const int oldWidth=descriptionPanel->GetWide();capture.w=1920;capture.h=1080;Layout();UpdateDetail();gui.RunFrame();
 Check(descriptionPanel->GetWide()>oldWidth&&detailLayoutW==1920&&detailLayoutH==1080,"resolution change reflows actual description controls");
 font=15;UpdateDetail();gui.RunFrame();Check(detailLayoutFont==15,"font change invalidates actual description layout");
 Close(false);Check(!menuLayer->IsVisible(),"close hides actual native control root");
 menuLayer.reset();detailPanel=nullptr;descriptionPanel=nullptr;gui.RunFrame();Check(host.nodes.size()==1,"actual SDK hierarchy retires all descendants");
 capture.w=1280;capture.h=720;
 infoItems.at(textItem).description=originalDescription;
}
void SearchFocus(){
 using namespace buy_native;
 Host host;Gui gui(host);Keys keys;buy_native::Input nativeInput;Schemes nativeSchemes;Localize localize;vgui::SystemBoundary system;
 buy_native::Surface nativeSurface(host,gui,capture.w,capture.h);
 g_pVGui=&gui;g_pVGuiPanel=&host;g_pKeyValuesSystem=&keys;g_pVGuiInput2=&nativeInput;g_pVGuiSurface2=&nativeSurface;
 g_pVGuiSchemeManager2=&nativeSchemes;g_pVGuiSystem=&system;g_pVGuiLocalize=&localize;
 std::unique_ptr<vgui::EditablePanel> embedded;
 struct Cleanup {std::unique_ptr<vgui::EditablePanel>& embedded;~Cleanup(){
   menuLayer.reset();detailPanel=nullptr;descriptionPanel=nullptr;searchEntry=nullptr;capture.embedded=1;
   embedded.reset();
   g_pVGui=nullptr;g_pVGuiPanel=nullptr;g_pKeyValuesSystem=nullptr;g_pVGuiInput2=nullptr;g_pVGuiSurface2=nullptr;
   g_pVGuiSchemeManager2=nullptr;g_pVGuiSystem=nullptr;g_pVGuiLocalize=nullptr;
 }} cleanup{embedded};
 // Controlled root boundary, not a claim about the actual hw embedded root.
 // Both ancestors and the TextEntry execute linked SDK navigation/message code.
 embedded=std::make_unique<vgui::EditablePanel>(nullptr,"SearchFixtureRoot");
 embedded->SetBounds(0,0,capture.w,capture.h);embedded->SetVisible(true);
 capture.embedded=nativeSurface.embedded=embedded->GetVPanel();
 nativeInput.keyHost=&host;nativeInput.keyRoot=embedded->GetVPanel();
 Fresh();visible=false;inputCapture.left=inputCapture.right=false;inputCapture.x=inputCapture.y=-100;
 OpenMenu(false);gui.RunFrame();Offers();
 Check(visible&&searchEntry&&menuLayer,"production open constructs actual TextEntry under menu layer");
 Check(searchEntry&&searchEntry->GetVParent()==menuLayer->GetVPanel(),"actual search entry retains production native parent");
 Check(searchEntry&&!searchEntry->IsKeyBoardInputEnabled(),"opening and reparenting cannot start an edit");
 if(!searchEntry||!menuLayer){menuLayer.reset();embedded.reset();return;}
 auto message=[&](const char* name,const char* field,int value){
   const auto target=nativeInput.GetFocus();
   if(!target)return false;
   auto* data=new KeyValues(name,field,value);host.SendMessage(target,data,0);data->deleteThis();gui.RunFrame();return true;
 };
 Click(40);gui.RunFrame();
 Check(nativeInput.GetFocus()==searchEntry->GetVPanel()&&searchEntry->HasFocus(),"real RequestFocus traverses SDK navigation to actual search entry");
 const auto commandsBefore=commands.size();
 int down=1,key='r';const char* binding="rebuy";int consumed=0;VGUI2Extension_CallbackContext context{};context.pPluginReturnValue=&consumed;
 overlay.Key_Event(down,key,binding,&context);
 Check(visible&&commands.size()==commandsBefore&&context.Result!=VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS,"focused search lets native text path receive R without buying");
 Check(message("KeyTyped","unichar",'b')&&message("KeyTyped","unichar",'r')&&message("KeyTyped","unichar",0x6b66),"dispatch text only through real SDK-selected key focus");
 wchar_t text[49]{};searchEntry->GetText(text,sizeof(text));
 Check(std::wstring_view(text)==L"br\u6b66","actual TextEntry edits ASCII and Unicode via SDK KeyTyped map");
 Check(message("KeyCodeTyped","code",int(vgui::KEY_BACKSPACE)),"SDK key focus receives backspace edit");
 searchEntry->GetText(text,sizeof(text));Check(std::wstring_view(text)==L"br","actual TextEntry backspace edits its buffer");
 BuyMenuFrame();Check(query==L"br","production frame consumes actual SDK-edited search text");
 buyFixtureFocused=false;LoseFocus(WM_ACTIVATEAPP);gui.RunFrame();
 searchEntry->GetText(text,sizeof(text));
 Check(searchEntry->IsVisible()&&std::wstring_view(text)==L"br"&&query==L"br"&&!searchEntry->IsKeyBoardInputEnabled(),
       "focus loss preserves native search and releases editing focus");
 buyFixtureFocused=true;BuyMenuFrame();Click(40);gui.RunFrame();
 Check(searchEntry->HasFocus()&&query==L"br","native search can resume editing the same query");
 Click(team==1?21:20);gui.RunFrame();
 Check(!searchEntry->IsKeyBoardInputEnabled(),"clicking team tab disables native search keyboard input");
 Check(!searchEntry->HasFocus()&&nativeInput.GetFocus()!=searchEntry->GetVPanel(),"clicking team tab retires SDK search focus through its actual parent");
 const auto afterTab=commands.size();context={};context.pPluginReturnValue=&consumed;down=1;key='r';binding="rebuy";
 overlay.Key_Event(down,key,binding,&context);
 Check(!visible&&commands.size()==afterTab+1&&commands.back()=="rebuy_in\n","R resumes menu rebuy after leaving search focus");
 Check(context.Result==VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS,"menu consumes resumed shortcut instead of leaking native binding");
 for(const int shortcut:{'b','1'}){
   Close(false);OpenMenu(false);gui.RunFrame();Offers();Click(40);gui.RunFrame();
   Check(searchEntry->HasFocus(),"reopened actual search receives SDK focus again");
   const auto beforeShortcut=commands.size();context={};context.pPluginReturnValue=&consumed;down=1;key=shortcut;binding=shortcut=='b'?"buy":"slot1";
   overlay.Key_Event(down,key,binding,&context);
   Check(visible&&category==-1&&commands.size()==beforeShortcut&&context.Result!=VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS,"B and number bindings remain text while actual search is focused");
   Click(team==1?21:20);gui.RunFrame();
   Check(!searchEntry->HasFocus()&&!searchEntry->IsKeyBoardInputEnabled(),"reopened search leaves SDK focus after tab click");
   context={};context.pPluginReturnValue=&consumed;overlay.Key_Event(down,key,binding,&context);
   Check(shortcut=='b'?!visible:(visible&&category==1),"B closes and number opens category after leaving actual search focus");
   Check(context.Result==VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS,"resumed B and number shortcuts stay inside menu input owner");
 }
 classicTest=scenario::classic::Levels{1,1};
 const auto openClassic=[&]{
  Close(false);OpenMenu(false);gui.RunFrame();
  Deliver(Kind::Begin,0,Result::Available,-1,7500,3000);Deliver(Kind::End,0,Result::Available,-1,7500,0);
  // No engine font service in this fixture. Use the same viewport conversion
  // as Layout with a fixed title extent for the actual pointer hit test.
  searchPixels=menu::BuySearch(menuViewport,menuRoot,84,15,presentation.controlScale);
  const auto box=SearchBounds().search;
  searchEntry->SetBounds(box.x-menuRoot.x,box.y-menuRoot.y,box.w,box.h);
  inputCapture.x=box.x+box.w/2;inputCapture.y=box.y+box.h/2;
  Check(Hit(inputCapture.x,inputCapture.y)==40,"target the visible search field");
 };
 openClassic();
 const auto rootFocus=nativeInput.keyRoot;
 nativeInput.keyRoot=0;nativeInput.focus=0;
 const auto editing=commands.size();
 Key(241,true);Key('s',true);Key('s',false);
 Check(visible&&commands.size()==editing,"press inside search protects keys before mouse release");
 Key(241,false);gui.RunFrame();
 Check(searchEntry->IsKeyBoardInputEnabled()&&!searchEntry->HasFocus(),"root delivery may lag a real focus request");
 const auto pending=commands.size();
 Key('d',true);Key('d',false);Key('r',true);Key('1',true);
 Check(visible&&category==-1&&commands.size()==pending,"delayed search focus swallows menu bindings without spending");
 openClassic();
 inputCapture.left=true;BuyMenuFrame();inputCapture.left=false;BuyMenuFrame();gui.RunFrame();
 Check(searchEntry->IsKeyBoardInputEnabled()&&!searchEntry->HasFocus(),"polled press and release request search focus");
 inputCapture.x=inputCapture.y=-100;inputCapture.left=true;BuyMenuFrame();inputCapture.left=false;BuyMenuFrame();gui.RunFrame();
 Check(!searchEntry->IsKeyBoardInputEnabled(),"clicking outside controls retires a pending edit");
 Key('s',true);
 Check(!visible&&commands.back()=="hup "+std::to_string(request)+"\n","S resumes after leaving the search field");
 nativeInput.keyRoot=rootFocus;
 openClassic();
 Check(!searchEntry->IsKeyBoardInputEnabled(),"reopening clears search ownership after upgrade");
 Key(241,true);Key(241,false);gui.RunFrame();
 const auto beforeSearch=commands.size();
 for(int letter:{'s','d'}){
  context={};context.pPluginReturnValue=&consumed;down=1;key=letter;binding=letter=='s'?"+back":"+moveright";
  overlay.Key_Event(down,key,binding,&context);
  Check(context.Result!=VGUI2Extension_Result::SUPERCEDE_SKIP_PLUGINS&&message("KeyTyped","unichar",letter),
        "classic shortcuts remain text in the SDK search box");
 }
 BuyMenuFrame();
 Check(visible&&query==L"sd"&&commands.size()==beforeSearch,"typing sd never buys a level or a weapon");
 Click(team==1?21:20);gui.RunFrame();Key('d',true);
 Check(!visible&&commands.size()==beforeSearch+1&&commands.back()=="dmgup "+std::to_string(request)+"\n",
       "D upgrades only after focus leaves the text entry");
 classicTest.reset();
 OpenMenu(false);gui.RunFrame();Offers();
 favorites[0]=22;favorites[1]=16;
 const auto beforeFavorite=commands.size();
 nativeInput.keyRoot=0;nativeInput.focus=0;
 Click(40);gui.RunFrame();
 Key('s',true);Key('d',true);
 Check(visible&&commands.size()==beforeFavorite,"delayed search focus cannot purchase modern favorites");
 nativeInput.keyRoot=rootFocus;
 inputCapture.x=inputCapture.y=-100;
 Key(241,true);Key(241,false);gui.RunFrame();Key('d',true);
 Check(!visible&&commands.size()==beforeFavorite+1&&commands.back()=="csol_buy "+std::to_string(request)+" 16\n",
       "modern favorite D resumes after a blank click via the event path");
 Close(false);
 Check(!menuLayer->IsVisible()&&!searchEntry->IsVisible()&&!searchEntry->IsKeyBoardInputEnabled(),"close hides actual search and retires keyboard input");
 menuLayer.reset();detailPanel=nullptr;descriptionPanel=nullptr;searchEntry=nullptr;gui.RunFrame();embedded.reset();gui.RunFrame();
 Check(host.nodes.size()<=1,"search focus hierarchy releases all actual SDK descendants");
 std::cout<<"search focus boundary=actual SDK EditablePanel root and TextEntry; controlled input delivery; no live hw root or IME claim\n";
}
}
namespace csol::client {
metahook_api_t* api{};cl_enginefunc_t engine{};cl_exportfuncs_t downstream{};ref_params_t view{};
std::vector<std::byte> ReadResource(const char* path){++fixture::reads;std::ifstream in(fixture::ResourcePath(path),std::ios::binary);if(!in)throw std::runtime_error(std::string("missing fixture resource ")+path);std::vector<char> raw((std::istreambuf_iterator<char>(in)),{});std::vector<std::byte> bytes(raw.size());std::memcpy(bytes.data(),raw.data(),raw.size());return bytes;}
std::optional<scenario::classic::Levels> ClassicUpgrades(){return fixture::classicTest;}
hud_style::Money HudStyleMoneyState(){return fixture::testMoney;}
void SynchronizeSession(){++fixture::syncs;}void ClearNativeWeaponSelection(){}
const goldcraft::csol_resources::Api& ResourceRefreshApi(){static goldcraft::csol_resources::Api value{};return value;}
bool ResourceFontIsTracked(void** owner){return owner==&privateFont;}
void* RegisterResourceFont(void*&,const char*,const char*,std::span<const std::byte>,unsigned long*){return nullptr;}
}
int main(int argc,char** argv){
 if(argc!=2 && argc!=3)return 2;
 fixture::resources=argv[1];
 if(argc==3){
  if(std::string_view(argv[2])=="--legacy-only")fixture::legacyOnly=true;
  else fixture::resourceOverlay=argv[2];
 }
 fixture::Setup();
 try{fixture::Check(csol::client::Load(),"complete actual client loads real buy resource and TGA codec");fixture::Check(csol::client::presentation.normalizedLayout,"normalized schema parsed");fixture::EquipmentCatalogTests();fixture::MachinegunCatalogTests();fixture::MeleeCatalogTests();fixture::QuoteLifecycle();fixture::DirectPurchaseFilter();fixture::GradeRows();fixture::WarehouseTests();fixture::StateTests();fixture::WindowFocusTests();fixture::RebuyTests();fixture::RefreshTests();fixture::HotPath();fixture::ClassicShopTests();fixture::ClassicShortcutTests();fixture::QuickShopTests();fixture::NativeControls();fixture::SearchFocus();}
 catch(const std::exception& e){++fixture::failures;std::cerr<<"EXCEPTION "<<e.what()<<'\n';}
 csol::client::extension=nullptr;csol::client::ResetBuyMenu();std::cout<<"checks="<<fixture::checks<<" failures="<<fixture::failures<<'\n';return fixture::failures?1:0;
}
