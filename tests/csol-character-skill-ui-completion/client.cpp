// SPDX-License-Identifier: GPL-3.0-or-later
// Compile the real message consumers separately; only engine/VGUI edges are fixtures.
#include "../../native/csol/client/runtime.hpp"
#include "../../native/csol/client/scenario/core/scenario_abilities.hpp"
#include "../../native/csol/client/character_skill_display.hpp"
#include "../../native/csol/client/user_message_chain.hpp"
#include "../../native/csol/character_skill_gate.hpp"
#include "../../native/csol/scenario/core/scenario_abilities.hpp"
#include "../../native/csol/scenario/core/buy_zone_hint.hpp"
#include "../csol-wall-status/surface_stub.hpp"
#include <IVGUI2Extension.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <source_location>
#include <sstream>

int SkillCoreTests();
namespace test
{
int checks{},forwards{},fallbacks{},syncs{},textures{},reads{},uploads{},deletes{},pushes{},pops{},colorAlpha{},texture{};
int screenWidth=1280,screenHeight=720,fontRegistrations{},textX{},textY{};
vgui::HFont textFont{};
std::array<int,4> textColor{};
std::filesystem::path common;
float now=100,hud=1;
bool focus=true,buy{},characters{},textMenu{};
std::string pendingPath,missing;
std::map<std::string,pfnUserMsgHook> hooks;
std::map<std::string,xcommand_t> commands;
std::map<int,std::string> paths;
std::set<std::string> loaded;
std::vector<std::string> requests;
std::vector<IVGUI2Extension_BaseUICallbacks*> overlays;
struct Draw { std::string path; int alpha,left,top,right,bottom; };
std::vector<Draw> draws;
struct TextDraw { std::wstring text; vgui::HFont font; std::array<int,4> color; int x,y; };
std::vector<TextDraw> texts;
void Check(bool good,std::source_location at=std::source_location::current())
{ ++checks;if(!good)throw std::runtime_error("skill UI client line "+std::to_string(at.line())); }
void Log(const char*,...) {}
int Previous(const char*,int,void*) { ++forwards;return 73; }
void Fallback() { ++fallbacks; }
void Real(std::vector<std::uint8_t>& bytes,float value)
{ const auto bits=std::bit_cast<std::uint32_t>(value);for(unsigned i=0;i<4;++i)bytes.push_back(std::uint8_t(bits>>(i*8))); }
int Send(const char* name,std::vector<std::uint8_t> bytes)
{ return hooks.at(name)(name,int(bytes.size()),bytes.data()); }
void Replay(unsigned type,float cooldown=50,float elapsed=50)
{
    std::vector<std::uint8_t> bytes{1,std::uint8_t(type),std::uint8_t(type>>8)};
    Real(bytes,cooldown);Real(bytes,elapsed);Real(bytes,0);Send("CsoSkState",bytes);
}
void Gate(unsigned type,unsigned flags,float prepare=0,float active=0)
{
    std::vector<std::uint8_t> bytes{1,std::uint8_t(type),std::uint8_t(type>>8),std::uint8_t(flags)};
    Real(bytes,prepare);Real(bytes,active);Send("CsoSkGate",bytes);
}
void Original(unsigned op,unsigned type,float value,float duration=0)
{
    std::vector<std::uint8_t> bytes{std::uint8_t(op),std::uint8_t(type),std::uint8_t(type>>8)};
    if(op!=0x25)Real(bytes,value);Real(bytes,duration);Send("ZBSVer2",bytes);
}
void Screen(unsigned status,float duration,bool overlay=false)
{
    std::vector<std::uint8_t> bytes{std::uint8_t(overlay?0x36:0x51),std::uint8_t(status)};
    if(!overlay)bytes.push_back(std::uint8_t(status>>8));
    Real(bytes,duration);bytes.insert(bytes.end(),{255,128,64});if(overlay)bytes.push_back(32);
    Send("MPToCL",bytes);
}
void Reflect(unsigned status,float duration,unsigned alpha=200)
{
    std::vector<std::uint8_t> bytes{0x50,std::uint8_t(status)};
    Real(bytes,duration);bytes.insert(bytes.end(),{200,200,200,std::uint8_t(alpha)});
    Send("MPToCL",bytes);
}
struct Surface final:vgui::TestSurface
{
    vgui::VPANEL GetEmbeddedPanel()override{return 1;}
    void GetScreenSize(int& width,int& height)override{width=screenWidth;height=screenHeight;}
    bool HasFocus()override{return focus;}
    int CreateNewTextureID(bool)override{paths[++textures]=pendingPath;return textures;}
    bool DeleteTextureByID(int)override{++deletes;return true;}
    void DrawSetTextureRGBA(int id,const unsigned char* pixels,int width,int height,int,bool)override
    {
        ++uploads;
        const bool key=std::any_of(csol::buy_hint::Images.begin(),csol::buy_hint::Images.end(),
            [&](const char* path){return paths.at(id)==path;});
        Check(width==(key?46:77)&&height==(key?46:75));
        if(!key)Check(pixels[3]==0&&pixels[7]==127&&pixels[11]==255);
        else
        {
            bool clear{};unsigned maxAlpha{};
            for(int pixel=0;pixel<width*height;++pixel)
            {clear|=pixels[pixel*4+3]==0;maxAlpha=std::max(maxAlpha,unsigned(pixels[pixel*4+3]));}
            Check(clear&&maxAlpha==232); // The three original keys are translucent.
        }
    }
    vgui::HFont CreateFont()override{return 11;}
    bool AddGlyphSetToFont(vgui::HFont font,const char* face,int tall,int weight,int blur,int scanlines,
        int flags,int low,int high)override
    {
        ++fontRegistrations;
        Check(font==11&&std::strcmp(face,"DFYuanW9-GB")==0&&tall==14&&weight==300);
        Check(blur==0&&scanlines==0&&flags==vgui::FONTFLAG_ANTIALIAS&&low==0&&high==0xffff);
        return true;
    }
    void GetTextSize(vgui::HFont font,const wchar_t* text,int& width,int& height)override
    {Check(font==11);width=int(std::wcslen(text))*14;height=14;}
    void DrawSetTextFont(vgui::HFont font)override{textFont=font;}
    void DrawSetTextColor(int r,int g,int b,int a)override{textColor={r,g,b,a};}
    void DrawSetTextPos(int x,int y)override{textX=x;textY=y;}
    void DrawPrintText(const wchar_t* text,int count)override
    {texts.push_back({std::wstring(text,std::size_t(count)),textFont,textColor,textX,textY});}
    void DrawSetColor(int,int,int,int alpha)override{colorAlpha=alpha;}
    void DrawSetTexture(int id)override{texture=id;}
    void PushMakeCurrent(vgui::VPANEL,bool)override{++pushes;}
    void PopMakeCurrent(vgui::VPANEL)override{++pops;}
    void DrawTexturedPolygon(vgui::VGuiVertex* vertices,int count)override
    {Check(count==4);draws.push_back({paths.at(texture),colorAlpha,vertices[0].GetX(),vertices[0].GetY(),vertices[2].GetX(),vertices[2].GetY()});}
} surface;
struct Extension final:IVGUI2Extension
{
    void RegisterBaseUICallbacks(IVGUI2Extension_BaseUICallbacks* item)override{overlays.push_back(item);}
    void UnregisterBaseUICallbacks(IVGUI2Extension_BaseUICallbacks* item)override{std::erase(overlays,item);}
    void RegisterGameUICallbacks(IVGUI2Extension_GameUICallbacks*)override{}
    void RegisterGameUIOptionDialogCallbacks(IVGUI2Extension_GameUIOptionDialogCallbacks*)override{}
    void RegisterGameUITaskBarCallbacks(IVGUI2Extension_GameUITaskBarCallbacks*)override{}
    void RegisterGameUIBasePanelCallbacks(IVGUI2Extension_GameUIBasePanelCallbacks*)override{}
    void RegisterGameConsoleCallbacks(IVGUI2Extension_GameConsoleCallbacks*)override{}
    void RegisterClientVGUICallbacks(IVGUI2Extension_ClientVGUICallbacks*)override{}
    void RegisterKeyValuesCallbacks(IVGUI2Extension_KeyValuesCallbacks*)override{}
    void UnregisterGameUICallbacks(IVGUI2Extension_GameUICallbacks*)override{}
    void UnregisterGameUIOptionDialogCallbacks(IVGUI2Extension_GameUIOptionDialogCallbacks*)override{}
    void UnregisterGameUITaskBarCallbacks(IVGUI2Extension_GameUITaskBarCallbacks*)override{}
    void UnregisterGameUIBasePanelCallbacks(IVGUI2Extension_GameUIBasePanelCallbacks*)override{}
    void UnregisterGameConsoleCallbacks(IVGUI2Extension_GameConsoleCallbacks*)override{}
    void UnregisterClientVGUICallbacks(IVGUI2Extension_ClientVGUICallbacks*)override{}
    void UnregisterKeyValuesCallbacks(IVGUI2Extension_KeyValuesCallbacks*)override{}
    const char* GetBaseDirectory()const override{return "";}
    const char* GetCurrentLanguage()const override{return "schinese";}
} extension;
IBaseInterface* SurfaceFactory(const char*,int*){return &surface;}
IBaseInterface* ExtensionFactory(const char*,int*){return &extension;}
void Draw(int intermission=0)
{
    using namespace csol::client;
    draws.clear();texts.clear();DrawScenarioAbilities(now,intermission);DrawCharacterSkillDisplay(now,intermission);
    ScenarioAbilitiesFrame();CharacterSkillDisplayFrame();
    for(auto* overlay:overlays){int n{};VGUI2Extension_CallbackContext context;context.IsPost=true;overlay->Paint(n,n,n,n,&context);}
    Check(pushes==pops);
}
void Console(bool visible)
{ for(auto* overlay:overlays){VGUI2Extension_CallbackContext c;c.IsPost=!visible;if(visible)overlay->ShowConsole(&c);else overlay->HideConsole(&c);} }
void GameUI(bool visible)
{ for(auto* overlay:overlays){VGUI2Extension_CallbackContext c;c.IsPost=!visible;if(visible)overlay->ActivateGameUI(&c);else overlay->HideGameUI(&c);} }
bool ReadyDrawn()
{return std::any_of(draws.begin(),draws.end(),[](const auto& draw){return draw.path==csol::abilities::ReadyHighlight;});}
void BuyHintChecks()
{
    using namespace csol::client;
    using csol::skillgate::Manual;
    const auto* family=csol::abilities::ResourceFor(1);
    const auto skillAt=[&](int top)
    {
        const auto found=std::find_if(draws.begin(),draws.end(),
            [&](const auto& draw){return draw.path==family->key;});
        Check(found!=draws.end());Check(found->top==top&&found->left==screenWidth/2-38);
    };
    const auto keys=[&]()
    {
        std::vector<decltype(draws)::value_type> result;
        for(const auto& draw:draws)
            if(std::any_of(csol::buy_hint::Images.begin(),csol::buy_hint::Images.end(),
                [&](const char* path){return draw.path==path;}))result.push_back(draw);
        return result;
    };
    const auto normal=[&](){Check(keys().empty()&&texts.empty());skillAt(screenHeight-166);};
    const auto shown=[&]()
    {
        const auto result=keys();Check(result.size()==2&&texts.size()==2);
        // Original mode1: F2+B, fixed 330x80 parent at (W-330)/2,H-188.
        // Label is a_north at local y46, not centered in the remaining34px.
        for(unsigned i=0;i<2;++i)
        {
            const int cell=(screenWidth-330)/2+55+int(i)*110,top=screenHeight-188;
            Check(result[i].path==csol::buy_hint::Images[i+1]);
            Check(result[i].left==cell+32&&result[i].right==cell+78&&
                result[i].top==top&&result[i].bottom==top+46&&result[i].alpha==255);
            Check(texts[i].text==csol::buy_hint::Labels[i+1]&&texts[i].font==11);
            Check(texts[i].color==std::array<int,4>{213,162,71,255});
            Check(texts[i].x==cell+27&&texts[i].y==top+46);
        }
        skillAt(screenHeight-261);
    };
    now=100;ResetScenarioAbilities();Replay(1,10000,0);Gate(1,Manual);Draw();normal();
    const int before=forwards;
    Send("StatusIcon",{1,'b','u','y','z','o','n','e',0,0,160,0});Draw();
    Check(forwards==before+1);normal(); // Native buy icon alone never raises skills.
    Send("ZBSVer2",{16});Draw();shown();Check(fontRegistrations==1);
    const int afterResources=reads;
    for(const auto size:std::array<std::array<int,2>,4>{{{640,480},{800,600},{1280,720},{1920,1080}}})
    {screenWidth=size[0];screenHeight=size[1];Draw();shown();}
    Check(reads==afterResources);screenWidth=1280;screenHeight=720;
    // Reinitializing both consumers must retain the message chain and state.
    InitializeScenarioAbilities();InitializeCharacterSkillDisplay();
    const int forwarded=forwards;buy=true;Send("ZBSVer2",{17});Check(!buy);Draw();normal();Check(forwards==forwarded+1);
    now=200;Send("ZBSVer2",{16});Draw();shown();
    now=230;Draw();shown();now=230.25f;Draw();normal(); // Strictly after30s.
    now=240;Send("ZBSVer2",{16});now=269;Send("ZBSVer2",{16});
    now=270.25f;Draw();shown();now=299.25f;Draw();normal();
    now=310;Send("ZBSVer2",{16});
    const int forwardedBeforeMalformed=forwards;
    buy=true;Check(Send("ZBSVer2",{17,0})==1);Check(buy);buy=false;Draw();shown();
    Check(forwards==forwardedBeforeMalformed);
    Send("ZBSVer2",{17});Check(Send("ZBSVer2",{16,0})==1);Draw();normal();
    Send("ZBSVer2",{0x7f});Draw();normal();
    now=320;Send("ZBSVer2",{16});Draw();shown();
    for(bool* menu:{&buy,&characters,&textMenu})
    {*menu=true;Draw();normal();*menu=false;Draw();shown();}
    Console(true);Draw();Check(draws.empty()&&texts.empty());Console(false);Draw();shown();
    GameUI(true);Draw();Check(draws.empty()&&texts.empty());GameUI(false);Draw();shown();
    hud=0;Draw();Check(draws.empty()&&texts.empty());hud=1;
    Send("HideWeapon",{4});Draw();Check(draws.empty()&&texts.empty());Send("HideWeapon",{0});
    Draw(1);Check(draws.empty()&&texts.empty());Draw();shown();
    // The permission to buy is server-owned; the visible hint expires even
    // while another menu hides it and never opens a dead-player purchase path.
    buy=true;now=351;Draw();normal();buy=false;Draw();normal();
    now=360;Send("ZBSVer2",{16});Draw();shown();
    view.health=0;Draw();Check(draws.empty()&&texts.empty());view.health=100;Draw();normal();
    now=370;Send("ZBSVer2",{16});Draw();shown();
    view.spectator=1;Draw();Check(draws.empty()&&texts.empty());view.spectator=0;Draw();normal();
    for(const char* reset:{"InitHUD","ResetHUD"})
    {
        now+=10;Send("ZBSVer2",{16});Send(reset,{0});Replay(1,10000,0);Draw();normal();
        // A new life's authoritative hint can arrive before CalcRefdef HP.
        view.health=0;Send(reset,{0});Replay(1,10000,0);Send("ZBSVer2",{16});
        Draw();Check(draws.empty()&&texts.empty());view.health=100;Draw();shown();
        Send("ZBSVer2",{17});Draw();normal();
    }
    // Loss/recreation of the video resources retains a live hint. A missing
    // required image must keep the skills at their ordinary anchor until ready.
    now=420;Send("ZBSVer2",{16});Draw();shown();ScenarioAbilitiesVideoInit();
    missing=csol::buy_hint::Images[2];Draw();normal();const int failedReads=reads;
    missing.clear();now+=1;Draw();normal();Check(reads==failedReads);
    now+=5;Draw();shown();Check(reads==failedReads+1&&fontRegistrations==1);
    // F1 is not visible in mode1; losing that optional image is harmless.
    ScenarioAbilitiesVideoInit();missing=csol::buy_hint::Images[0];Draw();shown();missing.clear();
    Send("ZBSVer2",{17});Draw();normal();
    // Hint drawing does not depend on having a character ability panel.
    Gate(0,0);now=440;Send("ZBSVer2",{16});Draw();
    Check(keys().size()==2&&draws.size()==2&&texts.size()==2);
    Send("ZBSVer2",{17});Draw();Check(draws.empty()&&texts.empty());
}
void LifeOrderChecks(bool repeatedInitialization)
{
    using namespace csol::client;
    if (repeatedInitialization)
    {
        for (const char* name : {"ResetHUD","InitHUD"})
        {
            const int before=forwards;
            Check(Send(name,{0})==73 && forwards==before+1);
        }
        InitializeCharacterSkillDisplay();InitializeScenarioAbilities();
        InitializeCharacterSkillDisplay();InitializeScenarioAbilities();
        for (const char* name : {"ResetHUD","InitHUD"})
        {
            const int before=forwards;
            Check(Send(name,{0})==73 && forwards==before+1);
        }
        // Stock HUD_Init replaces these heads; extension messages persist.
        const auto before=CaptureChainedUserMessageHeads();
        hooks["ResetHUD"]=Previous;hooks["InitHUD"]=Previous;
        RefreshChainedUserMessageHeads(before);
        InitializeScenarioAbilities();InitializeCharacterSkillDisplay();
        InitializeScenarioAbilities();InitializeCharacterSkillDisplay();
        for (const char* name : {"ResetHUD","InitHUD"})
        {
            const int before=forwards;
            Check(Send(name,{0})==73 && forwards==before+1);
        }
        Check(overlays.size()==2);
    }
    // Run only the new ordering regressions with --life-order. The original
    // full suite remains available, but is not repeated for this narrow fix.
    for(unsigned status:{27u,28u,29u,30u,31u,40u,45u,49u})
    {
        now+=10;view.health=0;Send("ResetHUD",{0});Screen(status,2);
        Draw();Check(draws.empty());
        now+=.25f;view.health=100;Draw();Check(draws.size()==2);
        view.health=0;Draw();Check(draws.empty());
        Screen(status,5); // A dead life's late message cannot revive its FX.
        view.health=100;Draw();Check(draws.empty());
    }
    now+=10;view.health=0;view.spectator=1;Send("ResetHUD",{0});
    Screen(30,2);Screen(0,2,true);Reflect(46,2);Reflect(47,2,123);
    Draw();Check(draws.empty());
    now+=.25f;view.health=100;view.spectator=0;Draw();Check(draws.size()==14);
    // Packet deadlines remain authoritative while waiting for the first view.
    view.health=0;Send("ResetHUD",{0});Screen(27,.1f);Reflect(47,.1f);
    now+=.5f;Draw();view.health=100;Draw();Check(draws.empty());
    Screen(40,5);Screen(0,5,true);Reflect(46,5);Draw();Check(draws.size()==10);
    view.spectator=1;Draw();Screen(40,5);Reflect(46,5);
    view.spectator=0;Draw();Check(draws.empty());
    // InitHUD and ResetHUD both discard old effects before accepting a new life.
    Screen(27,5);Draw();Check(draws.size()==2);Send("InitHUD",{0});Draw();Check(draws.empty());
    view.health=0;Send("InitHUD",{0});Screen(40,5);Draw();
    view.health=100;now+=.25f;Draw();Check(draws.size()==2);
    Send("ResetHUD",{0});Draw();Check(draws.empty());
}
}
CreateInterfaceFn Sys_GetFactory(HINTERFACEMODULE){return test::ExtensionFactory;}
namespace csol::client
{
metahook_api_t* api{};cl_enginefunc_t engine{};ref_params_t view{};
void SynchronizeSession(){++test::syncs;}
bool BuyMenuVisible(){return test::buy;}
void BuyMenuLeaveZone(){test::buy=false;}
bool CharacterMenuVisible(){return test::characters;}
bool WeaponTextMenuVisible(){return test::textMenu;}
std::vector<std::byte> ReadResource(const char* path)
{
    ++test::reads;test::pendingPath=path;
    if(test::missing==path)throw std::runtime_error("download not available yet");
    test::loaded.insert(path);
    const bool buyResource=std::string_view(path)==buy_hint::Font||
        std::any_of(buy_hint::Images.begin(),buy_hint::Images.end(),
            [path](const char* value){return std::string_view(path)==value;});
    if(buyResource)
    {
        if(test::common.empty())throw std::runtime_error("buy-hint tests require --buy-hint <common>");
        std::ifstream file(test::common/std::filesystem::u8path(path),std::ios::binary|std::ios::ate);
        if(!file)throw std::runtime_error("missing original buy-hint resource");
        const auto length=file.tellg();if(length<=0||length>16*1024*1024)throw std::runtime_error("invalid buy resource length");
        std::vector<std::byte> bytes(static_cast<std::size_t>(length));file.seekg(0);
        if(!file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size())))throw std::runtime_error("buy resource read failed");
        return bytes;
    }
    std::vector<std::byte> bytes(18+77*75*4);bytes[2]=std::byte{2};bytes[12]=std::byte{77};
    bytes[14]=std::byte{75};bytes[16]=std::byte{32};bytes[17]=std::byte{0x28};
    bytes[18+7]=std::byte{127};bytes[18+11]=std::byte{255};return bytes;
}
}
int wmain(int argc,wchar_t** argv)
{
    using namespace test;using namespace csol::client;using namespace csol::skillgate;
    try
    {
        const bool singleInitialization=argc==2&&std::wcscmp(argv[1],L"--life-order-single-init")==0;
        const bool lifeOrder=singleInitialization||(argc==2&&std::wcscmp(argv[1],L"--life-order")==0);
        const bool buyHint=argc==3&&std::wcscmp(argv[1],L"--buy-hint")==0;
        if(buyHint)common=argv[2];
        const int core=lifeOrder||buyHint?0:SkillCoreTests();
        metahook_api_t host{};api=&host;
        host.GetEngineFactory=[]()->CreateInterfaceFn{return SurfaceFactory;};
        host.GetPluginModuleHandleByBaseFileName=[](const char*)->HINTERFACEMODULE{return reinterpret_cast<HINTERFACEMODULE>(1);};
        host.HookUserMsg=[](const char* name,pfnUserMsgHook hook)->pfnUserMsgHook
        {const auto old=hooks.contains(name)?hooks[name]:Previous;hooks[name]=hook;return old;};
        host.FindUserMsgHook=[](const char* name)->usermsg_t*
        {
            const auto found=hooks.find(name);if(found==hooks.end())return nullptr;
            static usermsg_t message;message.function=found->second;return &message;
        };
        host.HookCmd=[](const char* name,xcommand_t hook)->xcommand_t
        {const auto old=commands.contains(name)?commands[name]:Fallback;commands[name]=hook;return old;};
        engine.GetClientTime=[](){return now;};engine.pfnGetCvarFloat=[](const char*){return hud;};
        engine.Con_DPrintf=Log;engine.pfnServerCmd=[](const char* text)->int{requests.emplace_back(text);return 1;};
        hooks["StatusIcon"]=Previous;
        view.health=100;
        InitializeScenarioAbilities();InitializeCharacterSkillDisplay();
        if(!singleInitialization){InitializeScenarioAbilities();InitializeCharacterSkillDisplay();}
        Check(overlays.size()==2);
        if(buyHint)
        {
            BuyHintChecks();ShutdownCharacterSkillDisplay();ShutdownScenarioAbilities();
            Check(overlays.empty());Check(deletes==uploads);
            std::cout<<"buy-hint actual consumer checks="<<checks<<" fontRegistrations="<<fontRegistrations<<" errors=0\n";
            return 0;
        }
        if(lifeOrder)
        {
            LifeOrderChecks(!singleInitialization);
            ShutdownCharacterSkillDisplay();ShutdownScenarioAbilities();
            Check(overlays.empty());Check(deletes==uploads);
            std::cout<<"skill UI life-order checks="<<checks<<" errors=0\n";
            return 0;
        }
        Check(!TryActivateScenarioAbility());commands.at("buffclass_skill")();Check(fallbacks==1);
        Original(0x24,1,10);Draw();Check(!draws.empty()&&!TryActivateScenarioAbility());
        Replay(1,10,9.99f);Check(TryActivateScenarioAbility()&&requests.empty());
        now+=1;Check(TryActivateScenarioAbility()&&requests.size()==1);
        Check(requests.back()=="buffclass_skill\n");Check(TryActivateScenarioAbility()&&requests.size()==1);
        Original(0x24,1,10);now+=1;Check(TryActivateScenarioAbility()&&requests.size()==1);
        Gate(1,Manual);now+=100;Draw();Check(TryActivateScenarioAbility()&&requests.size()==1);
        Gate(1,Manual|Ready);
        for(bool* blocked:{&buy,&characters,&textMenu})
        {*blocked=true;Check(TryActivateScenarioAbility()&&requests.size()==1);*blocked=false;}
        focus=false;Check(TryActivateScenarioAbility()&&requests.size()==1);focus=true;
        Console(true);Check(TryActivateScenarioAbility()&&requests.size()==1);Console(false);
        GameUI(true);Check(TryActivateScenarioAbility()&&requests.size()==1);GameUI(false);
        Send("HideWeapon",{4});Check(TryActivateScenarioAbility()&&requests.size()==1);Send("HideWeapon",{0});
        Draw(1);Check(TryActivateScenarioAbility()&&requests.size()==1);Draw();
        commands.at("buffclass_skill")();Check(requests.size()==2&&fallbacks==1);
        now+=.3f;Check(TryActivateScenarioAbility()&&requests.size()==3); // A rejected/no-op request may retry.
        Gate(1,Manual|Preparing,.5f);now+=1;Check(TryActivateScenarioAbility()&&requests.size()==3);
        Gate(1,Manual|Active,0,1);now+=2;Check(TryActivateScenarioAbility()&&requests.size()==3);
        Gate(1,Manual|Active|Ready,0,5);Check(TryActivateScenarioAbility()&&requests.size()==4);
        auto count=requests.size();Gate(1,Manual|Ready|Blocked);now+=.3f;
        Check(TryActivateScenarioAbility()&&requests.size()==count+1); // Bad gate must leave the old valid one unchanged.
        Gate(1,Manual|Blocked);now+=1;Check(TryActivateScenarioAbility()&&requests.size()==count+1);
        Gate(1,Manual|Ready);view.health=0;Draw();Check(!TryActivateScenarioAbility());
        view.health=100;Replay(1);Check(!TryActivateScenarioAbility());
        Gate(1,Manual|Ready);Draw();Check(TryActivateScenarioAbility());
        Send("ResetHUD",{0});Replay(1);Check(!TryActivateScenarioAbility());Gate(1,Manual|Ready);
        Check(TryActivateScenarioAbility());Gate(0,0);Check(!TryActivateScenarioAbility());Draw();Check(draws.empty());
        // Server replay can precede the first live CalcRefdef after respawn.
        view.health=0;Send("ResetHUD",{0});Replay(1);Gate(1,Manual|Ready);Draw();
        view.health=100;now+=1;Draw();Check(TryActivateScenarioAbility());
        Send("InitHUD",{0});Replay(1);Check(TryActivateScenarioAbility());

        // The original 99% notification may finish before a long cooldown's
        // authoritative Ready. Its later edge must still show the same flash.
        ResetScenarioAbilities();now+=10;Replay(1,200,198);Gate(1,Manual);Draw();
        for(unsigned frame=0;frame<35;++frame){now+=.1f;Draw();Check(!ReadyDrawn());}
        Gate(1,Manual|Ready);now+=.1f;Draw();Check(ReadyDrawn());
        ResetScenarioAbilities();now+=10;Replay(1,200,200);Gate(1,Manual|Ready);Draw();Check(!ReadyDrawn());
        Gate(1,Manual);Replay(2);Gate(2,Manual|Ready);now+=.1f;Draw();Check(!ReadyDrawn());
        ResetScenarioAbilities();now+=10;Replay(10);Gate(10,0);Draw();
        Gate(10,Ready);now+=.1f;Draw();Check(ReadyDrawn());
        count=requests.size();Check(TryActivateScenarioAbility()&&requests.size()==count); // Passive readiness is visible, never a manual request.

        // Every original icon family goes through the actual decoder, image
        // loader, layout and VGUI consumer, including all four passive keys.
        for(unsigned type=1;type<=55;++type)
        {
            ResetScenarioAbilities();now+=10;Replay(type,50,20);
            const auto* family=csol::abilities::ResourceFor(type);
            Gate(type,family->key?Manual:0);Draw();
            Check(draws.size()==(family->key?3u:2u));
            Check(draws[0].path==family->background&&draws[0].top==599&&draws[0].bottom==629);
            Check(draws[1].path==family->icon&&draws[1].top==554&&draws[1].bottom==599);
            if(family->key)Check(draws[2].path==family->key);
            const auto before=requests.size();Check(TryActivateScenarioAbility());Check(requests.size()==before);
        }
        for(const auto* path:csol::abilities::DownloadResources)Check(loaded.contains(path));
        Check(loaded.size()==123);
        Original(0x25,9,0,2);Draw();Check(draws.back().path=="resource/hud/buffclassskill_num9.tga");
        // A later HTTP resource arrival can recover without restarting video.
        ScenarioAbilitiesVideoInit();missing="resource/hud/buffclassskill_26s3ct.tga";
        Draw();const int readBefore=reads;missing.clear();now+=1;Draw();Check(reads==readBefore);
        now+=5;Draw();Check(reads==readBefore+1);

        Gate(0,0);Draw();Check(draws.empty());
        for(unsigned status:{27u,28u,29u,30u,31u,40u,45u,49u})
        {
            now+=10;Screen(status,2);now+=.5f;Draw();Check(draws.size()==2);
            Check(draws[0].alpha==255&&draws[0].left==0&&draws[1].left==1280);
            Screen(status,-1);Draw();Check(draws.empty());
        }
        now+=10;Screen(27,4);Screen(40,4);Screen(0,4,true);now+=.25f;Draw();
        Check(draws.size()==6&&draws[4].path.find("invincible")!=std::string::npos);
        Check(draws[0].left==0&&draws[1].left==1280&&draws[2].top==720);
        Check(draws[0].alpha>=150&&draws[0].alpha<=250);
        hud=0;Draw();Check(draws.empty());hud=1;
        Send("ResetHUD",{0});Draw();Check(draws.empty());
        Screen(27,10);Screen(0,10,true);Send("InitHUD",{0});Draw();Check(draws.empty());
        Screen(40,10);view.spectator=1;Draw();view.spectator=0;Draw();Check(draws.empty());
        CharacterSkillDisplayVideoInit();missing="resource/ZBSVER2/buffclassskill_heal.tga";
        Screen(27,15);Draw();const auto before=reads;missing.clear();now+=1;Draw();Check(reads==before);
        now+=5;Draw();Check(reads==before+1&&draws.size()==2);
        now+=20;Draw();Check(draws.empty());
        // Original0x50 keeps46 and each47 hit in separate timed records.
        now=500;Reflect(46,5);now+=.5f;Reflect(47,1,123);Draw();
        Check(draws.size()==8&&draws[0].path=="resource/ZBSVER2/reflect.tga");
        Check(draws[0].alpha==250&&draws[4].path=="resource/ZBSVER2/reflect_damage.tga"&&draws[4].alpha==123);
        Check(draws[1].left==1280&&draws[2].top==720);
        Reflect(47,1,255);Draw();Check(draws.size()==12&&draws[8].alpha==255);
        Reflect(46,0);Draw();Check(draws.size()==12); // Zero duration does not cancel existing records.
        now=501.5f;Draw();Check(draws.size()==12); // Native expiration is strictly past the end.
        now+=.01f;Draw();Check(draws.size()==4);
        Screen(45,5);Draw();Check(draws.size()==6);
        Send("MPToCL",{0xCF,30,0});Draw();Check(draws.size()==4); // Native207 clears the current status, regardless of short30.
        Screen(30,5);Send("MPToCL",{0xCF,30});Draw();Check(draws.size()==6); // Truncated optional short is rejected.
        Send("MPToCL",{0xCF});Draw();Check(draws.size()==4);
        Send("ResetHUD",{0});Draw();Check(draws.empty());
        Reflect(46,5);Reflect(47,1);Send("InitHUD",{0});Draw();Check(draws.empty());
        Reflect(46,5);view.health=0;Draw();view.health=100;Draw();Check(draws.empty());
        ShutdownCharacterSkillDisplay();ShutdownScenarioAbilities();Check(overlays.empty());Check(deletes==uploads);
        std::cout<<"skill UI core checks="<<core<<" client checks="<<checks<<" errors=0\n";
        return 0;
    }
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
