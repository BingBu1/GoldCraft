// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../resource_refresh.hpp"
#include "../../user_message_chain.hpp"
#include "../../overlay_layers.hpp"
#include "../../menu_font.hpp"
#include "../../buy_menu.hpp"
#include "../../characters.hpp"
#include "../../hud_style.hpp"
#include "scenario_map_vote.hpp"
#include "stamina_hud.hpp"
#include "ammo_enchant.hpp"
#include "enchant_preview_fx.hpp"
#include "enchant_preview_gl.hpp"
#include "../bosses/damage_meter.hpp"
#include "standalone_movement_input.hpp"
#include "../../../scenario/custom/stamina_snapshot.hpp"
#include "../../../scenario/custom/action_hud_layout.hpp"
#include "../../../scenario/core/scenario_upgrades.hpp"
#include <VGUI/ISurface.h>
#include <IVGUI2Extension.h>
#include <cwchar>
#include <ostream>
#include <string_view>

namespace csol::client
{
namespace
{
namespace custom=scenario::custom;
custom::StaminaPresentation state;
custom::StaminaSnapshot display;
custom::StaminaHudLayout layout;
vgui::ISurface* surface{};
IVGUI2Extension* extension{};
MenuFontCache fonts;
vgui::HFont font{};
HANDLE privateFont{};
pfnUserMsgHook previous{},previousInit{},previousHide{};
cvar_t* hudDraw{};
DWORD ownerThread{};
ULONGLONG retryAfter{},nextSprintBindingCheck{},killTipUntil{};
std::array<wchar_t,32> killTip{};
int killTipLength{};
std::uint64_t killTipLife{};
bool KillTipVisible()
{
    return killTipLength>0 && killTipLife==display.life && GetTickCount64()<killTipUntil;
}
bool registered{},requested{},gameUI{},console{},prepared{},dirty{true};
int hidden{},width{},height{},labelLength{},fill{};
int sprintHintLength{},sprintHintInset{},lineHeight{},weaponTop{};
float styleScale{};
std::array<wchar_t,80> label{};
std::array<wchar_t,48> sprintHint{};
std::array<char,32> sprintKey{};
std::uint64_t accepted{},rejected{},draws{};
bool Owner(){return ownerThread&&ownerThread==GetCurrentThreadId();}
namespace enchant = scenario::enchant;
struct Ink { int r, g, b; };
constexpr Ink Grade[]{{}, {220,228,236}, {135,218,255}, {204,158,255}, {255,207,91}};
constexpr Ink Mint{127,242,189}, Rose{255,135,132};
constexpr const wchar_t* LevelLabel[]{L"", L"Lv.1", L"Lv.2", L"Lv.3", L"Lv.MAX"};
struct Notice { const wchar_t* text; Ink ink; };
constexpr Notice Feedback[]{
    {L"", {}},
    {L"弹药附魔已升级", Grade[2]}, {L"弹药附魔已觉醒", Grade[4]},
    {L"觉醒晶核已掉落", Grade[4]}, {L"获得纳米治疗", Mint},
    {L"鲜血契约 · 消耗生命", Rose}, {L"轮盘狂赌 · 核爆一击", Grade[4]},
    {L"获得晶核突破券", Grade[4]}, {L"血怒不死已触发", Rose},
    {L"光束已充满", Grade[2]}, {L"负面效果已解除", Mint}
};
static_assert(std::size(Feedback) == enchant::Cleanse + 1);

struct EnchantText
{
    std::array<wchar_t,32> text{};
    int length{}, pixels{}, x{}, y{};
    template<class... Args>
    void Set(const wchar_t* format, Args... args)
    {
        length = std::swprintf(text.data(), text.size(), format, args...);
        pixels = 0;
        int tall{};
        if (length > 0) surface->GetTextSize(font, text.data(), pixels, tall);
    }
    void Draw(const custom::ActionHudRect& rect, Ink ink, int alpha = 255) const
    {
        if (length <= 0) return;
        surface->DrawSetTextColor(ink.r, ink.g, ink.b, alpha);
        surface->DrawSetTextPos(rect.x + x, rect.y + y);
        surface->DrawPrintText(text.data(), length);
    }
};

bool HasEnchantCard(const EnchantHudView& v)
{
    return (v.active == 1 || v.active == 2) && enchant::ValidId(v.slot.id) &&
        v.slot.level >= 1 && v.slot.level <= 4;
}
bool HasEnchantTip(const EnchantHudView& v)
{
    return !v.observing && v.tip >= enchant::Promotion && v.tip <= enchant::Cleanse && v.tipRemaining > 0;
}
bool HasEnchantFeedback(const EnchantHudView& v)
{
    return !v.observing && (v.feedback == enchant::Blood || v.feedback == enchant::Medical) &&
        v.feedbackRemaining > 0;
}
unsigned previewFrames{};
struct EnchantPresentation
{
    EnchantHudView cached;
    EnchantText name, level, branch, badge, tip, previewName, previewTitle;
    int cardHeight{}, tipWidth{}, tipHeight{}, track{}, xp{}, badgeReserve{};
    custom::EnchantHudLayout bounds{};

