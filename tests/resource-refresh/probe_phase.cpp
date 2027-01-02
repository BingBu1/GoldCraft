// SPDX-License-Identifier: GPL-3.0-or-later
#define FIXTURE_RESOURCE_READER
#include "native/csol/client/scenario/core/challenge_phase.cpp"
#include "native/csol/scenario/custom/action_hud_layout.hpp"
#include "tests/csol-challenge-hud/ui_fixture.hpp"
#include "native/csol/client/resource_font_memory.hpp"
#include "tests/csol-hud-style/allocation_probe.hpp"
#include <fstream>
#include <map>
#include <thread>
namespace test_phase
{
bool buy{},characters{},vote{},flashlightAvailable{},flashlightHeld{},ranking{};
unsigned reads{};
std::vector<std::byte> fontBytes;
std::vector<std::byte> atlasBytes;
struct Surface final:fixture::Surface
{
    int nextTexture{10};unsigned uploads{},createdFonts{},configuredFonts{},filled{},texts{};
    unsigned flashlightSelectHints{}, flashlightToggleHints{}, hordeTitles{}, nightTitles{}, jokes{}, nightJokes{}, measures{};
    int textY{}, jokeY{}, nightY{}, hordeTitleY{}, nightTitleY{};
    std::array<int,4> color{};
    void DrawSetTextColor(int r, int g, int b, int a) override { color={r,g,b,a}; }
    std::wstring_view hordeText, nightText;
    void DrawSetTextPos(int,int y)override{textY=y;}
    std::map<vgui::HFont,int> heights;
    std::vector<std::array<int,4>> rectangles;
    vgui::VPANEL GetEmbeddedPanel()override{return 1;}
    int CreateNewTextureID(bool)override{return ++nextTexture;}
    void DrawSetTextureRGBA(int,const unsigned char* rgba,int w,int h,int,bool)override
    {
        ++uploads;fixture::Check((w==64&&h==64)||(w==int(csol::scenario::custom::NightAnimationWidth)&&h==int(csol::scenario::custom::NightAnimationHeight)),"actual UI uploads static icons or one bounded animation atlas");
        fixture::Check(std::any_of(rgba,rgba+w*h*4,[](auto byte){return byte!=0;}),"icon upload contains authored pixels");
    }
    vgui::HFont CreateFont()override{return 100+ ++createdFonts;}
    bool AddGlyphSetToFont(vgui::HFont h,const char*,int tall,int,int,int,int,int,int)override
    {++configuredFonts;heights[h]=tall;return true;}
    int GetFontTall(vgui::HFont h)override{return heights[h];}
    void GetTextSize(vgui::HFont h,const wchar_t* text,int& w,int& t)override
    {
        ++measures;
        t=heights[h]; w=0;
        while(*text)w+=(*text++>=0x3000?t:t/2);
    }
    csol::scenario::custom::ActionHudRect panel;
    void DrawFilledRect(int x,int y,int right,int bottom)override
    {++filled;panel={x,y,right-x,bottom-y};}
    void DrawTexturedRect(int x,int y,int r,int b)override{rectangles.push_back({x,y,r,b});}
    void DrawTexturedPolygon(vgui::VGuiVertex* vertices,int count)override
    {
        fixture::Check(count==4,"animation uses one textured quad");
        rectangles.push_back({vertices[0].GetX(),vertices[0].GetY(),vertices[2].GetX(),vertices[2].GetY()});
    }
    void DrawPrintText(const wchar_t* text,int length)override
    {
        ++texts;
        const std::wstring_view label(text, length);
        if(label == L"尸潮来袭" || label == L"夜黑了")
        {
            fixture::Check(color == std::array{255,24,32,255}, "event title is blood red");
            if(label == L"尸潮来袭") { ++hordeTitles; hordeTitleY=textY; }
            else { ++nightTitles; nightTitleY=textY; }
        }
        for(const auto& item:csol::scenario::custom::HordeTips)
            if(label==item.text){++jokes;jokeY=textY;hordeText=label;}
        for(const auto& item:csol::client::NightTips)
            if(label==item){++nightJokes;nightY=textY;nightText=label;}
        flashlightSelectHints += label == L"[8] 手电筒";
        flashlightToggleHints += label == L"[F] 开关";
    }
};
}
namespace csol::client
{
bool meter::Active(){return test_phase::ranking;}
bool BuyMenuVisible(){return test_phase::buy;}
bool CharacterMenuVisible(){return test_phase::characters;}
bool ScenarioMapVoteVisible(){return test_phase::vote;}
bool NightFlashlightSlotAvailable() noexcept { return test_phase::flashlightAvailable; }
bool NightFlashlightHeld() noexcept { return test_phase::flashlightHeld; }
bool OwnsLantern() { return false; }
std::vector<std::byte> ReadResource(const char* path)
{
    ++test_phase::reads;
    if(std::string_view(path)==scenario::custom::NightAnimationAtlas)return test_phase::atlasBytes;
    fixture::Check(std::string_view(path)==upgrades::FontPath,"only phase font or night atlas is read");return test_phase::fontBytes;
}
}
int main(int argc,char** argv)
{
    using namespace csol::client;using fixture::Check;namespace custom=csol::scenario::custom;
    Check(argc==4,"real font and authored atlas fixtures supplied");
    std::ifstream in(argv[1],std::ios::binary|std::ios::ate);Check(bool(in),"real private font opens");
    const auto size=in.tellg();test_phase::fontBytes.resize(size);in.seekg(0);in.read(reinterpret_cast<char*>(test_phase::fontBytes.data()),size);Check(bool(in),"real private font fully read");
    std::ifstream art(argv[3],std::ios::binary|std::ios::ate);Check(bool(art),"authored atlas opens");
    const auto artSize=art.tellg();test_phase::atlasBytes.resize(artSize);art.seekg(0);art.read(reinterpret_cast<char*>(test_phase::atlasBytes.data()),artSize);Check(bool(art),"authored atlas fully read");
    test_phase::Surface fake;surface=&fake;ownerThread=GetCurrentThreadId();
    auto hint=[](std::string_view label)
    {
        std::string msg(label);
        msg.append("\0\1\0",3);
        return msg;
    };
    static unsigned forwarded{};
    previousHordeHint=[](const char*,int,void*){++forwarded;return 7;};
    auto send=[](std::string& b){return HordeHint("HudTextArgs",int(b.size()),b.data());};
    auto message=hint(custom::HordeTips.front().wire);
    auto revival=hint("#CSO_ZBS_UseRevivalItem");
    auto unrelated=hint("TIPS  different plugin");
    auto invalid=message;invalid.back()=1;
    Check(send(revival)==7&&send(unrelated)==7&&send(invalid)==7&&
        HordeHint("HudTextArgs",0,nullptr)==7&&send(message)==1&&forwarded==4,
        "revival, unrelated, truncated and nonzero-argument hints keep their chain");
    const auto until=hordeUntil;
    Check(until>Now()&&until<=Now()+6&&send(message)==1&&hordeUntil==until,
        "a duplicate reliable delivery does not extend the hint");
    ChallengePhaseFrame();DrawChallengePhase(0);Paint();
    Check(!known&&prepared&&fake.hordeTitles==1&&!fake.nightTitles&&fake.jokes==1&&fake.filled==1&&fake.texts==2&&
        test_phase::reads==1&&fake.uploads==0&&fake.rectangles.empty(),
        "clock-off horde uses just the real font, no night atlas or clock icon");
    const auto measured=fake.measures;
    allocation_probe::calls=0;allocation_probe::active=true;
    for(unsigned i=0;i<100;++i){ChallengePhaseFrame();DrawChallengePhase(0);Paint();}
    allocation_probe::active=false;
    Check(fake.jokes==101&&fake.hordeTitles==101&&test_phase::reads==1&&!allocation_probe::calls&&
        !fake.uploads&&fake.measures==measured,"100 clock-off hint frames reuse measured labels and do no I/O");
    for(auto* menu:{&test_phase::buy,&test_phase::characters,&test_phase::vote})
    {*menu=true;DrawChallengePhase(0);Paint();*menu=false;}
    DrawChallengePhase(1);Paint();hidden=4;DrawChallengePhase(0);Paint();hidden=0;
    Check(fake.jokes==101,"menus, intermission and HideWeapon suppress clock-off hints");
    for(const auto& t:custom::HordeTips)
    {
        auto line=hint(t.wire);
        wchar_t decoded[192]{};
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,t.wire.data(),int(t.wire.size()),decoded,192);
        Check(count>6 && std::wstring_view(decoded,6)==L"TIPS  " && std::wstring_view(decoded+6,count-6)==t.text &&
            line.size()<=192 && send(line)==1,"every server line is readable UTF-8 and recognized as the same HUD text");
        for(const auto [w,h]:{std::pair{320,240},{640,480},{1280,960},{1920,1080},{3840,2160}})
        {
            fake.width=w;fake.height=h;const auto before=fake.jokes;
            ChallengePhaseFrame();DrawChallengePhase(0);Paint();
            Check(fake.jokes==before+1&&fake.hordeText==t.text&&fake.jokeY>=0&&fake.jokeY<h,"horde text fits on screen");
        }
    }
    hordeUntil=Now();const auto expired=fake.jokes;ChallengePhaseFrame();DrawChallengePhase(0);Paint();
    Check(fake.jokes==expired,"expiry hides the horde label on its own");
    send(message);Init("InitHUD",0,nullptr);ChallengePhaseFrame();DrawChallengePhase(0);Paint();
    Check(fake.jokes==expired&&!hordeUntil,"new map clears a pending horde without any phase packet");
    fake.width=1280;fake.height=960;
    fake.filled=fake.texts=0;
    const auto cachedFonts=fake.createdFonts;
    const auto packet=custom::EncodePhase({custom::Phase::Noon,false,1,1,180});
    Receive(custom::PhaseMessage,int(packet->size()),const_cast<std::byte*>(packet->data()));
    ChallengePhaseFrame();Check(prepared&&font&&privateFont&&accepted==1,"actual message prepares real GDI font and procedural icons");
    Check(fake.uploads==4&&test_phase::reads==2&&fake.createdFonts==cachedFonts,"cold path reads font/atlas and uploads three static icons plus one atlas");
    DrawChallengePhase(0);Paint();Check(fake.filled==1&&fake.texts==2&&fake.rectangles.size()==1,"actual Paint draws one icon and both phase/countdown labels");
    const auto bounds=fake.rectangles.back();Check(bounds[2]-bounds[0]==bounds[3]-bounds[1],"actual VGUI icon keeps equal axes");
    fake.rectangles.reserve(256);allocation_probe::calls=0;allocation_probe::active=true;
    for(unsigned i=0;i<100;++i){ChallengePhaseFrame();DrawChallengePhase(0);Paint();}
    allocation_probe::active=false;
    Check(allocation_probe::calls==0,"actual warm Frame/Paint performs no C++ heap allocations");
    Check(fake.uploads==4&&test_phase::reads==2&&fake.createdFonts==cachedFonts,"warm frames do not read files, upload textures or allocate font handles");
    for(const auto [w,h]:{std::pair{640,480},{1024,768},{1920,1080},{1920,1200},{2560,1080},{3840,2160},{1280,960}})
    {
        fake.width=w;fake.height=h;ChallengePhaseFrame();DrawChallengePhase(0);Paint();const auto r=fake.rectangles.back();
        Check(r[0]>=0&&r[1]>=0&&r[2]<=w&&r[3]<=h&&r[2]-r[0]==r[3]-r[1],"real consumer remains on-screen and square across viewport changes");
        const auto p=custom::StaminaLayout(w,h);
        for(bool ranking:{false,true})
        {
            test_phase::ranking=ranking;DrawChallengePhase(0);Paint();
            const int expected=ranking?csol::damage_meter::PhaseLeft(w,layout.x,layout.y,layout.width,layout.height,layout.padding):layout.x;
            const auto& clock=fake.panel;
            Check(clock.x==expected&&clock.y==layout.y&&clock.width==layout.width&&clock.height==layout.height,
                "phase owner shifts its actual panel for a live damage ranking");
            const auto positions=custom::EnchantLayout(w,h,p,p.y-p.padding,2*p.fontHeight+2*p.padding,
                11*p.fontHeight+4*p.padding,p.fontHeight+p.padding,ranking);
            for(const auto& a:{positions.card,positions.tip})
                Check(a.width&&(a.x>=clock.Right()||a.Right()<=clock.x||a.y>=clock.Bottom()||a.Bottom()<=clock.y),
                    "enchant card and notification avoid the painted clock in both rank modes");
        }
        test_phase::ranking=false;
    }
    Check(fake.createdFonts<=11&&fake.uploads==4&&test_phase::reads==2,"resolution tiers keep a bounded font cache and immutable art");
    const unsigned before=fake.filled;
    for(auto* menu:{&test_phase::buy,&test_phase::characters,&test_phase::vote}){*menu=true;DrawChallengePhase(0);Paint();*menu=false;}
    Check(fake.filled==before,"all custom menus suppress phase drawing");
    view.health=0;ChallengePhaseFrame();DrawChallengePhase(0);Paint();Check(fake.filled==before+1,"individual death retains map phase display");
    const auto saved=state.Sample(Now());InvalidateChallengePhaseResources();Check(!prepared&&state.Sample(Now())->challenge==saved->challenge,"resource retirement preserves authoritative phase");
    const unsigned fontsBefore=fake.createdFonts;ChallengePhaseFrame();Check(prepared&&fake.uploads==8&&test_phase::reads==3&&fake.createdFonts==fontsBefore,"resource rebuild rereads atlas and reuses immutable GDI/font handles");
    const auto night=custom::EncodePhase({custom::Phase::Night,false,2,1,270,true});
    Receive(custom::PhaseMessage,int(night->size()),const_cast<std::byte*>(night->data()));ChallengePhaseFrame();
    Check(display.phase==custom::Phase::Night&&std::wstring_view(timeText.data())==L"04:30","night countdown starts at four and a half minutes");
    send(message);const auto nightMeasures=fake.measures;
    DrawChallengePhase(0);Paint();
    Check(fake.jokes==expired+1&&fake.nightJokes==1&&fake.nightY>fake.jokeY&&
        fake.hordeTitles==fake.jokes&&fake.nightTitles==1&&
        fake.hordeTitleY==fake.jokeY&&fake.nightTitleY==fake.nightY,
        "a horde and night entry remain visible on separate rows");
    allocation_probe::calls=0;allocation_probe::active=true;
    for(unsigned i=0;i<100;++i){ChallengePhaseFrame();DrawChallengePhase(0);Paint();}
    allocation_probe::active=false;
    Check(allocation_probe::calls==0&&fake.uploads==8&&test_phase::reads==3,"100 actual animated night frames perform no new allocations, file reads or texture uploads");
    Check(fake.measures==nightMeasures,"neither tip is measured in warm Paint");
    hordeUntil=0;
    view.health = 100;
    test_phase::flashlightAvailable = true;
    test_phase::flashlightHeld = true;
    DrawChallengePhase(0); Paint();
    Check(fake.flashlightToggleHints == 1 && !fake.flashlightSelectHints, "holding the flashlight shows the F toggle hint");
    test_phase::flashlightHeld = false;
    DrawChallengePhase(0); Paint();
    Check(fake.flashlightToggleHints == 1 && fake.flashlightSelectHints == 1, "after switching weapons the phase HUD shows the current lighting shortcut 8");
    const auto ended=custom::EncodePhase({custom::Phase::Ended,false,3,1,0});
    Receive(custom::PhaseMessage,int(ended->size()),const_cast<std::byte*>(ended->data()));ChallengePhaseFrame();const auto last=fake.filled;DrawChallengePhase(0);Paint();Check(fake.filled==last,"ended server phase hides display");
    Init("InitHUD",0,nullptr);Check(!state.Sample(Now())&&!known,"new connection InitHUD clears old map ownership");
    // The very first night was already drawn above. Keep its place across
    // InitHUD, then exercise two full cycles, including the boundary.
    auto nightPacket=[](unsigned rev, bool entry)
    {
        auto packet=custom::EncodePhase({custom::Phase::Night,false,rev,rev,270,entry});
        Receive(custom::PhaseMessage,int(packet->size()),packet->data());
    };
    const auto firstNight=fake.nightText;
    nightPacket(1,false);
    Check(!tipUntil,"late join starts no joke and does not consume a line");
    std::array<bool,NightTips.size()> seen{};
    std::wstring_view priorNight;
    for(unsigned n=0;n<=2*NightTips.size();++n)
    {
        if(n%NightTips.size()==0)seen.fill(false);
        if(n)
        {
            if(n%3==0)Init("InitHUD",0,nullptr);
            nightPacket(n+1,true);
            const auto until=tipUntil;
            const auto index=tipIndex;
            nightPacket(n+1,true);
            Check(until>Now()&&until<=Now()+6&&tipUntil==until&&tipIndex==index,
                "repeated phase packet never advances or extends a night joke");
        }
        const auto line=n?NightTips[tipIndex]:firstNight;
        const auto it=std::find(NightTips.begin(),NightTips.end(),line);
        Check(it!=NightTips.end() && !seen[it-NightTips.begin()] && priorNight!=line,
            "distinct night jokes survive map resets, with no immediate repeat when reshuffling");
        if(it==NightTips.end())return 1;
        seen[it-NightTips.begin()]=true;
        priorNight=line;
        if(!n)continue;
        auto& h=custom::HordeTips[(n-1)%custom::HordeTips.size()];
        auto bytes=hint(h.wire);
        Check(send(bytes)==1,"simultaneous horde message accepted");
        for(const auto [width,height]:{std::pair{320,240},{640,480},{1024,768},{1280,960},{1920,1080},{3840,2160}})
        {
            fake.width=width;fake.height=height;
            const unsigned jokes=fake.jokes,nights=fake.nightJokes;
            ChallengePhaseFrame();DrawChallengePhase(0);Paint();
            Check(fake.jokes==jokes+1 && fake.nightJokes==nights+1 && fake.nightText==line && fake.hordeText==h.text &&
                fake.jokeY+layout.fontHeight+layout.padding<=fake.nightY &&
                fake.nightY+layout.fontHeight+layout.padding<=height,"both complete jokes fit on separate rows");
        }
    }
    tipUntil=hordeUntil=Now();
    const auto nights=fake.nightJokes,hordes=fake.jokes;
    ChallengePhaseFrame();DrawChallengePhase(0);Paint();
    Check(fake.nightJokes==nights&&fake.jokes==hordes,"both tips expire without disturbing the phase clock");
    Check(SnapshotResourceFonts().size()==1,"actual font registry tracks phase owner for update transactions");
    ShutdownChallengePhase();Check(!privateFont&&SnapshotResourceFonts().empty(),"actual shutdown releases GDI owner and registry record");
    return fixture::Passed();
}
