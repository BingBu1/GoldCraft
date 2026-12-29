// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../hud_style.hpp"
#include "../../overlay_layers.hpp"
#include "../../user_message_chain.hpp"
#include "scenario_upgrades.hpp"
#include "../../../scenario/core/scenario_upgrades.hpp"
#include "../../../image_codec.hpp"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <ostream>
#include <VGUI/ISurface.h>
#include <IVGUI2Extension.h>

namespace csol::client
{
namespace
{
upgrades::State state;
std::optional<scenario::classic::Levels> classicLevels;
struct LevelLabel
{
    wchar_t text[24]{};
    int length{};
    int x{}, y{};
};
std::array<LevelLabel, 5> classicLabels;
int classicTexture{}, recoveryTexture{};
float recoveryEnd{};
bool fullRecovery{};
bool classicPrepared{}, classicDirty{};
pfnUserMsgHook previousMP{};
vgui::ISurface* surface{};
IVGUI2Extension* extension{};
std::array<int,unsigned(upgrades::Image::Count)> textures{};
std::array<int,10> digits{};
vgui::HFont font{};
HANDLE privateFont{};
int digitSprite{};
bool additiveSurface{};
pfnUserMsgHook previousZBS{},previousInit{},previousReset{},previousHide{};
bool prepared{},requested{},gameUI{},console{};
int hidden{};
float frameTime{};
std::uint64_t accepted{},malformed{},sounds{};
std::uint64_t recoverySounds{}, recoveryStarts{}, recoveryDraws{};

float RealTime()
{
    // The CSO Bink owner uses VGUI system time; GetTickCount64 likewise
    // advances while a demo is paused, independently of HUD/client time.
    static const ULONGLONG started=GetTickCount64();
    return float(double(GetTickCount64()-started)/1000.0);
}
void ReleaseImages()
{
    if(surface)
    {
        if (classicTexture) surface->DeleteTextureByID(classicTexture);
        if (recoveryTexture) surface->DeleteTextureByID(recoveryTexture);
        for(auto texture:textures)if(texture)surface->DeleteTextureByID(texture);
        for(auto texture:digits)if(texture)surface->DeleteTextureByID(texture);
    }
    textures={};digits={};prepared=false;
    classicTexture=0;recoveryTexture=0;classicPrepared=false;classicDirty=true;
}
int Upload(const Image& image)
{
    const int texture=surface->CreateNewTextureID(true);
    if(texture)surface->DrawSetTextureRGBA(texture,image.RGBA.data(),image.Width,image.Height,1,true);
    return texture;
}
void PrepareRecovery(const char* path)
{
    // Both profiles ship the same image under separate download paths.
    // Try once per profile on cold preparation, independently of the level art.
    if (recoveryTexture) return;
    try
    {
        const auto image = DecodeTGA(ReadResource(path));
        if (image.Width != 128 || image.Height != 128)
            throw std::runtime_error("recovery image dimensions changed");
        recoveryTexture = Upload(image);
    }
    catch (const std::exception& error)
    { engine.Con_DPrintf("CSOLSupport: %s: %s\n", path, error.what()); }
}
void PrepareClassic()
{
    if (!classicPrepared)
    {
        classicPrepared = true;
        PrepareRecovery(scenario::classic::RecoveryTexture);
        try
        {
            const auto image = DecodeTGA(ReadResource(scenario::classic::HudBackground));
            if (image.Width != 204 || image.Height != 85)
                throw std::runtime_error("classic level panel dimensions changed");
            classicTexture = Upload(image);
        }
        catch (const std::exception& error)
        { engine.Con_DPrintf("CSOLSupport: classic levels: %s\n",error.what()); }
    }
    if (!classicDirty || !font || !classicLevels) return;
    const auto levels = *classicLevels;
    const auto label = [&](unsigned index, int x, int y, const wchar_t* format, int number = 0)
    {
        auto& line = classicLabels[index];
        line.length = std::swprintf(line.text,std::size(line.text),format,number);
        int width{}, height{};
        surface->GetTextSize(font,line.text,width,height);
        line.x = x + (index < 2 ? std::max(0,84-width)/2 : 0);
        line.y = y + (22-height)/2;
    };
    // 019DB060 reads HP.res. 019E4140 refreshes only the two level
    // labels and the attack percentage, including the independent caps.
    label(0,3,4,L"生命值");
    label(1,3,47,L"攻击力");
    label(2,98,4,levels.health == scenario::classic::Limit ? L"Level MAX" : L"Level %d",levels.health);
    label(3,98,35,levels.attack == scenario::classic::Limit ? L"Level MAX" : L"Level %d",levels.attack);
    label(4,98,60,L"%d%%",scenario::classic::AttackPercent(levels.attack));
    classicDirty = false;
}

void Prepare()
{
    if(!surface)return;
    if (classicLevels ? classicPrepared && (!classicDirty || !font) : prepared) return;
    if (!classicLevels)
    {
        prepared=true;
        PrepareRecovery(scenario::classic::ModernRecoveryTexture);
        if(!additiveSurface)digitSprite=engine.pfnSPR_Load(upgrades::DigitSpritePath);
        for(unsigned i=0;i<textures.size();++i)
        {
            try
            {
                const auto& resource=upgrades::Resources[i];
                const auto image=DecodeTGA(ReadResource(resource.path));
                if(image.Width!=resource.width||image.Height!=resource.height)
                    throw std::runtime_error("scenario upgrade image dimensions changed");
                if(i==unsigned(upgrades::Image::Digits))
                {
                    Image cell{13,18,std::vector<std::uint8_t>(13*18*4)};
                    for(unsigned digit=0;digit<10;++digit)
                    {
                        for(unsigned y=0;y<18;++y)
                            std::copy_n(image.RGBA.data()+(y*130+digit*13)*4,13*4,cell.RGBA.data()+y*13*4);
                        digits[digit]=Upload(cell);
                    }
                }
                else textures[i]=Upload(image);
            }
            catch(const std::exception& error)
            {engine.Con_DPrintf("CSOLSupport: %s: %s\n",upgrades::Resources[i].path,error.what());}
        }
    }
    if(!privateFont)
    {
        try
        {
            const auto bytes=ReadResource(upgrades::FontPath);DWORD count{};
            privateFont=AddFontMemResourceEx(const_cast<std::byte*>(bytes.data()),DWORD(bytes.size()),nullptr,&count);
        }
        catch(const std::exception& error){engine.Con_DPrintf("CSOLSupport: upgrade font: %s\n",error.what());}
    }
    if(privateFont&&!font)
    {
        font=surface->CreateFont();
        if(font&&!surface->AddGlyphSetToFont(font,"DFYuanW9-GB",20,0,0,0,vgui::FONTFLAG_ANTIALIAS,0,0xffff))font=0;
    }
    if (classicLevels) PrepareClassic();
}
void PaintRecovery(int width, int height)
{
    const int alpha = ClassicRecoveryAlpha(frameTime, recoveryEnd);
    if (!alpha || !recoveryTexture) return;
    if (fullRecovery) surface->DrawSetColor(190,224,114,alpha);
    else surface->DrawSetColor(255,251,143,alpha);
    surface->DrawSetTexture(recoveryTexture);
    ++recoveryDraws;
    // Mirror the original quarter-screen image without reversed winding.
    for (int row=0;row<2;++row)
    for (int column=0;column<2;++column)
    {
        const int x0=column ? width/2 : 0, x1=column ? width : width/2;
        const int y0=row ? height/2 : 0, y1=row ? height : height/2;
        const float u=float(column), v=float(row);
        vgui::VGuiVertex vertices[]{
            {x0,y0,u,v}, {x1,y0,1-u,v}, {x1,y1,1-u,1-v}, {x0,y1,u,1-v}};
        surface->DrawTexturedPolygon(vertices,4);
    }
}
void Paint()
{
    if(!requested)return;requested=false;
    if(!surface||gameUI||console||(hidden&4)||engine.pfnGetCvarFloat("hud_draw")==0)return;
    int width{},height{};surface->GetScreenSize(width,height);
    if (width <= 0 || height <= 0) return;
    const auto root=surface->GetEmbeddedPanel();if(!root)return;
    const bool recovery = recoveryTexture && recoveryEnd > frameTime;
    if (classicLevels)
    {
        const bool panel = classicTexture && font && !classicDirty;
        if (!panel && !recovery) return;
        surface->PushMakeCurrent(root,false);
        if (recovery) PaintRecovery(width,height);
        if (!panel) { surface->PopMakeCurrent(root); return; }
        // 019E30D1..019E30F8: physical screen coordinates.
        const auto [x,y] = ClassicPanelOrigin(width,height,HudStyleWeaponRegion());
        surface->DrawSetColor(255,255,255,255);
        surface->DrawSetTexture(classicTexture);
        surface->DrawTexturedRect(x,y,x+204,y+85);
        surface->DrawSetTextFont(font);
        surface->DrawSetTextColor(255,255,255,255);
        for (const auto& line : classicLabels)
        {
            surface->DrawSetTextPos(x+line.x,y+line.y);
            surface->DrawPrintText(line.text,line.length);
        }
        surface->DrawFlushText();
        surface->PopMakeCurrent(root);
        return;
    }
    if (!prepared) return;
    const auto frame=state.Layout(width,height,frameTime,RealTime());
    if(!frame.count && !recovery)return;
    surface->PushMakeCurrent(root,false);
    // Use the classic mode-15 four corners in modern rooms too.
    if (recovery) PaintRecovery(width,height);
    for(unsigned i=0;i<frame.count;++i)
    {
        const auto& q=frame.quads[i];
        const int texture=q.additive?digits[std::clamp(int(std::lround(q.u0*10)),0,9)]:textures[unsigned(q.image)];
        if(!texture||q.width<=0||q.height<=0)continue;
        surface->DrawSetColor(int(q.color[0]*255),int(q.color[1]*255),int(q.color[2]*255),int(q.color[3]*255));
        surface->DrawSetTexture(texture);
        if(q.additive)
        {
            if(additiveSurface)static_cast<vgui::ISurface_HL25*>(surface)->DrawTexturedRectAdd(
                int(q.x),int(q.y),int(q.x+q.width),int(q.y+q.height));
        }
        else
        {
            vgui::VGuiVertex vertices[]{
                {int(q.x),int(q.y),q.u0,q.v0},{int(q.x+q.width),int(q.y),q.u1,q.v0},
                {int(q.x+q.width),int(q.y+q.height),q.u1,q.v1},{int(q.x),int(q.y+q.height),q.u0,q.v1}};
            surface->DrawTexturedPolygon(vertices,4);
        }
    }
    if(frame.notice&&font)
    {
        wchar_t text[80];std::swprintf(text,std::size(text),L"等级提升！Level  %d",state.Total());
        int textWidth{},textHeight{};surface->GetTextSize(font,text,textWidth,textHeight);
        surface->DrawSetTextFont(font);surface->DrawSetTextColor(210,187,129,255);
        surface->DrawSetTextPos((width-textWidth)/2,frame.textY+(32-textHeight)/2);
        surface->DrawPrintText(text,int(std::wcslen(text)));surface->DrawFlushText();
    }
    surface->PopMakeCurrent(root);
    if(!additiveSurface&&digitSprite)
    {
        for(unsigned i=0;i<frame.count;++i)
        {
            const auto& q=frame.quads[i];if(!q.additive)continue;
            const int digit=std::clamp(int(std::lround(q.u0*10)),0,9);
            wrect_t rectangle{80+digit*13,93+digit*13,71,89};
            engine.pfnSPR_Set(digitSprite,int(q.color[0]*255),int(q.color[1]*255),int(q.color[2]*255));
            engine.pfnSPR_DrawAdditive(0,int(q.x),int(q.y),&rectangle);
        }
    }
}
class Overlay final:public IVGUI2Extension_BaseUICallbacks
{
public:
    int GetAltitude()const override{return 22;}
    void Initialize(CreateInterfaceFn*,int)override{}
    void Start(cl_enginefuncs_s*,int)override{}
    void Shutdown()override
    {
        ResetScenarioUpgrades();
        surface=nullptr;
        ReleaseImages();
        font=0;
    }
    void Key_Event(int&,int&,const char*&,VGUI2Extension_CallbackContext*)override{}
    void CallEngineSurfaceAppProc(void*&,void*&,VGUI2Extension_CallbackContext*)override{}
    void CallEngineSurfaceWndProc(void*&,unsigned int&,unsigned int&,long&,VGUI2Extension_CallbackContext*)override{}
    void Paint(int&,int&,int&,int&,VGUI2Extension_CallbackContext* context)override{if(context->IsPost)QueueOverlayPaint(OverlayLayer::ScenarioUpgrades,csol::client::Paint);}
    void HideGameUI(VGUI2Extension_CallbackContext* context)override{if(context->IsPost)gameUI=false;}
    void ActivateGameUI(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)gameUI=true;}
    void HideConsole(VGUI2Extension_CallbackContext* context)override{if(context->IsPost)console=false;}
    void ShowConsole(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)console=true;}
} overlay;
int ReceiveLevels(const char* name,int size,void* data)
{
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (bytes && ((size == 2 && bytes[0] == 15 && bytes[1] == 1) ||
                  (size == 3 && scenario::classic::RecoveryEvent({bytes,3}))))
    {
        SynchronizeSession();
        if (classicLevels || state.Active())
        {
            if (size == 2)
            {
                // The server sends 15/1 once per successful heal. A zero
                // cooldown cancels the last flare and has no short action.
                recoveryEnd = 0;
                if (engine.pfnPlaySoundByNameAtPitch)
                {
                    engine.pfnPlaySoundByNameAtPitch(scenario::classic::RecoverySound + sizeof("sound/") - 1,1,100);
                    ++recoverySounds;
                }
            }
            else if (engine.GetClientTime)
            {
                const float now = engine.GetClientTime();
                if (std::isfinite(now) && now >= 0)
                {
                    fullRecovery = bytes[2] != 0;
                    recoveryEnd = float(now + 0.5);
                    ++recoveryStarts;
                }
            }
            ++accepted;
            return 1;
        }
        if (size == 3) { ++malformed; return 1; }
    }
    if (bytes && size >= 2 && bytes[0] == 27 && bytes[1] == 1)
    {
        SynchronizeSession();
        const auto levels = scenario::classic::Decode({bytes,std::size_t(size)});
        if (!levels) { ++malformed; return 1; }
        if (!classicLevels || levels->health != classicLevels->health || levels->attack != classicLevels->attack)
            classicDirty = true;
        if (!classicLevels) recoveryEnd = 0;
        classicLevels = levels;
        state.Reset();
        ++accepted;
    }
    return previousMP ? previousMP(name,size,data) : 1;
}
int Receive(const char* name,int size,void* data)
{
    SynchronizeSession();
    if(!data||size<0)return previousZBS?previousZBS(name,size,data):1;
    upgrades::Message message;
    const auto result=upgrades::Decode({static_cast<const std::byte*>(data),std::size_t(size)},message);
    if(result==upgrades::ParseResult::Malformed){++malformed;return 1;}
    if(result==upgrades::ParseResult::Accepted)
    {
        ++accepted;
        if (classicLevels) { classicLevels.reset(); recoveryEnd = 0; }
        if(state.Apply(message,engine.GetClientTime(),RealTime()))
        {engine.pfnPlaySoundByNameAtPitch(upgrades::SoundPath,1,100);++sounds;}
    }
    return previousZBS?previousZBS(name,size,data):1;
}
int Init(const char* name,int size,void* data)
{ResetScenarioUpgrades();return previousInit?previousInit(name,size,data):1;}
int Reset(const char* name,int size,void* data)
{state.ClearPresentation();recoveryEnd=0;requested=false;hidden=0;return previousReset?previousReset(name,size,data):1;}
int Hide(const char* name,int size,void* data)
{if(data&&size==1)hidden=*static_cast<unsigned char*>(data);return previousHide?previousHide(name,size,data):1;}
void Install(const char* name,pfnUserMsgHook hook,pfnUserMsgHook& previous)
{
    InstallChainedUserMessage(name, hook, previous);
}
}
void InitializeScenarioUpgrades()
{
    additiveSurface=api->GetEngineType()==ENGINE_GOLDSRC_HL25;
    Install("MPToCL",ReceiveLevels,previousMP);
    Install("ZBSVer2",Receive,previousZBS);Install("InitHUD",Init,previousInit);
    Install("ResetHUD",Reset,previousReset);Install("HideWeapon",Hide,previousHide);
    if(!extension)
    {
        const auto factory=api->GetEngineFactory();
        surface=factory?static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)):nullptr;
        const auto module=api->GetPluginModuleHandleByBaseFileName("VGUI2Extension");
        const auto pluginFactory=module?Sys_GetFactory(module):nullptr;
        extension=pluginFactory?static_cast<IVGUI2Extension*>(pluginFactory(VGUI2_EXTENSION_INTERFACE_VERSION,nullptr)):nullptr;
        if(extension&&surface)extension->RegisterBaseUICallbacks(&overlay);
    }
}
void ResetScenarioUpgrades(){state.Reset();classicLevels.reset();recoveryEnd=0;classicDirty=true;hidden=0;requested=false;frameTime=0;}
std::optional<scenario::classic::Levels> ClassicUpgrades(){return classicLevels;}
int ScenarioHudLevel(){return classicLevels ? 0 : state.Active()?state.Total():-1;}
void ScenarioUpgradesFrame(){if(classicLevels||state.Active())Prepare();}
void ScenarioUpgradesVideoInit(){ReleaseImages();digitSprite=0;}
void DrawScenarioUpgrades(float time,int intermission)
{
    state.Advance(time);
    if (recoveryEnd > 0 && time >= recoveryEnd) recoveryEnd = 0;
    frameTime=time;
    requested=!intermission&&(classicLevels||state.Active());
}
void ShutdownScenarioUpgrades()
{
    ResetScenarioUpgrades();ReleaseImages();
    if(extension&&surface)extension->UnregisterBaseUICallbacks(&overlay);
    if(privateFont)RemoveFontMemResourceEx(privateFont);
    privateFont=nullptr;font=0;extension=nullptr;surface=nullptr;gameUI=console=false;
}
void ScenarioUpgradesDiagnostics(std::ostream& out)
{out<<"scenarioUpgrades active="<<state.Active()<<" total="<<state.Total()<<" exp="<<state.Experience()
    <<" notice="<<state.NoticeVisible()<<" prepared="<<prepared<<" font="<<bool(font)
    <<" classicHealth="<<(classicLevels ? classicLevels->health : 0)
    <<" classicAttack="<<(classicLevels ? classicLevels->attack : 0)<<" classicTexture="<<bool(classicTexture)<<" recoveryTexture="<<bool(recoveryTexture)
    <<" accepted="<<accepted<<" rejected="<<malformed<<" sounds="<<sounds
    <<" recoverySounds="<<recoverySounds<<" recoveryStarts="<<recoveryStarts<<" recoveryDraws="<<recoveryDraws
    <<" recoveryAlpha="<<ClassicRecoveryAlpha(frameTime,recoveryEnd)<<'\n';}
}
