// SPDX-License-Identifier: GPL-3.0-or-later
#define FIXTURE_RESOURCE_READER
#include "native/csol/client/scenario/core/stamina_hud.cpp"
#include "native/csol/client/scenario/core/enchant_cache.hpp"
#include "native/csol/client/scenario/core/enchant_preview.hpp"
#include "native/csol/scenario/core/scenario_abilities.hpp"
#include "native/csol/hud_style.hpp"
#include "native/csol/scenario/bosses/boss_health.hpp"
#include "tests/csol-challenge-hud/ui_fixture.hpp"
#include "native/csol/client/resource_font_memory.hpp"
#include "tests/csol-hud-style/allocation_probe.hpp"
#include <fstream>
#include <map>
namespace test_stamina
{
csol::hud_style::Rect weaponRegion;
struct Graphics
{
    bool available{},prepared{},accept{},painted{};
    unsigned warms{},resets{},calls{};
    int id{},width{},height{};
    float seconds{};
    csol::scenario::enchant::Style style;
    csol::scenario::custom::ActionHudRect stage{};
} graphics;
float zoom=1.f;
bool buy{},characters{},vote{},sprint{},ranking{};
csol::client::EnchantHudView snapshot;
csol::client::EnchantCache* wire{};
const char* sprintBinding="SHIFT";
unsigned reads{},bindingReads{};
std::vector<std::byte> fontBytes;
struct Surface final:fixture::Surface
{
    csol::scenario::custom::ActionHudRect previewBox{};
    unsigned boxes{},titles{},paths{};
    std::uint64_t signature{};
    void Record(int x,int y,const std::array<int,4>& rgba)
    {
        for(int n:{x,y,rgba[0],rgba[1],rgba[2],rgba[3]})
            signature=(signature^std::uint32_t(n))*1099511628211ull;
    }
    void DrawLine(int x,int y,int right,int bottom)override
    {
        ++paths;Record(x,y,color);Record(right,bottom,color);
    }
    void DrawPolyLine(int* x,int* y,int count)override
    {
        ++paths;
        for(int i=0;i<count;++i)Record(x[i],y[i],color);
    }
    unsigned fills{},texts{},createdFonts{},uploads{},measures{},labels{},notices{},edges{};
    std::array<int,4> color{},ink{},fillColor{},grade{},noticeInk{},edgeInk{};
    void DrawSetColor(int r,int g,int b,int a)override{color={r,g,b,a};}
    void DrawSetTextColor(int r,int g,int b,int a)override{ink={r,g,b,a};}
    std::map<vgui::HFont,int> heights;
    std::array<int,4> lastFill{};
    int textX{},textY{};
    std::array<wchar_t,80> lastText{};
    vgui::VPANEL GetEmbeddedPanel()override{return 1;}
    void DrawSetTextureRGBA(int,const unsigned char*,int,int,int,bool)override{++uploads;}
    vgui::HFont CreateFont()override{return 100+ ++createdFonts;}
    bool AddGlyphSetToFont(vgui::HFont id,const char*,int tall,int,int,int,int,int,int)override{heights[id]=tall;return true;}
    int GetFontTall(vgui::HFont id)override{return heights[id];}
    void GetTextSize(vgui::HFont id,const wchar_t* text,int& w,int& h)override
    {++measures;Measure(id,text,w,h);}
    void Measure(vgui::HFont id,const wchar_t* text,int& w,int& h)
    {
        h=heights.at(id);w=0;
        for(;*text;++text)w+=*text>127?h:h*3/5;
    }
    void DrawFilledRect(int x,int y,int right,int bottom)override
    {
        Record(x,y,color);Record(right,bottom,color);
        // The first fill of each preview covers its actual panel.
        if(boxes<csol::client::previewFrames)
        {
            ++boxes;
            if(graphics.painted)
            {
                // The successful GL branch draws just the title band here.
                const auto& stage=graphics.stage;
                const int strip=std::max(1,previewBox.height/50);
                fixture::Check(x==previewBox.x && y==previewBox.y && right==previewBox.Right() &&
                    bottom==stage.y && bottom==y+previewBox.height/5 && stage.x==x &&
                    stage.Right()==right && stage.Bottom()==previewBox.Bottom()-strip,
                    "GL content and header match the fallback rectangle");
            }
            else previewBox={x,y,right-x,bottom-y};
        }
        ++fills;lastFill={x,y,right,bottom};fillColor=color;
        if(!x&&!y&&right==width){++edges;edgeInk=color;}
    }
    void DrawSetTextPos(int x,int y)override{textX=x;textY=y;}
    void DrawPrintText(const wchar_t* text,int length)override
    {
        using namespace csol::client;
        ++texts;
        fixture::Check(length==std::wcslen(text),"prepared string length matches drawing");
        fixture::Check(length>=0 && std::size_t(length)<lastText.size(),"HUD text fits the capture");
        std::copy_n(text,length,lastText.data());lastText[length]=0;
        int w{},h{};Measure(font,text,w,h);
        const auto within=[&](const auto& box,int track)
        {
            return textX>=box.x && textX+w<=box.Right() && textY>=box.y &&
                textY+h<=box.Bottom()-track;
        };
        Record(textX,textY,ink);
        for(int i=0;i<length;++i)signature=(signature^text[i])*1099511628211ull;
        if(text==enchantHud.previewName.text.data()||text==enchantHud.previewTitle.text.data())
        {
            ++titles;
            fixture::Check(boxes==previewFrames && within(previewBox,0) &&
                textY+h<=previewBox.y+previewBox.height/5 &&
                textX==previewBox.x+(previewBox.width-w)/2,"centered title clears the animation");
            return;
        }
        if(text==enchantHud.tip.text.data())
        {
            fixture::Check(within(enchantHud.bounds.tip,0),"entire Chinese notice fits its panel");
            ++notices;noticeInk=ink;
            return;
        }
        for(const auto* part : {&enchantHud.name,&enchantHud.level,&enchantHud.branch,&enchantHud.badge})
            if(text==part->text.data())
            {
                fixture::Check(within(enchantHud.bounds.card,enchantHud.track),"enchant text clears XP and screen edge");
                for(const auto* other:{&enchantHud.name,&enchantHud.level,&enchantHud.branch,&enchantHud.badge})
                    if(other!=part&&other->length&&part->y==other->y)
                        fixture::Check(part->x+w<=other->x||other->x+other->pixels<=part->x,
                            "title, level, branch and counter stay disjoint");
                if(part==&enchantHud.level)grade=ink;
                ++labels;
                return;
            }
        fixture::Check(textX>=layout.x&&textX+w<=layout.x+layout.width&&textY>=0&&
            textY+h<=layout.y+layout.height-layout.padding-layout.barHeight,"labels fit above stamina track");
    }
};
const char* SprintBinding(const char* command)
{
    fixture::Check(std::string_view(command)=="speed","engine lookup uses the native sprint binding name");
    ++bindingReads;
    return sprintBinding;
}
}
namespace csol::client
{
hud_style::Rect HudStyleWeaponRegion(){return test_stamina::weaponRegion;}
// Controlled renderer boundary. The real HUD still chooses the current
// bounds, clip region, title and fallback, without requiring a GL context.
bool preview::WarmPreviewGraphics() noexcept
{
    auto& g=test_stamina::graphics;
    ++g.warms;
    g.prepared=g.available;
    return g.prepared;
}
void preview::ResetPreviewGraphics() noexcept
{
    auto& g=test_stamina::graphics;
    ++g.resets;g.prepared=g.painted=false;
}
bool preview::DrawPreviewGraphics(int id,float seconds,const scenario::enchant::Style& style,
    scenario::custom::ActionHudRect bounds,int w,int h) noexcept
{
    auto& g=test_stamina::graphics;
    ++g.calls;
    g.id=id;g.seconds=seconds;g.style=style;g.stage=bounds;g.width=w;g.height=h;
    g.painted=g.prepared && g.accept;
    return g.painted;
}
void preview::PreviewGraphicsDiagnostics(std::ostream&){}
EnchantHudView AmmoEnchantHud() noexcept
{return test_stamina::wire ? test_stamina::wire->HudView() : test_stamina::snapshot;}
bool meter::Active(){return test_stamina::ranking;}
bool BuyMenuVisible(){return test_stamina::buy;}
bool CharacterMenuVisible(){return test_stamina::characters;}
bool ScenarioMapVoteVisible(){return test_stamina::vote;}
bool StandaloneSprintAvailable() noexcept{return test_stamina::sprint;}
float HudStyleScale(){return test_stamina::zoom;}
std::vector<std::byte> ReadResource(const char* path)
{++test_stamina::reads;fixture::Check(std::string_view(path)==upgrades::FontPath,"stamina reads only verified font");return test_stamina::fontBytes;}
}
void TestEnchantMessages(test_stamina::Surface& fake)
{
    using namespace csol::client;
    using fixture::Check;
    EnchantCache cache;
    test_stamina::wire = &cache;
    const auto apply=[&](const enchant::Packet& raw)
    {
        enchant::Packet decoded;
        Check(enchant::Decode(enchant::Encode(raw).Data(), decoded),"provider receives exactly the encoded host payload");
        cache.Apply(decoded);
    };
    const auto redraw=[](){StaminaHudFrame();DrawStaminaHud(0);Paint();};
    fake.width=1280;fake.height=720;
    cache.Observe(1,0,0,100,121,18);
    enchant::Packet config;
    config.enabled=true;
    apply(config);
    enchant::Packet gun;
    gun.kind=enchant::Kind::Self;
    gun.player=1;gun.active=1;gun.viewmodel=121;gun.weaponmodel=134;
    gun.slots[0]={22,2,0,24,60};gun.slots[1]={6,4,2};
    apply(gun);
    enchant::Packet temporary;
    temporary.kind=enchant::Kind::Hud;
    temporary.player=1;temporary.hud.weapon=18;temporary.hud.charge=91;
    apply(temporary);redraw();
    Check(enchantHud.cached.slot==gun.slots[0]&&std::wstring_view(enchantHud.badge.text.data())==L"蓄能 91%",
        "disabling glint alone leaves the authoritative gun and charge visible");
    StaminaHudFrame();DrawStaminaHud(0);
    const auto oldCards=cardDraws;
    cache.Observe(1,0,0,100,122,26);
    Paint();
    Check(cardDraws==oldCards,"predicted model switch hides mismatched primary state before VGUI paint");
    gun.active=2;gun.viewmodel=122;
    apply(gun);redraw();
    Check(enchantHud.cached.slot==gun.slots[1]&&std::wstring_view(enchantHud.badge.text.data())==L"专注 x0",
        "secondary starts without stale charge");
    temporary.hud={};temporary.hud.weapon=26;temporary.hud.stacks=4;
    apply(temporary);redraw();
    Check(std::wstring_view(enchantHud.badge.text.data())==L"专注 x4","secondary receives its own focus");
    enchant::Packet notice;
    notice.kind=enchant::Kind::Tip;
    for(int code:{enchant::Promotion,enchant::Core,enchant::Awakening,enchant::Medical})
    {
        notice.tip=code;apply(notice);
    }
    const auto edges=fake.edges;
    cache.Tick(.25f);redraw();
    Check(enchantHud.cached.tip==enchant::Promotion&&fake.edges==edges+1,
        "healing arrives immediately while a promotion is on screen");
    cache.Tick(2.5f);redraw();
    Check(enchantHud.cached.tip==enchant::Promotion,"promotion remains for the original three seconds");
    cache.Tick(.25f);redraw();
    Check(enchantHud.cached.tip==enchant::Core&&!enchantHud.cached.feedback,"crystal takes over after exactly three seconds");
    cache.Tick(3);redraw();
    Check(enchantHud.cached.tip==enchant::Awakening,"next important feedback has its own display time");
    cache.Tick(3);redraw();
    Check(!enchantHud.tipWidth,"no extra HUD timer extends the three-second notices");
    gun.kind=enchant::Kind::Peer;gun.player=2;gun.viewmodel=244;gun.slots[1]={13,4,2};
    apply(gun);
    view.health=0;view.spectator=1;
    cache.Observe(1,4,2,100,244,8);redraw();
    Check(!enchantHud.track&&!enchantHud.badge.length&&enchantHud.cached.observing&&
        std::wstring_view(enchantHud.name.text.data())==L"[副] 医疗纳米弹"&&
        std::wstring_view(enchantHud.branch.text.data())==L"纳米护盾","observer follows only the peer's public slot details");
    cache.Observe(1,3,2,100,244,8);redraw();
    Check(!enchantHud.Active(),"leaving first-person observation hides the public card");
    view.health=100;view.spectator=0;
    cache.Observe(1,0,0,100,122,26);apply(notice);StaminaHudFrame();DrawStaminaHud(0);
    const auto fills=fake.fills;
    config.enabled=false;apply(config);Paint();redraw();
    Check(fake.fills==fills&&!enchantHud.Active(),"server reset between callbacks cancels both status and feedback");
    test_stamina::wire=nullptr;
}
void TestEnchantPreview(test_stamina::Surface& fake)
{
    using namespace csol::client;
    using fixture::Check;
    auto& sample=test_stamina::snapshot;
    preview::Playback playback;
    const auto start=[&](int id,int mode)
    {
        enchant::Packet packet,decoded;
        packet.kind=enchant::Kind::Preview;packet.id=id;packet.previewMode=mode;
        packet.viewmodel=mode==2?0:121;
        Check(enchant::Decode(enchant::Encode(packet).Data(),decoded),"decode the private preview");
        playback.Start(decoded,121,true);
    };
    const auto update=[&](float seconds)
    {
        const auto sound=playback.Tick(seconds);
        sample.previewId=playback.Visible()?playback.id:0;
        sample.previewTime=playback.seconds;
        sample.previewStyle=enchant::DefaultStyle(sample.previewId);
        return sound;
    };
    const auto redraw=[&]()
    {
        fake.signature=0;
        StaminaHudFrame();DrawStaminaHud(0);Paint();
        return fake.signature;
    };
    ResetStaminaHud();
    fake.width=1280;fake.height=720;
    sample={};
    start(24,2);
    const auto empty=fake.fills;
    Check(update(0).path && !redraw() && fake.fills==empty && !enchantHud.Active(),
        "sound alone requires no visible HUD or held firearm");
    start(24,1);update(.5f);
    Check(redraw() && fake.boxes==1 && fake.titles==1 && !enchantHud.cardHeight,
        "visual audition works without a stamina packet or equipped enchantment");
    sample={};sample.active=1;sample.slot={22,4,2,0,0};sample.hud.charge=57;
    sample.tip=enchant::Awakening;sample.tipRemaining=1.f;
    const auto packet=custom::EncodeStamina({1,1,92,100,true,false,false});
    Check(bool(packet),"live stamina for preview coexistence");
    Receive(custom::StaminaMessage,int(packet->size()),const_cast<std::byte*>(packet->data()));
    test_stamina::sprint=true;
    const auto original=redraw();
    std::array<std::uint64_t,enchant::Count+1> visuals{};
    for(int id=1;id<=enchant::Count;++id)
    for(int mode:{1,2,3})
    {
        start(id,mode);
        const auto first=update(0),impact=update(.5f);
        const auto sound=mode==2?first:impact;
        const auto expected=enchant::PreviewAudio(id);
        Check(bool(first.path)==(mode==2) && bool(impact.path)==(mode==3) &&
            (mode==1||(std::string_view(sound.path)==expected.path && sound.pitch==expected.pitch &&
            sound.volume==expected.volume)),"isolated sound starts immediately and combined audio follows the impact");
        const auto frames=previewFrames,paths=fake.paths,titles=fake.titles;
        const auto stamina=draws,cards=cardDraws,tips=tipDraws;
        const auto image=redraw();
        Check(draws==stamina+1 && cardDraws==cards+1 && tipDraws==tips+1 &&
            enchantHud.cached.slot==sample.slot && enchantHud.cached.hud==sample.hud,
            "private playback preserves the equipped weapon, charge, stamina and notices");
        if(mode==2)
        {
            Check(!playback.OnGun(121) && image==original && previewFrames==frames &&
                fake.paths==paths && fake.titles==titles,"audio alone leaves the original HUD drawing unchanged");
            continue;
        }
        wchar_t word[24]{};
        Check(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,enchant::Name(id),-1,word,std::size(word))>0 &&
            std::wstring_view(fake.lastText.data()).starts_with(word),"visible title uses the requested ammo name");
        Check(playback.OnGun(121) && !playback.OnGun(122) && fake.paths>paths && fake.titles==titles+1 &&
            fake.boxes==frames+1 && previewFrames==fake.boxes,"one animated visual panel for each visual request");
        if(mode==1)visuals[id]=image;
        else Check(image==visuals[id],"sound does not change the visual preview");
    }
    const auto frames=previewFrames;
    StaminaHudFrame();DrawStaminaHud(0);
    start(3,1);update(.4f);Paint();
    Check(previewFrames==frames,"switch between redraw and paint hides the outgoing preview");
    redraw();
    Check(previewFrames==frames+1 && enchantHud.cached.previewId==3,"next frame takes the new selection");
    StaminaHudFrame();DrawStaminaHud(0);
    start(3,2);update(0);Paint();
    Check(previewFrames==frames+1 && redraw()==original,"switch to audio cancels the same visual immediately");
    start(17,3);update(.5f);redraw();
    const auto shown=previewFrames;
    for(bool* menu:{&test_stamina::buy,&test_stamina::characters,&test_stamina::vote,&gameUI,&console})
    { *menu=true;redraw();*menu=false; }
    hidden=4;redraw();hidden=0;
    cvar_t draw{};hudDraw=&draw;redraw();hudDraw=nullptr;
    view.health=0;redraw();view.health=100;
    view.spectator=1;redraw();view.spectator=0;
    sample.observing=true;redraw();sample.observing=false;
    DrawStaminaHud(1);Paint();
    Check(previewFrames==shown,"menus, hidden HUD, death, observation and intermission hide previews");
    StaminaHudFrame();DrawStaminaHud(0);InvalidateStaminaHudResources();Paint();
    Check(previewFrames==shown && !enchantHud.Active(),"invalidated metrics cannot draw a pending preview");
    const auto last=redraw();
    const auto reads=test_stamina::reads,uploads=fake.uploads,fonts=fake.createdFonts,measures=fake.measures;
    allocation_probe::calls=0;allocation_probe::active=true;
    update(.25f);const auto next=redraw();
    allocation_probe::active=false;
    Check(previewFrames==shown+2 && last!=next && !allocation_probe::calls && fake.uploads==uploads &&
        fake.measures==measures && fake.createdFonts==fonts && test_stamina::reads==reads,
        "animated frame reuses text metrics, private font and texture state");
    StaminaHudFrame();DrawStaminaHud(0);
    update(preview::Playback::Duration-playback.seconds);Paint();
    Check(!playback.id && previewFrames==shown+2 && redraw()==original,
        "expiry between callbacks restores the untouched regular HUD");
    start(17,1);update(.5f);
    csol::abilities::State skill;
    Check(skill.Restore({1,30,15,0}),"skill snapshot for preview spacing");
    using Rect=custom::ActionHudRect;
    for(const auto [w,h]:{std::pair{640,360},{640,400},{640,420},{640,480},{720,400},{720,420},{720,480},
        {840,360},{1280,370},{1440,360},{1440,370},{1440,400},{1920,520},{2560,540},{3440,720},
        {720,576},{768,432},{800,480},{800,600},{854,480},{960,540},{1024,576},{1024,768},
        {1152,864},{1280,720},{1280,960},{1366,768},{1600,900},{1920,1080},{1920,1200},
        {2560,1080},{3440,1440},{3840,2160},{5120,1440},{7680,4320},{1280,720}})
    for(float zoom:{.5f,1.f,2.f})
    for(bool rank:{false,true})
    for(bool tip:{false,true})
    for(bool weapon:{false,true})
    for(bool stamina:{false,true})
    for(bool expanded:{false,true})
    {
        fake.width=w;fake.height=h;test_stamina::zoom=zoom;
        ResetStaminaHud();
        if(stamina)Receive(custom::StaminaMessage,int(packet->size()),const_cast<std::byte*>(packet->data()));
        test_stamina::ranking=rank;
        sample.active=weapon?1:0;sample.tip=tip?enchant::Jackpot:0;
        auto& column=test_stamina::weaponRegion;
        column=csol::hud_style::MakeLayout(w,h,zoom).card;
        if(expanded){column.height+=column.y;column.y=0;}
        const auto panels=fake.boxes,titles=fake.titles;
        const auto bars=draws,cards=cardDraws,tips=tipDraws;
        redraw();
        Check(draws==bars+stamina && cardDraws==cards+weapon && tipDraws==tips+tip,
            "preview never removes an existing notice, ammunition card or sprint bar");
        const auto& card=enchantHud.bounds.card;
        const auto& notice=enchantHud.bounds.tip;
        const auto& box=fake.previewBox;
        const int top=layout.y-(stamina?sprintHintInset:0);
        if(expanded && fake.boxes==panels)
        {
            Check(fake.titles==titles && previewFrames==panels,"no orphan title on a crowded viewport");
            continue;
        }
        Check(!expanded || box.Right()<=column.x,"expanded list never overlaps a visible preview");
        Check(fake.boxes==panels+1 && fake.titles==titles+1 && box.width>0 && box.height>0 &&
            box.x>=0 && box.y>=0 && box.Right()<=w && box.Bottom()<=h,
            "one visible panel and title at every supported size, with or without a lower HUD");
        const auto clear=[&](const Rect& other,const char* name)
        {
            Check(!other.width || box.x>=other.Right() || other.x>=box.Right() ||
                box.y>=other.Bottom() || other.y>=box.Bottom(),name);
        };
        const auto phase=custom::PhaseLayout(w,h);
        const int left=rank?csol::damage_meter::PhaseLeft(w,phase.x,phase.y,phase.width,phase.height,phase.padding):phase.x;
        const int siren=std::clamp(w/4,180,340);
        if(stamina)clear({layout.x,top,layout.width,layout.y+layout.height-top},"stamina");
        if(weapon)clear(card,"card");
        if(tip)clear(notice,"tip");
        clear({w/2-54,layout.kickY,108,26},"kick");
        clear({w/2-165,h-188,330,80},"buy");
        clear({left,phase.y,phase.width,phase.height},"phase");
        // Longest DFYuanW9-GB horde and night text are 18 and 19 em.
        // Titles add four and three em respectively. A 32-pixel request measures 33 pixels in GDI.
        const int ph=phase.fontHeight+(phase.fontHeight==32);
        const int py=phase.y+phase.height+phase.padding;
        for(int i=0;i<2;++i)
        {
            const int tw=22*phase.fontHeight+phase.padding;
            const int tx=(w-tw)/2;
            const int ty=py+i*(ph+2*phase.padding);
            if(tx>=phase.padding && ty+ph+phase.padding<=h)
                clear({tx-phase.padding,ty-phase.padding/2,tw+2*phase.padding,ph+2*(phase.padding/2)},i?"night":"horde");
        }
        if(rank)clear({w-csol::damage_meter::Width,csol::damage_meter::Top,csol::damage_meter::Width,195},"ranking");
        clear({(w-siren)/2,std::max(87,h*170/768),siren,28},"siren");
        clear({(w-333)/2,0,333,83},"scenario score");
        const int radar=w<640?64:128;
        clear({0,0,radar,radar},"scenario radar");
        const auto boss=csol::boss_health::MakeLayout(w,h,1.f);
        for(const auto& b:boss.background)clear({b.x,b.y,b.width,b.height},"boss");
        clear({(w-siren)/2,87,siren,28},"siren without a main boss");
        // PaintAbilities lays out 14-pixel two-character labels and may have no rows at 360p.
        const int panelWidth=w*578/1024,panelHeight=int(h/768.f*52);
        int x=9,y=0;
        for(const auto* ability:csol::boss_health::AbilityNames)
        {
            const int labelWidth=int(std::wcslen(ability))*14+20;
            if(x+labelWidth>panelWidth){x=9;y+=27;}
            if(y+25>panelHeight)break;
            clear({boss.background[0].x+x,int(h/768.f*113)+y,labelWidth,25},"boss ability");
            x+=labelWidth+9;
        }
        const auto& g=boss.gauge;
        clear({g.x,g.y,g.width,g.height},"gauge");
        for(bool elevated:{false,true})
        {
            const auto f=skill.Layout(w,h,elevated);
            for(unsigned i=0;i<f.count;++i)
            {
                const auto& b=f.quads[i];
                clear({b.x,b.y,b.width,b.height},"skill");
            }
        }
        const auto originalHud=csol::hud_style::MakeLayout(w,h,zoom);
        for(const auto& q:{originalHud.weapon,originalHud.card})
            Check(box.x>=q.x+q.width || q.x>=box.Right() || box.y>=q.y+q.height || q.y>=box.Bottom(),
                "preview clears the native weapon HUD at its actual scale");
    }
    test_stamina::weaponRegion={};test_stamina::zoom=1.f;
    test_stamina::ranking=test_stamina::sprint=false;
    sample={};
    ResetStaminaHud();
}
void TestPreviewRoutes(test_stamina::Surface& fake)
{
    using namespace csol::client;
    using fixture::Check;
    auto& g=test_stamina::graphics;
    auto& sample=test_stamina::snapshot;
    auto& region=test_stamina::weaponRegion;
    ResetStaminaHud();
    sample={};g={};
    const auto redraw=[&](bool expanded)
    {
        fake.signature=0;
        StaminaHudFrame();DrawStaminaHud(0);
        // A selection can change after HUD_Redraw and before the VGUI callback.
        region=csol::hud_style::MakeLayout(fake.width,fake.height,test_stamina::zoom).card;
        if(expanded){region.height+=region.y;region.y=0;}
        Paint();
        return fake.signature;
    };
    Check(!redraw(false)&&!g.warms&&!g.calls,"disabled client has no preview work");
    EnchantCache cache;
    enchant::Packet config;
    config.enabled=true;cache.Apply(config);
    sample=cache.HudView();g.available=true;
    Check(!redraw(false)&&!g.warms&&!g.calls,"sign-on does not preload graphics");
    cache.Observe(1,4,2,100,121,18);sample=cache.HudView();
    Check(!redraw(false)&&!g.warms&&!g.calls,"watching another player does not preload graphics");
    cache.Observe(1,0,0,0,121,18);sample=cache.HudView();
    Check(!redraw(false)&&!g.warms&&!g.calls,"dead player does not preload graphics");
    cache.Observe(1,0,0,100,121,18);sample=cache.HudView();
#if CSOL_RESOURCE_REFRESH
    resource_refresh_detail::readsAllowed=false;
    Check(!redraw(false)&&!g.warms&&!g.calls,"generation swap prevents early graphics preparation");
    resource_refresh_detail::readsAllowed=true;
#endif
    Check(!redraw(false)&&g.prepared&&!g.calls,"live owner warms GL without drawing an effect");
    const auto beforeReset=g.resets;
    ResetStaminaHud();
    Check(g.resets==beforeReset+1 && !g.prepared && !g.calls,"session reset retires the stage");
    Check(!redraw(false)&&g.prepared&&!g.calls,"next live owner can warm the stage");
    const auto compare=[&](bool expanded)
    {
        const auto frames=previewFrames,attempts=g.calls;
        const auto paths=fake.paths,titles=fake.titles;
        g.accept=false;
        const auto fallback=redraw(expanded);
        if(previewFrames==frames)
        {
            Check(expanded && !fallback && g.calls==attempts && fake.titles==titles,
                "a crowded weapon list leaves no orphaned stage or title");
            return false;
        }
        Check(fallback && g.calls==attempts+1 && !g.painted && fake.paths>paths &&
            fake.titles==titles+1 && previewFrames==frames+1,"declined GL frame uses one complete VGUI fallback");
        const auto& box=fake.previewBox;
        Check(!expanded || box.Right()<=region.x,"expanded selection column remains clear");
        const auto fills=fake.fills,lines=fake.paths;
        const auto text=fake.lastText;
        g.accept=true;
        redraw(expanded);
        Check(g.painted && g.calls==attempts+2 && g.id==sample.previewId && g.seconds==sample.previewTime &&
            g.style==sample.previewStyle && g.width==fake.width && g.height==fake.height,
            "GL receives the current id, time, colors and viewport exactly once");
        Check(previewFrames==frames+2 && fake.fills==fills+3 && fake.paths==lines &&
            fake.titles==titles+2 && fake.lastText==text,"GL adds one header and progress bar without a second animation");
        Check(fake.lastFill==std::array{box.x,g.stage.Bottom(),box.x+std::max(1,int(box.width*(g.seconds/2.4f))),
            box.Bottom()} && fake.color==std::array{255,255,255,255},"progress follows the visible time and restores surface color");
        return true;
    };
    fake.width=1280;fake.height=720;
    for(int id=1;id<=enchant::Count;++id)
    {
        sample.previewId=id;sample.previewTime=.6f;sample.previewStyle=enchant::DefaultStyle(id);
        Check(compare(false) && compare(true),"both routes fit beside the normal and expanded weapon HUD");
        const auto attempts=g.calls;
        sample.previewId=0;
        Check(!redraw(true) && g.calls==attempts,"sound-only selection bypasses both render paths");
    }
    sample.previewId=17;sample.previewStyle=enchant::DefaultStyle(17);
    unsigned moved{},suppressed{};
    for(const auto [w,h]:{std::pair{640,360},{640,480},{800,600},{840,360},{854,480},{1024,768},
        {1280,370},{1280,720},{1440,360},{1920,520},{1920,1080},{2560,1080},{3840,2160}})
    for(float zoom:{.5f,1.f,2.f})
    for(bool rank:{false,true})
    {
        fake.width=w;fake.height=h;
        test_stamina::zoom=zoom;test_stamina::ranking=rank;
        sample.previewTime=.8f;
        Check(compare(false),"unobstructed preview is visible");
        const auto previous=fake.previewBox;
        sample.previewTime=1.2f;
        if(!compare(true))++suppressed;
        else if(fake.previewBox.x!=previous.x)++moved;
        sample.previewTime=1.5f;
        Check(compare(false) && fake.previewBox.x==previous.x && fake.previewBox.y==previous.y &&
            g.seconds==1.5f,"closing selection resumes the ongoing preview at its original position");
    }
    Check(moved && suppressed,"selection covers both relocation and temporary suppression");
    const auto resets=g.resets,attempts=g.calls;
    StaminaHudFrame();DrawStaminaHud(0);InvalidateStaminaHudResources();Paint();
    Check(g.resets==resets+1 && !g.prepared && g.calls==attempts,"resource invalidation retires GL before paint");
    g.available=false;
    const auto paths=fake.paths;
    Check(redraw(false) && fake.paths>paths && !g.painted,"unavailable generation still draws the fallback");
    g={};sample={};region={};
    test_stamina::ranking=false;test_stamina::zoom=1;
    ResetStaminaHud();
}
int main(int argc,char** argv)
{
    using namespace csol::client;using fixture::Check;namespace custom=csol::scenario::custom;
    Check(argc>=2,"real font supplied");std::ifstream in(argv[1],std::ios::binary|std::ios::ate);Check(bool(in),"font opens");
    const auto size=in.tellg();test_stamina::fontBytes.resize(size);in.seekg(0);in.read(reinterpret_cast<char*>(test_stamina::fontBytes.data()),size);Check(bool(in),"font fully read");
    test_stamina::Surface fake;surface=&fake;ownerThread=GetCurrentThreadId();view.health=100;
    engine.Key_LookupBinding=test_stamina::SprintBinding;
    auto receive=[&](custom::StaminaSnapshot value)
    {
        const auto bytes=custom::EncodeStamina(value);
        Check(bool(bytes),"valid test message");
        Receive(custom::StaminaMessage,int(bytes->size()),const_cast<std::byte*>(bytes->data()));
    };
    auto send=[&](custom::StaminaSnapshot value){receive(value);StaminaHudFrame();};
    send({1,1,37.5f,100,true,false,false});Check(prepared&&accepted==1&&display.amount==37.5f&&display.maximum==100,"actual owner retains exact authority");
    DrawStaminaHud(0);Paint();Check(fake.fills==3&&fake.texts==1,"actual HUD draws background, track, exact fill and label");
    Check(fill==int(float(layout.width-2*layout.padding)*.375f),"bar ratio uses server amount rather than a local timer");
    allocation_probe::calls=0;allocation_probe::active=true;
    for(int i=0;i<100;++i){StaminaHudFrame();DrawStaminaHud(0);Paint();}
    allocation_probe::active=false;Check(!allocation_probe::calls&&test_stamina::reads==1&&fake.uploads==0,"warm100 stamina frames allocate/read/upload nothing");
    Check(display.amount==37.5f,"100 local frames never invent restored stamina");
    send({1,2,.1f,100,true,false,true});Check(std::wstring_view(label.data()).find(L"恢复中")!=std::wstring_view::npos,"exhaustion label follows real flag");
    test_stamina::sprint=true;
    send({2,1,150,150,true,true,false});Check(std::wstring_view(label.data()).find(L"无限")!=std::wstring_view::npos&&fill==layout.width-2*layout.padding,"noon renders explicit unlimited bar");
    Check(!test_stamina::bindingReads&&!sprintHintLength,"unlimited noon never draws a sprint prompt");
    const auto rejectedBefore=rejected;send({1,9,50,100,true,false,false});Check(rejected==rejectedBefore+1&&display.infinite,"late old life cannot replace current HUD");
    send({2,2,145,150,true,false,false});
    Check(sprintHintLength>0&&std::wstring_view(sprintHint.data())==L"按住 [Shift] 疾跑","grant displays the actual default key in dusk");
    auto texts=fake.texts;DrawStaminaHud(0);Paint();Check(fake.texts==texts+2,"authorized frame draws energy and sprint labels");
    const auto lookups=test_stamina::bindingReads;
    allocation_probe::calls=0;allocation_probe::active=true;
    for(int i=0;i<100;++i){StaminaHudFrame();DrawStaminaHud(0);Paint();}
    allocation_probe::active=false;
    Check(!allocation_probe::calls&&test_stamina::bindingReads==lookups,"100 warm authorized frames reuse key and label without allocation");
    test_stamina::sprintBinding="MWHEELDOWN";nextSprintBindingCheck=0;StaminaHudFrame();
    Check(std::wstring_view(sprintHint.data()).find(L"[MWHEELDOWN]")!=std::wstring_view::npos,"remapping refreshes the key without a stamina update");
    for(const auto [w,h]:{std::pair{320,240},{640,480},{864,480},{1024,768},{1280,720},{1920,1080},{1920,1200},{2560,1080},{3840,2160}})
    {
        fake.width=w;fake.height=h;StaminaHudFrame();DrawStaminaHud(0);Paint();
        Check(layout.y>=0&&layout.x+layout.width<=w&&layout.y+layout.height<=h-layout.padding&&layout.kickY==h-layout.padding-26,"actual resolution change keeps bottom controls within safe margins");
    }
    test_stamina::sprintBinding=nullptr;nextSprintBindingCheck=0;StaminaHudFrame();
    Check(std::wstring_view(sprintHint.data())==L"奔跑键未绑定","unbound sprint gets a truthful prompt");
    test_stamina::sprint=false;StaminaHudFrame();Check(!sprintHintLength,"server revoke hides the hint immediately");
    test_stamina::sprint=true;test_stamina::sprintBinding="ALT";
    send({2,3,90,100,true,false,false});
    Check(sprintHintLength>0&&std::wstring_view(sprintHint.data()).find(L"[ALT]")!=std::wstring_view::npos,"night keeps the new binding visible after a fresh grant");
    const auto now=GetTickCount64();
    send({2,4,89,100,true,false,false,27});DrawStaminaHud(0);Paint();
    Check(std::wstring_view(fake.lastText.data())==L"击杀回体 +27" && killTipUntil>=now+1000 &&
        killTipUntil<=GetTickCount64()+1000,"one-second tip replaces the binding with the credited amount");
    const auto expiry=killTipUntil;
    send({2,5,90,100,true,false,false});DrawStaminaHud(0);Paint();
    Check(std::wstring_view(fake.lastText.data())==L"击杀回体 +27" && killTipUntil==expiry,
        "ordinary balance updates neither erase nor replay the tip");
    killTipUntil=GetTickCount64();DrawStaminaHud(0);Paint();
    Check(std::wstring_view(fake.lastText.data())==sprintHint.data(),"expiry restores the live sprint key");
    send({2,6,100,100,true,false,false,31});DrawStaminaHud(0);Paint();
    Check(std::wstring_view(fake.lastText.data())==L"击杀 · 体力已满","full stamina never advertises a gain");
    const auto prior=fake.fills;
    for(auto* menu:{&test_stamina::buy,&test_stamina::characters,&test_stamina::vote}){*menu=true;DrawStaminaHud(0);Paint();*menu=false;}
    Check(fake.fills==prior,"menus suppress stamina HUD");view.health=0;DrawStaminaHud(0);Paint();Check(fake.fills==prior,"death suppresses immediately even before retire packet");view.health=100;
    InvalidateStaminaHudResources();StaminaHudFrame();Check(prepared&&display.life==2&&sprintHintLength>0&&test_stamina::reads==1,"resource refresh keeps authority and font owner");
    send({2,7,0,0,false,false,false});DrawStaminaHud(0);Paint();Check(fake.fills==prior&&!killTipLength&&!display.visible&&!sprintHintLength,"retire snapshot hides bar and sprint hint");
    // Several reliable balances can arrive before one client HUD frame.
    receive({3,1,31,100,true,false,false});
    receive({3,2,54,100,true,false,false,23});
    const auto pendingExpiry=killTipUntil;
    receive({3,3,55,100,true,false,false});
    StaminaHudFrame();DrawStaminaHud(0);Paint();
    Check(display.life==3&&display.amount==55&&std::wstring_view(fake.lastText.data())==L"击杀回体 +23"&&
        killTipUntil==pendingExpiry,"a balance in the same batch preserves the new life's kill tip");
    receive({4,1,100,100,true,false,false,31});
    DrawStaminaHud(0);Paint();
    Check(std::wstring_view(fake.lastText.data())==sprintHint.data(),"a pending life cannot paint over the old balance");
    receive({3,4,90,100,true,false,false,29});
    StaminaHudFrame();DrawStaminaHud(0);Paint();
    Check(display.life==4&&std::wstring_view(fake.lastText.data())==L"击杀 · 体力已满",
        "a stale kill cannot overwrite the latest life's pending tip");
    send({5,1,100,100,true,false,false});DrawStaminaHud(0);Paint();
    Check(!killTipLength&&std::wstring_view(fake.lastText.data())==sprintHint.data(),"a fresh life inherits no prior tip");
    // Real owner entry points below use the same compact snapshot public to
    // the glint pass. Test input is a held gun, not an artificial XP clock.
    auto& v=test_stamina::snapshot;
    const auto redraw=[](){StaminaHudFrame();DrawStaminaHud(0);Paint();};
    const auto utf8=[](const wchar_t* label)
    {
        std::array<char,128> bytes{};
        const auto n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,label,-1,bytes.data(),int(bytes.size()),nullptr,nullptr);
        Check(n>0,"Chinese HUD text round-trips cleanly");
        return bytes;
    };
    const auto matches=[](const auto& rgba, Ink rgb)
    {return rgba==std::array{rgb.r,rgb.g,rgb.b,255};};
    test_stamina::sprintBinding="SHIFT";
    nextSprintBindingCheck=0;
    for(const auto [w,h]:{std::pair{640,360},{640,480},{854,480},{1024,768},{1280,720},{1920,1080},
        {2560,1080},{3440,1440},{3840,2160},{1280,720}})
    {
        fake.width=w;fake.height=h;
        for(int id=1;id<=enchant::Count;++id)
        for(int grade=1;grade<=4;++grade)
        for(int selection=1;selection<=2;++selection)
        {
            test_stamina::ranking=selection==2;
            v={};v.active=selection;v.slot={id,grade,grade==4?selection:0,36,60};
            v.hud.stacks=15;v.hud.charge=100;v.hud.flags=15;
            const auto before=cardDraws;
            redraw();
            Check(cardDraws==before+1&&enchantHud.bounds.card.width==layout.width,"all 24 names and both branches draw at current size");
            Check(std::wstring_view(enchantHud.name.text.data()).starts_with(selection==1?L"[主] ":L"[副] "),"primary and secondary labels");
            Check(std::string_view(utf8(enchantHud.name.text.data()+4).data())==enchant::Name(id),"exact UTF-8 catalog name");
            Check(std::string_view(utf8(enchantHud.branch.text.data()).data())==enchant::Branch(id,v.slot.branch),"exact awakening names only at MAX");
            const int inner=layout.width-2*layout.padding;
            Check(enchantHud.xp==(grade==4?inner:inner*36/60)&&fake.lastFill[2]-fake.lastFill[0]==enchantHud.xp,
                "XP fill follows authoritative fraction and is solid at MAX");
            Check(matches(fake.grade,Grade[grade])&&matches(fake.fillColor,Grade[grade]),"level and XP share grade color");
            Check(enchantHud.track>0&&enchantHud.track<layout.barHeight,"XP stroke is thinner than stamina");
            if(id==6)Check(grade<3?!enchantHud.badge.length:std::wstring_view(enchantHud.badge.text.data())==L"专注 x15","focus starts at level three");
            if(id==21)Check(std::wstring_view(enchantHud.badge.text.data())==L"过载 x15","overclock count");
            if(id==22)Check(std::wstring_view(enchantHud.badge.text.data())==L"蓄能 100%","full charge");
            if(h>=480&&!test_stamina::ranking)
                Check(enchantHud.bounds.card.x==layout.x&&enchantHud.bounds.card.Bottom()<layout.y-sprintHintInset,
                    "live viewport follows the sprint inset");
        }
    }
    test_stamina::ranking=false;
    test_stamina::sprint=false;
    fake.width=1424; // Just wide enough for a one-digit badge, but not a three-digit one.
    v={};v.active=1;v.slot={22,2,0,1,100};v.hud.charge=41;
    send({5,2,100,100,true,false,false,31});DrawStaminaHud(0);Paint();
    Check(enchantHud.bounds.card.Bottom()<layout.y-sprintHintInset,"kill feedback inset clears XP");
    const int chargedTop=enchantHud.bounds.card.y;
    for(int n:{100,99,9,1,0})
    {
        v.hud.charge=n;redraw();
        Check(enchantHud.bounds.card.y==chargedTop,"charge digit count never reflows the entire HUD");
    }
    Check(std::wstring_view(enchantHud.badge.text.data())==L"蓄能 0%","spent beam never retains old percentage");
    v.slot={21,2,0,1,100};v.hud.stacks=5;redraw();
    Check(std::wstring_view(enchantHud.badge.text.data())==L"过载 x5","live stacks");
    v.hud.stacks=0;redraw();
    Check(std::wstring_view(enchantHud.badge.text.data())==L"过载 x0","stacks reset on reload");
    v.tip=enchant::Promotion;v.tipRemaining=2;redraw();
    const auto measures=fake.measures,reads=test_stamina::reads,created=fake.createdFonts,uploads=fake.uploads;
    allocation_probe::calls=0;allocation_probe::active=true;
    for(int i=0;i<100;++i){v.slot.xp=i;v.tipRemaining-=.012f;redraw();}
    allocation_probe::active=false;
    Check(!allocation_probe::calls&&fake.measures==measures&&test_stamina::reads==reads&&
        fake.createdFonts==created&&fake.uploads==uploads,"warm XP and tip updates perform zero allocations, reads, font/texture work or text measurements");
    Check(enchantHud.xp==(layout.width-2*layout.padding)*99/100,"XP-only updates do not leave a stale fill");
    v.tip=0;
    const auto beforeSwitch=cardDraws;
    StaminaHudFrame();DrawStaminaHud(0);v.active=2;Paint();
    Check(cardDraws==beforeSwitch,"switch between redraw and VGUI suppresses outgoing card");
    redraw();Check(cardDraws==beforeSwitch+1,"next frame uses incoming slot");
    v.active=0;redraw();
    Check(cardDraws==beforeSwitch+1&&!enchantHud.cardHeight,"no card for grenades, knife, lights, or skill slot");
    v.active=2;v.slot={};redraw();
    Check(cardDraws==beforeSwitch+1,"unenhanced held firearm has no card");
    Init("InitHUD",0,nullptr);Check(!state.Sample(),"new connection clears old stamina");
    v={};v.active=2;v.slot={13,4,1};
    const auto staminaDraws=draws;
    redraw();Check(draws==staminaDraws&&cardDraws==beforeSwitch+2,"enchant remains available without a stamina snapshot");
    view.health=0;redraw();view.spectator=1;redraw();
    Check(cardDraws==beforeSwitch+2,"dead player and ordinary spectator have no personal card");
    v.observing=true;v.tip=enchant::Blood;v.tipRemaining=2;v.hud.stacks=8;
    const auto prevTips=tipDraws;
    redraw();
    Check(cardDraws==beforeSwitch+3&&!enchantHud.track&&!enchantHud.badge.length&&tipDraws==prevTips,
        "OBS_IN_EYE follows teammate without private XP, counter or local feedback");
    v.observing=false;v.tip=0;view.spectator=0;view.health=100;
    redraw();Check(enchantHud.track>0,"leaving observer restores local XP");
    InvalidateStaminaHudResources();Check(!prepared&&!enchantHud.cardHeight,"resource invalidation removes stale metrics");
    redraw();Check(prepared&&cardDraws==beforeSwitch+5&&test_stamina::reads==reads,"new resources measure anew but reuse the same font memory");
    v={};
    for (int tip=enchant::Promotion;tip<=enchant::Cleanse;++tip)
    {
        const auto before=fake.notices,edges=fake.edges;
        v.feedback=tip==enchant::Blood||tip==enchant::Medical?tip:0;
        v.feedbackRemaining=3;
        v.tip=tip;v.tipRemaining=2.9f;redraw();const auto appearing=fake.noticeInk[3];
        v.tipRemaining=1.5f;redraw();
        Check(fake.notices==before+2 && appearing>0 && appearing<255 && matches(fake.noticeInk,Feedback[tip].ink),
            "lightweight tip eases in and reaches its intended color without a weapon");
        Check(std::wstring_view(fake.lastText.data())==Feedback[tip].text,"complete Chinese feedback");
        v.tipRemaining=.1f;redraw();Check(fake.noticeInk[3]>0&&fake.noticeInk[3]<255,"tip eases out");
        v.tipRemaining=0;v.feedbackRemaining=0;redraw();Check(fake.notices==before+3,"expired event cannot be replayed by the HUD");
        Check(fake.edges==edges+((tip==enchant::Blood||tip==enchant::Medical)?3:0),"only self damage and healing tint the screen edges");
    }
    v.tip=enchant::Awakening;v.tipRemaining=1.f;v.feedback=enchant::Medical;v.feedbackRemaining=3.f;
    const auto signals=fake.edges;
    redraw();
    Check(fake.edges==signals+1&&fake.edgeInk[1]>fake.edgeInk[0]&&
        std::wstring_view(fake.lastText.data())==Feedback[enchant::Awakening].text,
        "immediate green healing edges do not override an awakening notification");
    v.feedback=enchant::Blood;redraw();const int bright=fake.edgeInk[3];
    Check(fake.edges==signals+2&&fake.edgeInk[0]>fake.edgeInk[1]&&bright>0,"self damage signals red immediately");
    v.tip=0;v.feedbackRemaining=1.5f;redraw();
    Check(fake.edges==signals+3&&fake.edgeInk[3]<bright,"independent edges fade when regular tip is hidden");
    v.active=1;v.slot={1,1,0,0,60};v.tip=enchant::Core;v.tipRemaining=1.f;
    StaminaHudFrame();
    const auto blocked=fake.fills;
    for(auto* menu:{&test_stamina::buy,&test_stamina::characters,&test_stamina::vote,&gameUI,&console})
    { *menu=true;DrawStaminaHud(0);Paint();*menu=false; }
    hidden=4;DrawStaminaHud(0);Paint();hidden=0;
    cvar_t draw{};hudDraw=&draw;DrawStaminaHud(0);Paint();hudDraw=nullptr;
    DrawStaminaHud(1);Paint();
    Check(fake.fills==blocked,"all menu, hide, hud_draw and intermission gates also suppress the enchant overlay");
    ResetStaminaHud();DrawStaminaHud(0);Paint();
    Check(!enchantHud.cardHeight&&!enchantHud.tipWidth&&fake.fills==blocked,"reset retires both notices and cards before another callback");
    v={};
    TestEnchantMessages(fake);
    TestEnchantPreview(fake);
    TestPreviewRoutes(fake);
    ShutdownStaminaHud();Check(!privateFont&&SnapshotResourceFonts().empty(),"shutdown releases actual GDI font registry");
    return fixture::Passed();
}
