// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../resource_refresh.hpp"
#include "../../user_message_chain.hpp"
#include "../../overlay_layers.hpp"
#include "../../menu_font.hpp"
#include "../../buy_menu.hpp"
#include "../../characters.hpp"
#include "scenario_map_vote.hpp"
#include "challenge_phase.hpp"
#include "../bosses/damage_meter.hpp"
#include "night_player_lights.hpp"
#include "../../weapons/weapon_inventory.hpp"
#include "../../../scenario/custom/phase_snapshot.hpp"
#include "../../../scenario/custom/horde_tips.hpp"
#include "../../../scenario/custom/tip_rotation.hpp"
#include "../../../scenario/custom/phase_art.hpp"
#include "../../../image_codec.hpp"
#include "../../../scenario/core/scenario_upgrades.hpp"
#include <VGUI/ISurface.h>
#include <IVGUI2Extension.h>
#include <algorithm>
#include <cwchar>
#include <ostream>
#include <string_view>

namespace csol::client
{
namespace
{
namespace custom=scenario::custom;
custom::PhasePresentation state;
custom::PhaseSnapshot display;
custom::PhaseHudLayout layout;
vgui::ISurface* surface{};
IVGUI2Extension* extension{};
MenuFontCache fonts;
vgui::HFont font{};
HANDLE privateFont{};
pfnUserMsgHook previous{},previousInit{},previousHide{},previousHordeHint{};
cvar_t* hudDraw{};
constexpr std::array StaticPhases{custom::Phase::Noon, custom::Phase::Dusk, custom::Phase::Dawn};
std::array<int,StaticPhases.size()> textures{};
int nightTexture{};
unsigned nightFrame{};
ULONGLONG animationStart{};
std::array<int,4> labelWidth{},labelHeight{};
std::array<wchar_t,32> timeText{};
int timeWidth{},timeHeight{},seconds=-1,screenWidth{},screenHeight{};
custom::Phase lastPhase{custom::Phase::Ended};
bool lastPreparing{},prepared{},requested{},known{},gameUI{},console{},registered{};
int hidden{};
DWORD ownerThread{};
ULONGLONG retryAfter{};
std::uint64_t accepted{},rejected{},draws{};
constexpr std::array<const wchar_t*,4> Names{L"正午",L"黄昏",L"夜晚",L"黎明"};
constexpr auto NightTips = std::to_array<std::wstring_view>({
    L"天黑了。刚才说不用买灯的，站前面。",
    L"僵尸开始上夜班了。猜猜谁不用领加班费？",
    L"再撑四分半。后面那位，别把队友当路灯。",
    L"昨晚守门的，今晚在外面敲门。",
    L"手电照路，别给僵尸拍证件照。",
    L"有影子很正常。多一个就跑。",
    L"队长说跟紧他。哪双眼睛是队长？",
    L"夜里别点名，答到的比来的多。",
    L"刚才都说单走，现在挤一盏灯。",
    L"门缝里有光。等会儿，它眨眼了。",
    L"今晚月色真美。你身后那位也这么想。",
    L"谁说不怕黑的？松开我的裤腿。",
    L"天黑请闭眼……谁真闭了？睁开！",
    L"夜宵名单上怎么有我的名字？",
    L"提灯的慢点，全队就你看得见路。",
    L"风吹的，别慌。风怎么还挠门呢？",
    L"白天我带路，晚上我认鞋。",
    L"说好轮流守夜，怎么轮了我一宿？",
    L"别回头，我替你看……咱俩换换。",
    L"这张夜景拍得好，差点成了遗照。",
    L"夜里走散了就喊，喊你全名的别应。",
    L"月亮跟着我走，后面那位也是。",
    L"手电往下挪点，我已经招了。",
    L"这条路我熟，刚才绕了三遍。",
    L"天一黑，咱队的方向感先阵亡了。",
    L"墙上两个人影，咱俩都没动吧？",
    L"太阳下班了，胆子也跟着打卡了。",
    L"谁在背后吹气？我背后是墙啊。",
    L"关灯前说句晚安就行，别真睡。",
    L"今晚的星星真亮，怎么越跑越近？",
    L"趁黑说句实话，刚才尖叫的是我。",
    L"天黑了。走最后的，别再往后让了。"
});
double tipUntil{};
unsigned tipIndex{};
double hordeUntil{};
unsigned hordeIndex{};
struct TipSize { int width{}, height{}; };
std::array<TipSize, NightTips.size()> nightSizes{};
std::array<TipSize, custom::HordeTips.size()> hordeSizes{};
struct TipTitle
{
    std::wstring_view text;
    TipSize size{};
};
TipTitle hordeTitle{L"尸潮来袭"};
TipTitle nightTitle{L"夜黑了"};
ULONGLONG artRetryAfter{};
bool PhaseVisible(){return known && custom::TimedPhase(display.phase) && nightTexture != 0;}
bool Owner(){return ownerThread&&ownerThread==GetCurrentThreadId();}
double Now(){return double(GetTickCount64())*.001;}
void Release()
{
    if(surface)for(const int texture:textures)if(texture)surface->DeleteTextureByID(texture);
    if(surface&&nightTexture)surface->DeleteTextureByID(nightTexture);
    nightTexture=0;nightFrame=0;animationStart=0;
    textures={};prepared=false;font=0;screenWidth=screenHeight=0;seconds=-1;lastPhase=custom::Phase::Ended;
    retryAfter=artRetryAfter=0;requested=false;
}
// No night atlas is needed for a horde on a server with its clock off.
// Keep font setup independent of both the atlas and its retry deadline.
void PrepareArt()
{
    if(nightTexture||GetTickCount64()<artRetryAfter)return;
    artRetryAfter=GetTickCount64()+5000;
    try
    {
        for(unsigned i=0;i<textures.size();++i)if(!textures[i])
        {
            const auto pixels=custom::MakePhaseIcon(StaticPhases[i]);
            const int texture=surface->CreateNewTextureID(true);
            if(!texture)throw std::runtime_error("cannot create challenge phase icon");
            surface->DrawSetTextureRGBA(texture,pixels.data(),custom::PhaseIconSize,custom::PhaseIconSize,1,true);
            textures[i]=texture;
        }
        if(!nightTexture)
        {
            const auto image=DecodeTGA(ReadResource(custom::NightAnimationAtlas));
            if(image.Width!=custom::NightAnimationWidth||image.Height!=custom::NightAnimationHeight)
                throw std::runtime_error("challenge night animation atlas dimensions changed");
            const int texture=surface->CreateNewTextureID(true);
            if(!texture)throw std::runtime_error("cannot create challenge night animation");
            surface->DrawSetTextureRGBA(texture,image.RGBA.data(),image.Width,image.Height,1,true);
            nightTexture=texture;
        }
    }
    catch(const std::exception& error){engine.Con_DPrintf("CSOLSupport: phase art: %s\n",error.what());}
}
void Prepare(int width,int height,bool timed)
{
    if(!surface||!ResourceReadsAllowed())return;
    const auto next=custom::PhaseLayout(width,height);
    if(!next.width)return;
    if(timed)PrepareArt();
    if(prepared&&width==screenWidth&&height==screenHeight)return;
    if(width!=screenWidth||height!=screenHeight)prepared=false;
    if(GetTickCount64()<retryAfter)return;
    retryAfter=GetTickCount64()+5000;
    try
    {
        if(!privateFont)
        {
            const auto bytes=ReadResource(upgrades::FontPath);DWORD count{};
            privateFont=RegisterResourceFont(privateFont,upgrades::FontPath,"DFYuanW9-GB",bytes,&count);
            if(!privateFont)throw std::runtime_error("cannot register challenge phase font");
        }
        fonts.InvalidateFailures();
        const auto preparedFont=fonts.Get(*surface,"DFYuanW9-GB",next.fontHeight,0,vgui::FONTFLAG_ANTIALIAS);
        if(!preparedFont)throw std::runtime_error("cannot configure challenge phase font");
        for(unsigned i=0;i<Names.size();++i)surface->GetTextSize(preparedFont,Names[i],labelWidth[i],labelHeight[i]);
        const auto measure=[&](const wchar_t* text,TipSize& size)
        {surface->GetTextSize(preparedFont,text,size.width,size.height);};
        measure(hordeTitle.text.data(), hordeTitle.size);
        measure(nightTitle.text.data(), nightTitle.size);
        for(unsigned i=0;i<nightSizes.size();++i)measure(NightTips[i].data(),nightSizes[i]);
        for(unsigned i=0;i<hordeSizes.size();++i)measure(custom::HordeTips[i].text.data(),hordeSizes[i]);
        font=preparedFont;layout=next;screenWidth=width;screenHeight=height;prepared=true;seconds=-1;retryAfter=0;
    }
    catch(const std::exception& error){engine.Con_DPrintf("CSOLSupport: challenge phase: %s\n",error.what());}
}
void Text(const wchar_t* text,int count,int x,int y)
{
    surface->DrawSetTextPos(x,y);surface->DrawPrintText(text,count);
}
void PaintPhase()
{
    auto p=layout;
    if (meter::Active())
        p.x=damage_meter::PhaseLeft(screenWidth,p.x,p.y,p.width,p.height,p.padding);
    const unsigned phase=custom::PhaseOrder(display.phase);
    const bool night=display.phase==custom::Phase::Night;
    surface->DrawSetColor(13,19,28,205);surface->DrawFilledRect(p.x,p.y,p.x+p.width,p.y+p.height);
    surface->DrawSetColor(255,255,255,255);
    surface->DrawSetTexture(night ? nightTexture : textures[display.phase==custom::Phase::Dawn ? 2 : phase]);
    const int iconX=p.x+p.padding/2,iconY=p.y+(p.height-p.icon)/2;
    if(night)
    {
        const unsigned col=nightFrame%custom::NightAnimationColumns,row=nightFrame/custom::NightAnimationColumns;
        const float u0=(col*custom::PhaseIconSize+.5f)/custom::NightAnimationWidth;
        const float v0=(row*custom::PhaseIconSize+.5f)/custom::NightAnimationHeight;
        const float u1=((col+1)*custom::PhaseIconSize-.5f)/custom::NightAnimationWidth;
        const float v1=((row+1)*custom::PhaseIconSize-.5f)/custom::NightAnimationHeight;
        vgui::VGuiVertex vertices[]{{iconX,iconY,u0,v0},{iconX+p.icon,iconY,u1,v0},
            {iconX+p.icon,iconY+p.icon,u1,v1},{iconX,iconY+p.icon,u0,v1}};
        surface->DrawTexturedPolygon(vertices,4);
    }
    else surface->DrawTexturedRect(iconX,iconY,iconX+p.icon,iconY+p.icon);
    surface->DrawSetTextFont(font);surface->DrawSetTextColor(239,244,251,255);
    const int textX=iconX+p.icon+p.padding/2;
    Text(Names[phase],2,textX,p.y+p.height/2-labelHeight[phase]);
    surface->DrawSetTextColor(169,188,207,255);
    Text(timeText.data(),int(std::wcslen(timeText.data())),textX,p.y+p.height/2);
    if (night && view.health > 0 && !view.spectator &&
        (OwnsLantern() || NightFlashlightSlotAvailable()))
    {
        const std::wstring_view hint = OwnsLantern() ? L"[8] 提灯" :
            NightFlashlightHeld() ? L"[F] 开关" : L"[8] 手电筒";
        Text(hint.data(), int(hint.size()), textX + timeWidth + p.padding/2, p.y + p.height / 2);
    }
}

int PaintTip(const TipTitle& title, std::wstring_view tip, TipSize size, int y)
{
    const int padding=layout.padding;
    const int width=title.size.width+padding+size.width;
    const int height=std::max(title.size.height,size.height);
    const int x=(screenWidth-width)/2;
    if(x<padding || y+height+padding>screenHeight)return y;
    surface->DrawSetColor(13,19,28,225);
    surface->DrawFilledRect(x-padding,y-padding/2,x+width+padding,y+height+padding/2);
    surface->DrawSetTextColor(255,24,32,255);
    Text(title.text.data(),int(title.text.size()),x,y);
    surface->DrawSetTextColor(239,244,251,255);
    Text(tip.data(),int(tip.size()),x+title.size.width+padding,y);
    return y+height+2*padding;
}
void Paint()
{
    if(!requested)return;requested=false;
    const double now=Now();
    const bool timed=PhaseVisible(), horde=hordeUntil>now;
    if(!prepared||(!timed&&!horde)||gameUI||console||
        BuyMenuVisible()||CharacterMenuVisible()||ScenarioMapVoteVisible()||(hidden&4)||(hudDraw&&hudDraw->value==0))return;
    const auto root=surface->GetEmbeddedPanel();if(!root)return;
    surface->PushMakeCurrent(root,false);
    if(timed)PaintPhase();
    surface->DrawSetTextFont(font);
    int y=layout.y+layout.height+layout.padding;
    if(horde)y=PaintTip(hordeTitle, custom::HordeTips[hordeIndex].text,hordeSizes[hordeIndex],y);
    if(timed && display.phase==custom::Phase::Night && tipUntil>now)
        PaintTip(nightTitle, NightTips[tipIndex],nightSizes[tipIndex],y);
    surface->DrawFlushText();surface->PopMakeCurrent(root);++draws;
}
class Overlay final:public IVGUI2Extension_BaseUICallbacks
{
public:
    int GetAltitude()const override{return 22;}
    void Initialize(CreateInterfaceFn*,int)override{}
    void Start(cl_enginefuncs_s*,int)override
    {
        const auto factory=api?api->GetEngineFactory():nullptr;
        surface=factory?static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)):nullptr;
    }
    void Shutdown()override{ResetChallengePhase();Release();fonts.Invalidate();surface=nullptr;}
    void Key_Event(int&,int&,const char*&,VGUI2Extension_CallbackContext*)override{}
    void CallEngineSurfaceAppProc(void*&,void*&,VGUI2Extension_CallbackContext*)override{}
    void CallEngineSurfaceWndProc(void*&,unsigned int&,unsigned int&,long&,VGUI2Extension_CallbackContext*)override{}
    void Paint(int&,int&,int&,int&,VGUI2Extension_CallbackContext* context)override
    {if(context->IsPost)QueueOverlayPaint(OverlayLayer::ChallengePhase,csol::client::Paint);}
    void HideGameUI(VGUI2Extension_CallbackContext* context)override{if(context->IsPost)gameUI=false;}
    void ActivateGameUI(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)gameUI=true;}
    void HideConsole(VGUI2Extension_CallbackContext* context)override{if(context->IsPost)console=false;}
    void ShowConsole(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)console=true;}
}overlay;
int Receive(const char* name,int size,void* bytes)
{
    if(!Owner())return previous?previous(name,size,bytes):1;
    SynchronizeSession();
    const double now = Now();
    if(!bytes||size<0||!state.Receive({static_cast<const std::byte*>(bytes),std::size_t(size)},now))++rejected;
    else
    {
        ++accepted;
        if (const auto value = state.Sample(now); value && value->nightEntry)
        {
            static custom::TipRotation<NightTips.size()> rotation;
            tipIndex = rotation.Next();
            tipUntil = now + 6;
        }
        else if (value && value->phase != custom::Phase::Night) tipUntil = 0;
    }
    return previous?previous(name,size,bytes):1;
}
int HordeHint(const char* name,int size,void* bytes)
{
    if(Owner() && bytes && size>=3 && size<=192)
    {
        const std::string_view packet(static_cast<const char*>(bytes),std::size_t(size));
        if(packet.ends_with(std::string_view("\0\1\0",3)))
        {
            const auto label=packet.substr(0,packet.size()-3);
            for(unsigned i=0;i<custom::HordeTips.size();++i)
            {
                if(label!=custom::HordeTips[i].wire)continue;
                SynchronizeSession();
                const auto now=Now();
                if(i!=hordeIndex || now>=hordeUntil)
                {
                    hordeIndex=i;
                    hordeUntil=now+6;
                }
                return 1;
            }
        }
    }
    // Unrelated HudTextArgs messages, including revival, retain their owner.
    return previousHordeHint?previousHordeHint(name,size,bytes):1;
}
int Init(const char* name,int size,void* bytes)
{ResetChallengePhase();return previousInit?previousInit(name,size,bytes):1;}
int Hide(const char* name,int size,void* bytes)
{if(Owner()&&bytes&&size==1)hidden=*static_cast<unsigned char*>(bytes);return previousHide?previousHide(name,size,bytes):1;}
}
void InitializeChallengePhase()
{
    if(ownerThread&&!Owner())return;ownerThread=GetCurrentThreadId();
    // GoldSrc registration alone leaves this key absent from the connect userinfo.
    if (engine.pfnClientCmd) engine.pfnClientCmd("setinfo csol_time2 1\n");
    InstallChainedUserMessage(custom::PhaseMessage,Receive,previous);
    InstallChainedUserMessage("HudTextArgs",HordeHint,previousHordeHint);
    InstallChainedUserMessage("InitHUD",Init,previousInit);InstallChainedUserMessage("HideWeapon",Hide,previousHide);
    hudDraw=engine.pfnGetCvarPointer?engine.pfnGetCvarPointer("hud_draw"):nullptr;
    if(!extension)
    {
        const auto factory=api->GetEngineFactory();
        surface=factory?static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)):nullptr;
        const auto module=api->GetPluginModuleHandleByBaseFileName("VGUI2Extension");const auto create=module?Sys_GetFactory(module):nullptr;
        extension=create?static_cast<IVGUI2Extension*>(create(VGUI2_EXTENSION_INTERFACE_VERSION,nullptr)):nullptr;
    }
    if(extension&&surface&&!registered){extension->RegisterBaseUICallbacks(&overlay);registered=true;}
}
void ChallengePhaseFrame()
{
    if(!Owner())return;
    const auto frameTime=Now();
    const auto value=state.Sample(frameTime);known=value.has_value();
    if(value)display=*value;
    const bool timed=known&&custom::TimedPhase(display.phase);
    if(!timed && hordeUntil<=frameTime){requested=false;return;}
    int width{},height{};if(surface)surface->GetScreenSize(width,height);Prepare(width,height,timed);
    if(!prepared||!timed)return;
    const auto now=GetTickCount64();
    if(display.phase==custom::Phase::Night)
    {
        if(!animationStart)animationStart=now;
        nightFrame=custom::NightFrame(now-animationStart);
    }
    else animationStart=0;
    const int nextSeconds=int(std::ceil(display.remaining));
    if(nextSeconds==seconds&&lastPhase==display.phase&&lastPreparing==display.preparing)return;
    seconds=nextSeconds;lastPhase=display.phase;lastPreparing=display.preparing;
    if(display.preparing)std::swprintf(timeText.data(),timeText.size(),L"准备中");
    else if(display.phase==custom::Phase::Night && display.remaining==0 && !seconds)
        std::swprintf(timeText.data(),timeText.size(),L"00:00");
    else std::swprintf(timeText.data(),timeText.size(),L"%02d:%02d",seconds/60,seconds%60);
    surface->GetTextSize(font,timeText.data(),timeWidth,timeHeight);
}
void ResetChallengePhase(){if(!Owner())return;state.Reset();known=requested=false;hidden=0;seconds=-1;lastPhase=custom::Phase::Ended;animationStart=0;nightFrame=0;tipUntil=hordeUntil=0;hordeIndex=tipIndex=0;}
void ChallengePhaseVideoInit(){if(Owner())Release();}
void InvalidateChallengePhaseResources(){ChallengePhaseVideoInit();}
void DrawChallengePhase(int intermission){requested=Owner()&&!intermission&&prepared&&(PhaseVisible()||hordeUntil>Now());}
void ShutdownChallengePhase()
{
    if(!Owner())return;ResetChallengePhase();Release();
    if(extension&&registered)extension->UnregisterBaseUICallbacks(&overlay);
    if(privateFont)RemoveFontMemResourceEx(privateFont);
    fonts.Invalidate();privateFont=nullptr;surface=nullptr;extension=nullptr;registered=false;font=0;hudDraw=nullptr;gameUI=console=false;
}
void ChallengePhaseDiagnostics(std::ostream& out)
{out<<"challengePhase known="<<known<<" phase="<<unsigned(display.phase)<<" preparing="<<display.preparing
    <<" challenge="<<display.challenge<<" revision="<<display.revision<<" remaining="<<display.remaining
    <<" accepted="<<accepted<<" rejected="<<rejected<<" draws="<<draws<<'\n';}
}
