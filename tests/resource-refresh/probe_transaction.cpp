// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/client/resource_refresh.cpp"
#define FIXTURE_RESOURCE_READER
#define FIXTURE_FACTORY
#define FIXTURE_RESOURCE_TRANSACTION
#include "fixture.hpp"
#include <fstream>
#include <thread>
namespace probe {
using Result=vgui::ResourceRefreshResult;
unsigned invalidations{},painted{},resourceReads{},reloads{},sessionResets{};
bool provider=true,failRead{},failReload{},loadedDamage{},catalogPresent=true;
bool stageRecipe{};
std::vector<std::byte> fontBytes;
std::string scheme;
void* privateFont{};
struct Fonts:vgui::IResourceRefresh{
    Result beginResult=Result::Success,commitResult=Result::Success,abortResult=Result::Success,stageResult=Result::Success,removalResult=Result::Success;
    bool zeroToken{},liveAtBegin{};unsigned begins{},commits{},aborts{},stages{},removals{};unsigned long long pending{};
    std::vector<std::string> families,files;
    Result BeginUpdate(const vgui::ResourceRefreshRequest& request,unsigned long long& token)override{
        ++begins;families.clear();files.clear();
        liveAtBegin=privateFont!=nullptr;
        fixture::Check(request.size==sizeof(request),"actual font ABI request size");
        for(unsigned i=0;i<request.fontFamilyCount;++i)families.emplace_back(request.fontFamilies[i]);
        for(unsigned i=0;i<request.fontFileCount;++i)files.emplace_back(request.fontFiles[i]);
        scheme=request.schemeFile?request.schemeFile:"";
        token=zeroToken?0:++next;pending=token;return beginResult;
    }
    Result CommitUpdate(unsigned long long token)override{
        ++commits;fixture::Check(!csol::client::ResourceReadsAllowed()&&token==pending,"commit keeps drawing paused with matching font token");
        if(!files.empty())fixture::Check(privateFont!=nullptr,"new private font installed before VGUI commit");
        if(commitResult==Result::Success)pending=0;return commitResult;
    }
    Result AbortUpdate(unsigned long long token)override{
        ++aborts;fixture::Check(!csol::client::ResourceReadsAllowed()&&token==pending,"abort keeps drawing paused with matching font token");
        if(liveAtBegin)fixture::Check(privateFont!=nullptr,"old private registration restored before VGUI abort");
        else fixture::Check(privateFont==nullptr,"base cancellation preserves absent private registration");
        if(abortResult==Result::Success)pending=0;return abortResult;
    }
    const char* LastError()const override{return "fixture VGUI transaction failure";}
    Result StageFont(unsigned long long token,vgui::HFont font,const vgui::ResourceFontDefinition& definition)override{
        ++stages;fixture::Check(token==pending&&!csol::client::ResourceReadsAllowed(),"font staging is inside suspended transaction");
        fixture::Check(font==77&&definition.size==sizeof(definition)&&definition.tall==19&&definition.weight==500&&std::string_view(definition.name)=="Arial","owner recipe crosses exact font ABI");return stageResult;
    }
    Result CommitRemoval(unsigned long long token)override{
        ++removals;fixture::Check(token==pending&&!csol::client::ResourceReadsAllowed()&&!privateFont,"removal stays paused and has no private GDI handle");
        if(removalResult==Result::Success)pending=0;return removalResult;
    }
    unsigned long long next{};
} fonts;
IBaseInterface* Factory(const char* name,int*){return provider&&!std::strcmp(name,VGUI_RESOURCE_REFRESH_INTERFACE_VERSION)?&fonts:nullptr;}
HINTERFACEMODULE Module(const char* name){return !std::strcmp(name,"VGUI2Extension")?reinterpret_cast<HINTERFACEMODULE>(1):nullptr;}
void Paint(){++painted;}
}
CreateInterfaceFn Sys_GetFactory(HINTERFACEMODULE){return probe::Factory;}
InterfaceReg* InterfaceReg::s_pInterfaceRegs{};
InterfaceReg::InterfaceReg(InstantiateInterfaceFn fn,const char* name):m_CreateFn(fn),m_pName(name),m_pNext(s_pInterfaceRegs){s_pInterfaceRegs=this;}
namespace csol::client {
#define OWNER(name) void name(){++probe::invalidations;}
OWNER(ClearScene) OWNER(InvalidateModelReferences) OWNER(ResetProjectiles) OWNER(ResetScenarioSmoke) OWNER(ResetEliteVisuals)
OWNER(InvalidateScenarioEffectResources) OWNER(InvalidateSkillEffectResources) OWNER(WeaponVideoInit)
OWNER(StatusIconsVideoInit) OWNER(CharacterSkillDisplayVideoInit) OWNER(InvalidateHudStyleResources)
OWNER(InvalidateRoundHudResources) OWNER(InvalidateRespawnResources) OWNER(InvalidateCharacterResources)
OWNER(InvalidateBuyResources) OWNER(InvalidateMapVoteResources) OWNER(InvalidateUpgradeResources)
OWNER(InvalidateAbilityResources) OWNER(InvalidateBossResources) OWNER(InvalidateWallResources)
OWNER(InvalidateKillResources) OWNER(InvalidateMusicResources)
OWNER(InvalidateZeCounterResources) OWNER(InvalidateHumanKickResources)
OWNER(InvalidateChallengePhaseResources)
OWNER(InvalidateStaminaHudResources)
void ResetBodyStains() noexcept {++probe::invalidations;}
OWNER(ResetScenarioLootMarkers)
#undef OWNER
void InvalidateDamageResources(){++probe::invalidations;probe::loadedDamage=false;}
const char* ActiveHudResourceScheme(){return probe::privateFont?"resource/test.res":nullptr;}
std::span<const damage::Skin> DamageSkins(){static damage::Skin skin;return probe::loadedDamage?std::span<const damage::Skin>(&skin,1):std::span<const damage::Skin>{};}
bool ReloadDamageResources(std::string& error, bool optional){
    ++probe::reloads;
    fixture::Check(!ResourceReadsAllowed()&&ResourceContentReadsAllowed(),"catalog reload only through controlled content scope");
    if(probe::failReload){error="fixture catalog error";return false;}
    probe::loadedDamage=probe::catalogPresent;
    return probe::catalogPresent||optional;
}
std::vector<std::byte> ReadResource(const char*){++probe::resourceReads;fixture::Check(!ResourceReadsAllowed()&&ResourceContentReadsAllowed(),"new font IO allowed while drawing stays suspended");if(probe::failRead)throw std::runtime_error("fixture read error");return probe::fontBytes;}
void ResetResourceSession(){++probe::sessionResets;probe::loadedDamage=false;}
void PrepareCharacterResourceFonts(ResourceFontPreparation& output){if(probe::stageRecipe){output.sources.push_back({&probe::privateFont,"resource/test.ttf","Arial"});output.recipes.push_back({77,"Arial",19,500});}}
void PrepareBuyResourceFonts(ResourceFontPreparation&){}
void PrepareMapVoteResourceFonts(ResourceFontPreparation&){}
}
int main(int argc,char** argv){using namespace csol::client;using fixture::Check;using probe::Result;
    metahook_api_t host{};host.GetPluginModuleHandleByBaseFileName=probe::Module;api=&host;
    const auto& service=ResourceRefreshApi();char error[128]{};
    Check(service.size==sizeof(service)&&service.version==goldcraft::csol_resources::api_version,"public resource ABI identity");
    Check(InterfaceReg::s_pInterfaceRegs&&InterfaceReg::s_pInterfaceRegs->m_CreateFn()==reinterpret_cast<const IBaseInterface*>(&service),"factory registration exposes actual owner API");
    probe::provider=false;Check(!service.available()&&!service.beforeSwitch(1,error,sizeof(error))&&ResourceReadsAllowed(),"missing VGUI owner refuses refresh before mutation");probe::provider=true;
    Check(!service.beforeSwitch(0,error,sizeof(error)),"zero local token rejected");
    Check(service.beforeSwitch(1,error,sizeof(error))&&!ResourceReadsAllowed()&&!ResourceContentReadsAllowed(),"empty first-join font request suspends consumers");
    Check(probe::fonts.families.empty()&&probe::fonts.files.empty()&&probe::scheme.empty(),"first join requires no invented font targets");
    Check(probe::invalidations==29,"all resource owners invalidated before first mount");
    QueueOverlayPaint(OverlayLayer::HudStyle,probe::Paint);overlay_detail::queued[0]=probe::Paint;PaintQueuedOverlays();
    Check(!probe::painted&&!overlay_detail::queued[0],"immediate and queued painting blocked and stale queue retired");
    Check(!service.beforeSwitch(2,error,sizeof(error))&&!service.afterSwitch(2,error,sizeof(error))&&!service.cancelSwitch(2,error,sizeof(error)),"overlap and stale completion/cancel refused");
    int wrongThread=1;std::thread other([&]{char local[32]{};wrongThread=service.cancelSwitch(1,local,sizeof(local));});other.join();
    Check(!wrongThread&&!ResourceReadsAllowed(),"wrong-thread cancellation cannot resume consumers");
    Check(service.afterSwitch(1,error,sizeof(error))&&ResourceReadsAllowed()&&!probe::fonts.pending,"successful font commit resumes once");
    Check(probe::loadedDamage&&probe::reloads==1,"first mount loads damage catalog absent at startup");
    Check(!service.afterSwitch(1,error,sizeof(error))&&!service.beforeSwitch(1,error,sizeof(error)),"completed local token cannot replay");
    Check(service.cancelSwitch(1,error,sizeof(error)),"finished cancellation is idempotent");
    probe::fonts.beginResult=Result::FontUnavailable;probe::fonts.zeroToken=true;
    Check(!service.beforeSwitch(2,error,sizeof(error))&&ResourceReadsAllowed()&&!probe::fonts.pending,"failure before font retirement does not suspend");
    probe::fonts.zeroToken=false;
    Check(!service.beforeSwitch(2,error,sizeof(error))&&!ResourceReadsAllowed()&&probe::fonts.pending,"partial Begin failure with token retains rollback ownership");
    Check(service.cancelSwitch(2,error,sizeof(error))&&ResourceReadsAllowed(),"partial Begin failure safely aborts");probe::fonts.beginResult=Result::Success;
    Check(service.beforeSwitch(3,error,sizeof(error)),"next transaction accepted after rollback");probe::fonts.commitResult=Result::UnsupportedScheme;
    Check(!service.afterSwitch(3,error,sizeof(error))&&!ResourceReadsAllowed(),"font commit failure keeps consumers paused");
    Check(!service.afterSwitch(3,error,sizeof(error)),"failed commit cannot be retried against partly replaced state");probe::fonts.abortResult=Result::FontUnavailable;
    Check(!service.cancelSwitch(3,error,sizeof(error))&&!ResourceReadsAllowed(),"rollback failure never resumes old consumers");probe::fonts.abortResult=Result::Success;
    Check(service.cancelSwitch(3,error,sizeof(error))&&ResourceReadsAllowed(),"successful rollback retry resumes consumers");probe::fonts.commitResult=Result::Success;
    Check(argc==3,"frozen real GDI fonts supplied");
    std::ifstream input(argv[1],std::ios::binary|std::ios::ate);Check(bool(input),"read original private font");auto size=input.tellg();probe::fontBytes.resize(size);input.seekg(0);input.read(reinterpret_cast<char*>(probe::fontBytes.data()),size);Check(bool(input),"full original private font read");
    const auto oldBytes=probe::fontBytes;unsigned long added{};
    Check(RegisterResourceFont(probe::privateFont,"resource/test.ttf","Arial",oldBytes,&added)&&added,"actual private font owner registered");
    probe::loadedDamage=true;Check(service.beforeSwitch(4,error,sizeof(error))&&!probe::privateFont&&!probe::loadedDamage,"old GDI handle and loaded catalog retired before VFS switch");
    Check(probe::fonts.files==std::vector<std::string>{"resource/test.ttf"}&&probe::fonts.families==std::vector<std::string>{"Arial"}&&probe::scheme=="resource/test.res","tracked resource and scheme passed to real interface shape");
    probe::failRead=true;Check(!service.afterSwitch(4,error,sizeof(error))&&!ResourceReadsAllowed()&&!ResourceContentReadsAllowed(),"font read failure leaves drawing paused and closes content scope");probe::failRead=false;
    Check(service.cancelSwitch(4,error,sizeof(error))&&probe::privateFont&&probe::loadedDamage,"cancel restores original private bytes and prior catalog");
    Check(*SnapshotResourceFonts()[0].bytes==oldBytes,"cancel does not reread replaced original font");
    Check(service.beforeSwitch(5,error,sizeof(error)),"transaction after read rollback accepted");probe::failReload=true;
    Check(!service.afterSwitch(5,error,sizeof(error))&&!ResourceReadsAllowed(),"catalog parse failure stays paused");
    Check(!service.cancelSwitch(5,error,sizeof(error))&&!ResourceReadsAllowed(),"old catalog unavailable keeps rollback pending");probe::failReload=false;
    Check(service.cancelSwitch(5,error,sizeof(error))&&ResourceReadsAllowed(),"restored old VFS catalog permits abort retry");
    Check(service.beforeSwitch(6,error,sizeof(error)),"final resource transaction begins");
    std::ifstream replacement(argv[2],std::ios::binary|std::ios::ate);Check(bool(replacement),"open replacement private font");size=replacement.tellg();probe::fontBytes.resize(size);replacement.seekg(0);replacement.read(reinterpret_cast<char*>(probe::fontBytes.data()),size);Check(bool(replacement),"read replacement private font");
    Check(service.afterSwitch(6,error,sizeof(error))&&ResourceReadsAllowed()&&probe::privateFont&&probe::loadedDamage,"replacement bytes and catalog commit before draw resumes");
    Check(*SnapshotResourceFonts()[0].bytes==probe::fontBytes&&probe::fontBytes!=oldBytes,"real private owner records new bytes");
    Check(service.beforeSwitch(7,error,sizeof(error)),"menu recipe update begins");probe::stageRecipe=true;probe::fonts.stageResult=Result::InvalidRequest;
    Check(!service.afterSwitch(7,error,sizeof(error))&&!ResourceReadsAllowed(),"unselected font recipe fails instead of changing other owners");
    Check(service.cancelSwitch(7,error,sizeof(error)),"failed recipe staging rolls back");probe::fonts.stageResult=Result::Success;
    Check(service.beforeSwitch(8,error,sizeof(error))&&service.afterSwitch(8,error,sizeof(error))&&probe::fonts.stages==2,"same HFont recipe update commits");probe::stageRecipe=false;
    Check(!service.resetToBase(8,error,sizeof(error)),"removal requires a new suspended transaction");
    Check(service.beforeSwitch(9,error,sizeof(error)),"disconnect starts normal suspension before VFS change");
    const auto readsBefore=probe::resourceReads,reloadsBefore=probe::reloads;probe::failRead=probe::failReload=true;probe::fonts.removalResult=Result::FontUnavailable;
    Check(!service.resetToBase(9,error,sizeof(error))&&!ResourceReadsAllowed(),"base-font removal failure retains suspension");
    Check(!service.afterSwitch(9,error,sizeof(error)),"partial removal cannot be completed as a new resource update");probe::fonts.removalResult=Result::Success;
    Check(service.resetToBase(9,error,sizeof(error))&&ResourceReadsAllowed()&&!probe::privateFont&&!probe::loadedDamage,"normal-server removal succeeds without CSOL files");
    Check(probe::resourceReads==readsBefore&&probe::reloads==reloadsBefore&&probe::sessionResets==2,"base removal never reads absent CSOL catalog or font");
    Check(SnapshotResourceFonts().empty()&&dormantFonts.size()==1&&!dormantFonts[0].bytes,"base keeps source metadata but releases external font bytes");
    Check(service.beforeSwitch(10,error,sizeof(error))&&ResourceFontIsTracked(&probe::privateFont),"reentry selects dormant font owner");
    Check(service.cancelSwitch(10,error,sizeof(error))&&ResourceReadsAllowed()&&!probe::privateFont,"cancel reentry safely returns to base without CSOL bytes");
    probe::failRead=probe::failReload=false;
    Check(service.beforeSwitch(11,error,sizeof(error))&&service.afterSwitch(11,error,sizeof(error))&&probe::privateFont&&probe::loadedDamage,"reentry revives original owners from new VFS");
    Check(dormantFonts.empty(),"successful reentry consumes dormant font metadata");
    probe::catalogPresent=false;
    Check(service.beforeSwitch(12,error,sizeof(error))&&service.afterSwitch(12,error,sizeof(error))&&!probe::loadedDamage,"server without a damage catalog still mounts");
    std::string reason;Check(RemoveResourceFonts(SnapshotResourceFonts(),reason),"fixture releases final private GDI registration");
    return fixture::Passed();
}