    bool Active() const
    {
        return cardHeight || tipWidth || HasEnchantFeedback(cached) || cached.previewId;
    }
    bool SameCard(const EnchantHudView& v) const
    {
        return v.active == cached.active && v.observing == cached.observing &&
            v.slot.id == cached.slot.id && v.slot.level == cached.slot.level &&
            v.slot.branch == cached.slot.branch;
    }
    void PrepareCard(const EnchantHudView& v)
    {
        const auto& s = v.slot;
        const int pad = layout.padding, inner = layout.width - 2 * pad;
        const bool changed = !SameCard(v);
        // Reuse font measurements on XP ticks, fire rate and reload updates.
        if (changed)
        {
            wchar_t word[24]{};
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, enchant::Name(s.id), -1, word, std::size(word));
            name.Set(L"[%ls] %ls", v.active == 1 ? L"主" : L"副", word);
            level.Set(L"· %ls", LevelLabel[s.level]);
            if (name.pixels + pad / 2 + level.pixels > inner)
                level.Set(L"%ls", LevelLabel[s.level]);
            branch = {};
            if (s.branch && s.level == 4)
            {
                MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, enchant::Branch(s.id, s.branch), -1, word, std::size(word));
                branch.Set(L"%ls", word);
            }
            track = v.observing ? 0 : std::max(2, pad / 4);
            // Reserve the widest counter on this slot. Crossing 9/10 or
            // 99/100 must not move the entire card while the gun is firing.
            badgeReserve = 0;
            const wchar_t* widest = s.id == enchant::LaserId && s.branch == 2 ? L"热量 100%" :
                s.id == 22 ? L"蓄能 100%" : s.id == 21 ? L"过载 x30" :
                s.id == 6 && s.level >= 3 ? L"专注 x15" : nullptr;
            int tall{};
            if (widest && !v.observing) surface->GetTextSize(font, widest, badgeReserve, tall);
        }
        xp = s.level == 4 ? inner : s.need > 0 ? inner * s.xp / s.need : 0;
        if (!changed && v.hud.stacks == cached.hud.stacks && v.hud.charge == cached.hud.charge &&
            v.hud.flags == cached.hud.flags) return;
        badge = {};
        if (!v.observing)
        {
            if (s.id == enchant::LaserId && s.branch == 2) badge.Set(L"热量 %d%%", v.hud.charge);
            else if (s.id == 22) badge.Set(L"蓄能 %d%%", v.hud.charge);
            else if (s.id == 21) badge.Set(L"过载 x%d", v.hud.stacks);
            else if (s.id == 6 && s.level >= 3) badge.Set(L"专注 x%d", v.hud.stacks);
            else if (s.id == 20 && (v.hud.flags & enchant::FinalClip)) badge.Set(L"末段");
            else if (s.id == 8 && (v.hud.flags & enchant::Frenzy)) badge.Set(L"狂暴");
        }
        const int badgeWidth = std::max(badgeReserve, badge.pixels);
        int x = pad, y = pad / 2;
        for (auto* part : {&name, &level, &branch, &badge})
        {
            if (!part->length) continue;
            const int textWidth = part == &badge ? badgeWidth : part->pixels;
            // Wrap the awakening and counter together when a second line
            // is needed, keeping the two short labels on opposite edges.
            const bool pair = part == &branch && badgeWidth &&
                branch.pixels + pad + badgeWidth <= inner &&
                x + branch.pixels + pad + badgeWidth > layout.width - pad;
            if (pair || x + textWidth > layout.width - pad)
            {
                x = pad;
                y += lineHeight + 2;
            }
            part->x = part == &badge ? layout.width - pad - part->pixels : x;
            part->y = y;
            x += part->pixels + (part == &name ? pad / 2 : pad);
        }
        cardHeight = y + lineHeight + pad / 2 + track + (track ? pad / 2 : 0);
    }
    void PrepareSnapshot(const EnchantHudView& v)
    {
        if (HasEnchantCard(v)) PrepareCard(v);
        else cardHeight = 0;
        if (!HasEnchantTip(v)) tipWidth = tipHeight = 0;
        else if (v.tip != cached.tip || !tipWidth)
        {
            tip.Set(L"%ls", Feedback[v.tip].text);
            tip.x = layout.padding * 2;
            tip.y = layout.padding / 2;
            tipWidth = tip.pixels + 2 * tip.x;
            tipHeight = lineHeight + layout.padding;
        }
        if (v.previewId && v.previewId != cached.previewId)
        {
            wchar_t word[24]{};
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, enchant::Name(v.previewId), -1,
                word, std::size(word));
            previewName.Set(L"%ls", word);
            previewTitle.Set(L"%ls    预览", word);
        }
        cached = v;
    }
    void PaintPreview(const EnchantHudView& v, int lowerHudTop, custom::ActionHudRect notice) const
    {
        // The expanded selection list can occupy the entire right column.
        const auto weapon = HudStyleWeaponRegion();
        const int edge = weapon.width > 0 && weapon.y == 0 ? int(weapon.x) : 0;
        const auto area = preview::FxBounds(width, height, meter::Active(), lowerHudTop,
            notice, previewName.pixels, lineHeight, edge);
        if (!area.width || !area.height) return;
        surface->DrawFlushText();
        ++previewFrames;
        const int head = area.height / 5;
        const int strip = std::max(1, area.height / 50);
        const custom::ActionHudRect stage{area.x, area.y + head, area.width, area.height - head - strip};
        if (preview::DrawPreviewGraphics(v.previewId, v.previewTime, v.previewStyle, stage, width, height))
        {
            surface->DrawSetColor(20, 31, 42, 246);
            surface->DrawFilledRect(area.x, area.y, area.Right(), stage.y);
            surface->DrawSetColor(52, 66, 81, 240);
            surface->DrawFilledRect(area.x, stage.Bottom(), area.Right(), area.Bottom());
            const auto rgb = v.previewStyle.primary;
            const int fill = std::clamp(int(area.width * (v.previewTime / 2.4f)), 1, area.width);
            surface->DrawSetColor(int(rgb >> 16) & 255, int(rgb >> 8) & 255, int(rgb) & 255, 244);
            surface->DrawFilledRect(area.x, stage.Bottom(), area.x + fill, area.Bottom());
            surface->DrawSetColor(255, 255, 255, 255);
        }
        else preview::DrawFx(v.previewId, v.previewTime, v.previewStyle, surface, area);
        const auto& title = previewTitle.pixels + 12 <= area.width ? previewTitle : previewName;
        if (title.length <= 0 || title.pixels + 4 > area.width || lineHeight > area.height / 5) return;
        surface->DrawSetTextColor(230,239,248,255);
        surface->DrawSetTextPos(area.x + (area.width - title.pixels) / 2,
            area.y + (area.height / 5 - lineHeight) / 2);
        surface->DrawPrintText(title.text.data(), title.length);
    }
    void PaintCard() const
    {
        const auto& r = bounds.card;
        const auto ink = Grade[cached.slot.level];
        surface->DrawSetColor(13,19,28,210);
        surface->DrawFilledRect(r.x, r.y, r.Right(), r.Bottom());
        name.Draw(r, {231,240,249});
        level.Draw(r, ink);
        branch.Draw(r, ink);
        badge.Draw(r, cached.hud.flags & enchant::BeamReady ? Mint :
            cached.hud.flags & enchant::MarkedRound ? Grade[4] : Grade[2]);
        if (!track) return;
        const int left = r.x + layout.padding, bottom = r.Bottom() - layout.padding / 2;
        surface->DrawSetColor(49,63,78,255);
        surface->DrawFilledRect(left, bottom - track, r.Right() - layout.padding, bottom);
        if (xp <= 0) return;
        surface->DrawSetColor(ink.r, ink.g, ink.b, 255);
        surface->DrawFilledRect(left, bottom - track, left + xp, bottom);
    }
    static float Opacity(float remaining)
    {
        const float t = std::clamp(std::min((3.f - remaining) / .16f, remaining / .38f), 0.f, 1.f);
        return t*t*(3.f-2.f*t);
    }
    static void PaintFeedback(const EnchantHudView& v)
    {
        // Damage and healing can coincide with a promotion notice. Paint
        // their separate edge signal behind both this card and stamina.
        const auto ink = Feedback[v.feedback].ink;
        const float fade = std::min(v.feedbackRemaining / 3.f, 1.f);
        const float alpha = fade * fade;
        const int step = std::max(1, layout.padding / 2);
        for (int i = 0; i < 4; ++i)
        {
            const int x = i * step, right = width - x, bottom = height - x;
            surface->DrawSetColor(ink.r, ink.g, ink.b, int(alpha * (4 - i) * 13));
            surface->DrawFilledRect(x, x, right, x + step);
            surface->DrawFilledRect(x, bottom - step, right, bottom);
            surface->DrawFilledRect(x, x + step, x + step, bottom - step);
            surface->DrawFilledRect(right - step, x + step, right, bottom - step);
        }
    }
    void PaintTip(float remaining) const
    {
        const auto& r = bounds.tip;
        const auto ink = Feedback[cached.tip].ink;
        const float alpha = Opacity(remaining);
        surface->DrawSetColor(13,19,28,int(194 * alpha));
        surface->DrawFilledRect(r.x, r.y, r.Right(), r.Bottom());
        tip.Draw(r, ink, int(255 * alpha));
    }
} enchantHud;
std::uint64_t cardDraws{}, tipDraws{};

void Prepare(int w,int h)
{
    const float currentScale=HudStyleScale();
    if(!surface||!ResourceReadsAllowed()||(prepared&&w==width&&h==height&&currentScale==styleScale)||GetTickCount64()<retryAfter)return;
    if(w!=width||h!=height||currentScale!=styleScale)prepared=false;
    const auto next=custom::StaminaLayout(w,h,currentScale);if(!next.width)return;
    retryAfter=GetTickCount64()+5000;
    try
    {
        if(!privateFont)
        {
            const auto bytes=ReadResource(upgrades::FontPath);DWORD count{};
            privateFont=RegisterResourceFont(privateFont,upgrades::FontPath,"DFYuanW9-GB",bytes,&count);
            if(!privateFont)throw std::runtime_error("cannot register stamina HUD font");
        }
        fonts.InvalidateFailures();
        font=fonts.Get(*surface,"DFYuanW9-GB",next.fontHeight,0,vgui::FONTFLAG_ANTIALIAS);
        if(!font)throw std::runtime_error("cannot prepare stamina HUD font");
        lineHeight=surface->GetFontTall(font);
        weaponTop=int(hud_style::MakeLayout(w,h,currentScale).card.y);
        const int barTop=next.height-next.padding-next.barHeight;
        const int twoRows=next.padding/2+2*(lineHeight+2);
        sprintHintInset=std::clamp(twoRows-barTop,0,next.y);
        sprintHintLength=0;
        nextSprintBindingCheck=0;
        enchantHud={};
        layout=next;width=w;height=h;styleScale=currentScale;prepared=true;dirty=true;retryAfter=0;
    }
    catch(const std::exception& error){engine.Con_DPrintf("CSOLSupport: stamina HUD: %s\n",error.what());}
}
void RefreshSprintHint()
{
    if(display.infinite||!StandaloneSprintAvailable()||!engine.Key_LookupBinding)
    {
        sprintHintLength=0;
        nextSprintBindingCheck=0;
        return;
    }
    // GoldSrc can change bindings through the console and through GameUI.
    const auto now=GetTickCount64();
    if(now<nextSprintBindingCheck)return;
    nextSprintBindingCheck=now+250;
    const auto* binding=engine.Key_LookupBinding("speed");
    std::string_view key=binding?binding:"";
    if(key=="SHIFT")key="Shift";
    key=key.substr(0,sprintKey.size()-1);
    if(sprintHintLength>0&&key==sprintKey.data())return;
    const auto length=key.copy(sprintKey.data(),sprintKey.size()-1);
    sprintKey[length]='\0';
    sprintHintLength=key.empty()?std::swprintf(sprintHint.data(),sprintHint.size(),L"奔跑键未绑定"):
        std::swprintf(sprintHint.data(),sprintHint.size(),L"按住 [%hs] 疾跑",sprintKey.data());
    int textWidth{},textHeight{};
    surface->GetTextSize(font,sprintHint.data(),textWidth,textHeight);
    if(textWidth>layout.width-2*layout.padding&&!key.empty())
        sprintHintLength=std::swprintf(sprintHint.data(),sprintHint.size(),L"[%hs] 疾跑",sprintKey.data());
}
void PaintStamina(int top, bool showKill)
{
    const auto& p=layout;
    const int textX=p.x+p.padding,textY=top+p.padding/2;
    surface->DrawSetColor(13,19,28,210);surface->DrawFilledRect(p.x,top,p.x+p.width,p.y+p.height);
    surface->DrawSetTextColor(display.exhausted?245:225,display.exhausted?110:237,display.exhausted?107:248,255);
    surface->DrawSetTextPos(textX,textY);surface->DrawPrintText(label.data(),labelLength);
    if(showKill)
    {
        surface->DrawSetTextColor(115,246,178,255);
        surface->DrawSetTextPos(textX,textY+lineHeight+2);
        surface->DrawPrintText(killTip.data(),killTipLength);
    }
    else if(sprintHintLength>0)
    {
        surface->DrawSetTextColor(166,213,238,255);
        surface->DrawSetTextPos(textX,textY+lineHeight+2);
        surface->DrawPrintText(sprintHint.data(),sprintHintLength);
    }
    const int x=p.x+p.padding,y=p.y+p.height-p.padding-p.barHeight,right=p.x+p.width-p.padding;
    surface->DrawSetColor(38,48,61,255);surface->DrawFilledRect(x,y,right,y+p.barHeight);
    if(fill)
    {
        if(display.exhausted)surface->DrawSetColor(214,66,64,255);
        else if(display.infinite)surface->DrawSetColor(128,210,250,255);
        else surface->DrawSetColor(96,193,221,255);
        surface->DrawFilledRect(x,y,x+fill,y+p.barHeight);
    }
    ++draws;
}
void Paint()
{
    if(!requested)return;requested=false;
    if(!prepared||gameUI||console||BuyMenuVisible()||CharacterMenuVisible()||
        ScenarioMapVoteVisible()||(hidden&4)||(hudDraw&&hudDraw->value==0))return;

    // HUD_Redraw and the VGUI callback can straddle a weapon switch or a
    // spectator change. Suppress the outgoing label even in that one frame.
    const auto live = enchantHud.Active() ? AmmoEnchantHud() : EnchantHudView{};
    const bool local = view.health > 0 && !view.spectator && !live.observing;
    const bool stamina = display.visible && local;
    const bool card = enchantHud.cardHeight && (local || live.observing) && enchantHud.SameCard(live);
    const bool tip = enchantHud.tipWidth && local && HasEnchantTip(live) && live.tip == enchantHud.cached.tip;
    const bool feedback = local && HasEnchantFeedback(live);
    const bool showPreview = local && live.previewId && live.previewId == enchantHud.cached.previewId;
    if (!stamina && !card && !tip && !feedback && !showPreview) return;
    const auto root=surface->GetEmbeddedPanel();if(!root)return;
    const bool showKill = stamina && KillTipVisible();
    const int top = layout.y - (stamina && (showKill || sprintHintLength > 0) ? sprintHintInset : 0);
    surface->PushMakeCurrent(root,false);
    surface->DrawSetTextFont(font);
    if (feedback) EnchantPresentation::PaintFeedback(live);
    if (stamina) PaintStamina(top, showKill);
    if (card || tip)
    {
        enchantHud.bounds = custom::EnchantLayout(width, height, layout, top,
            card ? enchantHud.cardHeight : 0, tip ? enchantHud.tipWidth : 0, enchantHud.tipHeight, meter::Active());
        if (enchantHud.bounds.card.width) { enchantHud.PaintCard(); ++cardDraws; }
        if (enchantHud.bounds.tip.width) { enchantHud.PaintTip(live.tipRemaining); ++tipDraws; }
    }
    if (showPreview)
    {
        // The native weapon HUD still occupies its row when stamina is hidden.
        const auto& occupied = enchantHud.bounds;
        const int bottom = card && occupied.card.width && occupied.card.Right() > width / 2 ?
            std::min(top, occupied.card.y) : top;
        enchantHud.PaintPreview(live, std::min(bottom, weaponTop), tip ? occupied.tip : custom::ActionHudRect{});
    }
    surface->DrawFlushText();surface->PopMakeCurrent(root);
}
class Overlay final:public IVGUI2Extension_BaseUICallbacks
{
public:
    int GetAltitude()const override{return 23;}
    void Initialize(CreateInterfaceFn*,int)override{}
    void Start(cl_enginefuncs_s*,int)override
    {const auto factory=api?api->GetEngineFactory():nullptr;surface=factory?static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)):nullptr;}
    void Shutdown()override{ResetStaminaHud();InvalidateStaminaHudResources();fonts.Invalidate();surface=nullptr;}
    void Key_Event(int&,int&,const char*&,VGUI2Extension_CallbackContext*)override{}
    void CallEngineSurfaceAppProc(void*&,void*&,VGUI2Extension_CallbackContext*)override{}
    void CallEngineSurfaceWndProc(void*&,unsigned int&,unsigned int&,long&,VGUI2Extension_CallbackContext*)override{}
    void Paint(int&,int&,int&,int&,VGUI2Extension_CallbackContext* context)override
    {if(context->IsPost)QueueOverlayPaint(OverlayLayer::Stamina,csol::client::Paint);}
    void HideGameUI(VGUI2Extension_CallbackContext* context)override{if(context->IsPost)gameUI=false;}
    void ActivateGameUI(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)gameUI=true;}
    void HideConsole(VGUI2Extension_CallbackContext* context)override{if(context->IsPost)console=false;}
    void ShowConsole(VGUI2Extension_CallbackContext* context)override{if(!context->IsPost)console=true;}
}overlay;
int Receive(const char* name,int size,void* data)
{
    if(Owner())
    {
        SynchronizeSession();
        if(!data||size<0||!state.Receive({static_cast<const std::byte*>(data),std::size_t(size)}))++rejected;
        else
        {
            ++accepted;dirty=true;
            const auto value=state.Sample();
            // Several balances may arrive before StaminaHudFrame samples the new life.
            if(!value || !value->visible || value->infinite || value->life!=killTipLife) killTipLength=0;
            if(value && value->killTip)
            {
                killTipLength=value->killTip==31 ?
                    std::swprintf(killTip.data(),killTip.size(),L"击杀 · 体力已满") :
                    std::swprintf(killTip.data(),killTip.size(),L"击杀回体 +%u",unsigned(value->killTip));
                killTipLife=value->life;
                killTipUntil=GetTickCount64()+1000;
            }
        }
    }
    return previous?previous(name,size,data):1;
}
int Init(const char* name,int size,void* data)
{ResetStaminaHud();return previousInit?previousInit(name,size,data):1;}
int Hide(const char* name,int size,void* data)
{if(Owner()&&data&&size==1)hidden=*static_cast<unsigned char*>(data);return previousHide?previousHide(name,size,data):1;}
}
void InitializeStaminaHud()
{
    if(ownerThread&&!Owner())return;ownerThread=GetCurrentThreadId();
    InstallChainedUserMessage(custom::StaminaMessage,Receive,previous);
    InstallChainedUserMessage("InitHUD",Init,previousInit);InstallChainedUserMessage("HideWeapon",Hide,previousHide);
    hudDraw=engine.pfnGetCvarPointer?engine.pfnGetCvarPointer("hud_draw"):nullptr;
    if(!extension)
    {
        const auto factory=api->GetEngineFactory();surface=factory?static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)):nullptr;
        const auto module=api->GetPluginModuleHandleByBaseFileName("VGUI2Extension");const auto create=module?Sys_GetFactory(module):nullptr;
        extension=create?static_cast<IVGUI2Extension*>(create(VGUI2_EXTENSION_INTERFACE_VERSION,nullptr)):nullptr;
    }
    if(extension&&surface&&!registered){extension->RegisterBaseUICallbacks(&overlay);registered=true;}
}
void StaminaHudFrame()
{
    if(!Owner())return;
    const auto value=state.Sample();
    const auto snapshot = AmmoEnchantHud();
    if ((snapshot.previewEnabled || snapshot.previewId) && ResourceReadsAllowed()) preview::WarmPreviewGraphics();
    const bool enchanted = HasEnchantCard(snapshot) || HasEnchantTip(snapshot) ||
        HasEnchantFeedback(snapshot) || snapshot.previewId;
    if (!enchanted && enchantHud.Active()) enchantHud = {};
    if(!value||!value->visible)
    {
        display={};requested=false;sprintHintLength=0;nextSprintBindingCheck=0;
        if (!enchanted) return;
    }
    else display=*value;
    int w{},h{};if(surface)surface->GetScreenSize(w,h);Prepare(w,h);
    if(!prepared || w != width || h != height)return;
    if (enchanted) enchantHud.PrepareSnapshot(snapshot);
    if (!display.visible) return;
    RefreshSprintHint();
    if(!dirty)return;dirty=false;
    if(display.infinite)labelLength=std::swprintf(label.data(),label.size(),L"体力  无限");
    else labelLength=std::swprintf(label.data(),label.size(),L"体力  %.0f / %.0f%ls",double(display.amount),double(display.maximum),display.exhausted?L"  恢复中":L"");
    fill=int(float(layout.width-2*layout.padding)*(display.infinite?1.f:std::clamp(display.amount/display.maximum,0.f,1.f)));
}
void DrawStaminaHud(int intermission)
{
    requested = Owner() && !intermission && prepared &&
        (display.visible || enchantHud.Active());
}
void ResetStaminaHud(){if(!Owner())return;preview::ResetPreviewGraphics();state.Reset();enchantHud={};killTipLength=0;killTipLife=0;display={};requested=false;hidden=0;dirty=true;sprintHintLength=0;nextSprintBindingCheck=0;}
void InvalidateStaminaHudResources(){if(!Owner())return;preview::ResetPreviewGraphics();enchantHud={};font=0;prepared=false;dirty=true;width=height=0;retryAfter=0;requested=false;}
void ShutdownStaminaHud()
{
    if(!Owner())return;ResetStaminaHud();InvalidateStaminaHudResources();
    if(extension&&registered)extension->UnregisterBaseUICallbacks(&overlay);
    if(privateFont)RemoveFontMemResourceEx(privateFont);fonts.Invalidate();
    privateFont=nullptr;surface=nullptr;extension=nullptr;registered=false;hudDraw=nullptr;gameUI=console=false;
}
void StaminaHudDiagnostics(std::ostream& out)
{out<<"staminaHud life="<<display.life<<" revision="<<display.revision<<" visible="<<display.visible<<" amount="<<display.amount<<" maximum="<<display.maximum<<" infinite="<<display.infinite<<" exhausted="<<display.exhausted<<" accepted="<<accepted<<" rejected="<<rejected<<" draws="<<draws<<" killTip="<<KillTipVisible()<<" sprintHint="<<(sprintHintLength>0)<<" sprintKey="<<(sprintHintLength>0?sprintKey.data():"")<<'\n';
    out << "enchantPreviewHud id=" << enchantHud.cached.previewId << " frames=" << previewFrames << '\n';
    preview::PreviewGraphicsDiagnostics(out);
    const auto& b = enchantHud.bounds;
    out << "enchantHud id=" << enchantHud.cached.slot.id << " active=" << enchantHud.cached.active
        << " observing=" << enchantHud.cached.observing << " card=" << b.card.x << ',' << b.card.y << ','
        << b.card.width << ',' << b.card.height << " xpPixels=" << enchantHud.xp
        << " tip=" << enchantHud.cached.tip << " feedback=" << enchantHud.cached.feedback << " notice=" << b.tip.x << ',' << b.tip.y << ','
        << b.tip.width << ',' << b.tip.height << " cards=" << cardDraws << " tips=" << tipDraws << '\n';
}
}
