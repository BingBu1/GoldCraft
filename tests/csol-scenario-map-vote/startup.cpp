// SPDX-License-Identifier: GPL-3.0-or-later
// Actual Precache/Start bodies, actual MapResources/catalog/presentation/vote
// objects, controlled engine callbacks and read-only server filesystem.
#include "../../native/csol/scenario/core/map_resources.hpp"
#include "../../native/csol/scenario/core/map_catalog.hpp"
#include "../../native/csol/scenario/core/classic_survival.hpp"
#include "../../native/csol/scenario/core/map_support.hpp"
#include "../../native/csol/scenario/core/map_vote.hpp"
#include "../../native/csol/scenario/core/map_vote_presentation.hpp"
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>
#include <algorithm>
#include <bitset>
#include <set>
#include "../../native/csol/scenario/core/classic_maps.hpp"
#include <climits>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <map>
#include <optional>
#include <string>
#include <vector>
using namespace csol::scenario;
using namespace csol::scenario::map_vote;
void AngraChecks(ResourceFileApi files, void (*check)(bool, const char*));

unsigned checks{}, failures{}, allocations{}, releases{}, registrations{};
void Check(bool ok, const char* label)
{ ++checks; if (!ok) { ++failures; std::cerr << "FAIL " << label << '\n'; } }
std::filesystem::path root, variantResources;
// An optional test-only list can reference original files in place. A missing
// mapped file is an error, never a reason to substitute the server's copy.
std::map<std::string, std::filesystem::path> originals;
std::string AssetName(std::string path)
{
    for (char& c : path)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return path;
}
bool ReadOriginals(const char* list)
{
    std::ifstream input(list);
    std::string line;
    while (std::getline(input, line)) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos || !tab || tab + 1 == line.size()) return false;
        const auto file = std::filesystem::u8path(line.substr(tab + 1));
        if (!std::filesystem::is_regular_file(file) ||
            !originals.emplace(AssetName(line.substr(0, tab)), file).second) return false;
    }
    return input.eof() && !originals.empty();
}
std::string mapName, missingFile, blockedMap, onlyMap;
std::function<void(std::string&)> editPresentation;
std::vector<std::string> advertised, requested;
int registration{66};
std::function<void()> loadHook, precacheHook, validHook;
void CSOL_ResetScenarioMapVote();
unsigned char* Load(const char* path, int* length)
{
    requested.emplace_back(path);
    if (loadHook) { auto hook=std::move(loadHook); hook(); }
    *length=0;
    if (missingFile==path) return nullptr;
    const auto original = originals.find(AssetName(path));
    const auto primary = original != originals.end() ? original->second :
        (variantResources.empty() ? root / path : variantResources / path);
    std::ifstream stream(primary,std::ios::binary);
    if (!stream && original == originals.end() && !variantResources.empty())
        stream.open(root/path,std::ios::binary);
    if (!stream) return nullptr;
    std::string data((std::istreambuf_iterator<char>(stream)),{});
    if (editPresentation && std::string_view(path) == PresentationResource) editPresentation(data);
    auto* memory=static_cast<unsigned char*>(std::malloc(data.size()+1));
    if (!memory) return nullptr;
    std::memcpy(memory,data.data(),data.size());memory[data.size()]=0;
    *length=int(data.size());++allocations;return memory;
}
void Release(void* memory) { ++releases;std::free(memory); }
int Precache(char* path)
{
    advertised.emplace_back(path);
    if (precacheHook) { auto hook=std::move(precacheHook);hook(); }
    return int(advertised.size());
}
int Register(const char* name,int size)
{
    Check(!std::strcmp(name,MessageName)&&size==-1,"actual message registration contract");
    ++registrations;return registration;
}
int FileSize(const char* path)
{
    int size{};
    if (auto* bytes=Load(path,&size)) Release(bytes);
    return size;
}
int MapValid(char* name)
{
    if (validHook) { auto hook=std::move(validHook);hook(); }
    return blockedMap!=name&&(onlyMap.empty()||onlyMap==name)&&
        (std::filesystem::is_regular_file(root/"maps"/(std::string(name)+".bsp")) ||
         originals.contains(AssetName(std::string("maps/")+name+".bsp")));
}
struct Engine {
    unsigned char* (*pfnLoadFileForMe)(const char*,int*){Load};
    void (*pfnFreeFile)(void*){Release};
    int (*pfnPrecacheGeneric)(char*){Precache};
    int (*pfnRegUserMsg)(const char*,int){Register};
    int (*pfnIsMapValid)(char*){MapValid};
    int (*pfnGetFileSize)(const char*){FileSize};
} g_engfuncs;
struct Globals { float time{10};const char* mapname{}; } globals,*gpGlobals=&globals;
#define PRECACHE_GENERIC(path) g_engfuncs.pfnPrecacheGeneric(path)
#define REG_USER_MSG(name,size) g_engfuncs.pfnRegUserMsg(name,size)
#define IS_MAP_VALID(name) g_engfuncs.pfnIsMapValid(name)
#define STRING(value) (value)
constexpr int FALSE=0;
class CCSOLScenarioGameplay {
public:
#include "actual_support.inc"
};
Vote vote;
std::uint32_t generation{};
std::uint64_t epoch{1};
int message{};
bool busy{},sending{};
std::bitset<MaxChoices> availableCards;
struct Recipient {std::uint32_t token{},revision{};std::uint16_t seconds{};double sentAt{-1};VoteCatalog catalog{};};
std::array<Recipient,MaxPlayers> recipients{};
#include "actual_startup.inc"

void Reset(const char* name)
{
    CSOL_ResetScenarioMapVote();mapName=name;globals={10,mapName.c_str()};
    g_engfuncs={};missingFile.clear();blockedMap.clear();onlyMap.clear();advertised.clear();requested.clear();
    registration=66;registrations=0;loadHook={};precacheHook={};validHook={};editPresentation={};
    Check(allocations==releases,"every prior production loader allocation released");
}
bool HasChoice(const Snapshot& value,unsigned id)
{
    return std::any_of(value.choices.begin(),value.choices.begin()+value.count,
        [=](const Count& c){return c.id==id;});
}
void RealFiles()
{
    for (const auto* current : {"zs_deadend","zs_2gate","zs_lostcity"}) {
        Reset(current);Check(CSOL_PrecacheScenarioMapVote(),"real presentation closure precaches");
        Check(availableCards.any()&&message==66&&registrations==1&&!advertised.empty(),"ready only after complete closure and registration");
        const bool started=Start();const auto snapshot=vote.View(0,0,globals.time);
        std::cout<<current<<" start="<<started<<" candidates="<<unsigned(snapshot.count)<<'\n';
        Check(started,"completed implemented map can start a ballot");
        Check(snapshot.count==3,"real three-map installation retains all three validated destinations");
        for (const auto& pair : std::array{std::pair{74,"zs_lostcity"},std::pair{75,"zs_2gate"},std::pair{98,"zs_deadend"}})
            Check(HasChoice(snapshot,pair.first),"current map and both other implemented maps retained");
        Check(!HasChoice(snapshot,85)&&!HasChoice(snapshot,101),"unimplemented chaos/nightmare remain excluded");
        Check(!HasChoice(snapshot,76)&&!HasChoice(snapshot,77),"absent BSP/resource destinations remain excluded");
        if(started) {
            const unsigned currentId=std::string_view(current)=="zs_deadend"?98:
                std::string_view(current)=="zs_2gate"?75:74;
            Check(vote.Connect(1,101)&&vote.Cast(1,101,generation,std::uint16_t(currentId),globals.time)==Ballot::Accepted,
                "real startup allows a ballot for the current map");
            Check(!Start(),"active ballot cannot be replaced");
            Check(!vote.Finish(globals.time+19,0),"server deadline cannot finish early");
            const auto winner=vote.Finish(globals.time+20,0);
            Check(winner&&winner->id==currentId&&winner->mapName==current,
                "real-start current-map plurality wins at deadline");
        }
    }
}
void Failures()
{
    Reset("zs_deadend");missingFile=PresentationResource;
    Check(!CSOL_PrecacheScenarioMapVote()&&!Start()&&advertised.empty()&&registrations==0,"missing presentation blocks start without advertising a partial closure");
    Reset("zs_deadend");int n{};auto* bytes=Load(PresentationResource,&n);
    const auto presentation=ParsePresentation({reinterpret_cast<char*>(bytes),std::size_t(n)});Release(bytes);
    missingFile=presentation.fontResource;
    Check(!CSOL_PrecacheScenarioMapVote()&&!Start()&&advertised.empty()&&registrations==0,"missing referenced font blocks start before any advertising");
    Reset("zs_deadend");registration=63;
    Check(!CSOL_PrecacheScenarioMapVote()&&availableCards.none()&&!Start(),"invalid user-message registration cannot enable ballot");
    Reset("zs_deadend");loadHook=[](){CSOL_ResetScenarioMapVote();};
    Check(!CSOL_PrecacheScenarioMapVote()&&availableCards.none()&&registrations==0,"map reset during manifest load cancels preparation");
    Reset("zs_deadend");precacheHook=[](){CSOL_ResetScenarioMapVote();};
    Check(!CSOL_PrecacheScenarioMapVote()&&availableCards.none()&&registrations==0,"map reset during advertising cannot publish ready");
    Reset("zs_2gate");Check(CSOL_PrecacheScenarioMapVote(),"prepare reset-during-start case");
    validHook=[](){CSOL_ResetScenarioMapVote();};
    Check(!Start()&&vote.State()==Phase::Idle,"map reset in existence callback cancels slate generation");
    Reset("zs_2gate");Check(CSOL_PrecacheScenarioMapVote(),"prepare missing-catalog case");missingFile="resource/maplist.csv";
    Check(!Start()&&vote.State()==Phase::Idle,"missing real catalog blocks start");
    Reset("zs_deadend");Check(CSOL_PrecacheScenarioMapVote(),"prepare missing-bsp case");blockedMap="zs_lostcity";
    const bool started=Start();const auto snapshot=vote.View(0,0,globals.time);
    Check(started&&snapshot.count==2&&HasChoice(snapshot,75)&&HasChoice(snapshot,98)&&!HasChoice(snapshot,74),
        "engine BSP rejection removes only the missing destination and retains the current map");
    Reset("zs_2gate");Check(CSOL_PrecacheScenarioMapVote(),"prepare data-load failure case");
    missingFile="maps/zbs_wave_zs_deadend.cso";
    const bool loaded=Start();const auto data=vote.View(0,0,globals.time);
    Check(loaded&&data.count==2&&HasChoice(data,74)&&HasChoice(data,75)&&!HasChoice(data,98),
        "actual MapResources rejection removes missing-table destination and retains current map");
    Reset("zs_deadend");g_engfuncs.pfnPrecacheGeneric=nullptr;
    Check(!CSOL_PrecacheScenarioMapVote()&&!Start(),"missing engine precache service cannot enable vote");
    Reset("zs_deadend");Check(allocations==releases,"all actual file loads released after negative cases");
}
void ChangeCard(std::optional<std::string_view> fileName)
{
    editPresentation = [fileName](std::string& json) {
        rapidjson::Document document;
        document.Parse(json.data(), json.size());
        auto& cards = document["maps"];
        const auto match = std::find_if(cards.Begin(), cards.End(),
            [](const auto& card) { return card["id"].GetInt() == 98; });
        Check(match != cards.End(), "fixture has the unmodified zs_deadend card");
        if (match == cards.End()) return;
        if (fileName) {
            (*match)["map"].SetString(fileName->data(), rapidjson::SizeType(fileName->size()),
                document.GetAllocator());
        } else {
            cards.Erase(match);
        }
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
        document.Accept(writer);
        json.assign(buffer.GetString(), buffer.GetSize());
    };
}

void CardClosure(bool classics)
{
    const auto twoMaps = [](char* name) {
        const std::string_view map = name;
        return (map == "zs_deadend" || map == "zs_lostcity") ? MapValid(name) : FALSE;
    };
    Reset("zs_deadend");
    g_engfuncs.pfnIsMapValid = twoMaps;
    Check(CSOL_PrecacheScenarioMapVote() && Start(), "two maps with matching cards can start");
    const auto initial = vote.View(0, 0, globals.time);
    const auto lostCityVariants = unsigned(HasChoice(initial, 16086)) + unsigned(HasChoice(initial, 16079));
    Check(initial.count == (classics ? 3 : 2) + lostCityVariants && HasChoice(initial, 98) && HasChoice(initial, 74) &&
        HasChoice(initial, 16074) == classics,
        "both validated cards enter the real server ballot");

    for (const auto name : {std::optional<std::string_view>{}, std::optional<std::string_view>{"wrong_map"}}) {
        Reset("zs_deadend");
        g_engfuncs.pfnIsMapValid = twoMaps;
        ChangeCard(name);
        Check(CSOL_PrecacheScenarioMapVote() && Start(), "another complete card can still start a ballot");
        const auto ballot = vote.View(0, 0, globals.time);
        // An ID with a different table name cannot share one presentation
        // with the original catalog. Safely fall back to the base catalog.
        const unsigned compatibleVariants = name ? 0 : lostCityVariants;
        Check(ballot.count == (classics ? 2 : 1) + compatibleVariants && HasChoice(ballot, 74) && !HasChoice(ballot, 98) &&
            HasChoice(ballot, 16074) == classics,
            name ? "same ID on a different map is excluded" : "missing card is excluded");
        Check(std::none_of(requested.begin(), requested.end(),
            [](const auto& path) { return path.ends_with("zs_deadend.cso"); }),
            "incomplete candidate never requests its scenario tables");
    }

    Reset("zs_deadend");
    onlyMap = "zs_deadend";
    ChangeCard(std::nullopt);
    Check(CSOL_PrecacheScenarioMapVote() && !Start() && vote.State() == Phase::Idle,
        "a map reset drops the cached card and no invisible map can enter a ballot");
}

void ClassicSurvival()
{
    const ResourceFileApi files{Load, Release};
    const auto profile = RulesProfile::StandardVer2;
    ResourceError error;
    MapResources resources;
    for (const auto& map : ClassicSurvivalMaps) {
        const auto rounds = map.mapId == 75 ? 20 : 50;
        for (const bool classic : {true, false}) {
            Reset(map.bsp);
            Check(CSOL_PrecacheScenarioMapVote() && Start(), "complete classic installation starts a ballot");
            const auto snapshot = vote.View(0, 0, globals.time);
            const auto id = classic ? map.voteId : std::uint16_t(map.mapId);
            Check(HasChoice(snapshot, map.mapId) && HasChoice(snapshot, map.voteId),
                "both versions on the same BSP have distinct ballot entries");
            Check(vote.Connect(1, 101) && vote.Cast(1, 101, generation, id, globals.time) == Ballot::Accepted,
                "vote accepts either version");
            const auto winner = vote.Finish(globals.time + DefaultSeconds, 0);
            Check(winner && winner->id == id && winner->mapName == (classic ? map.tableName : map.bsp),
                "winner retains the chosen version");
            const bool loaded = resources.BeginMapFromCatalog(profile, map.bsp, files, error, id);
            Check(loaded, "selected rules load from the real installation");
            if (!loaded) { std::cerr << error.path << ' ' << error.detail.message << '\n'; continue; }
            const auto& tables = *resources.Tables();
            const auto total = classic ? rounds : 5;
            Check(tables.mapId == map.mapId && tables.mapName == map.bsp && tables.difficultyLimit.has_value(),
                "combat and difficulty retain the physical map identity");
            Check(tables.rounds.rows.size() == total, "correct number of playable rounds");
            for (std::size_t i = 0; i < tables.rounds.rows.size(); ++i) {
                const auto& row = tables.rounds.rows[i];
                Check(tables.rounds.source.records.at(row.recordIndex).fields.at(0) == std::to_string(i + 1),
                    "positional loader points each playable round at its original record");
            }
            Check(tables.rounds.source.records.at(1).fields.at(1) ==
                (classic && map.mapId == 76 ? "120" : "180"), "original round duration");
            Check(resources.Reload(files, error) && resources.Tables()->rounds.rows.size() == total,
                "in-map reload retains the chosen version");
        }
        for (const auto* prefix : {"maps/zbs_", "maps/zbs_wave_", "maps/ZBS_ZT_"}) {
            Reset(map.bsp);
            missingFile = std::string(prefix) + map.tableName + ".cso";
            Check(CSOL_PrecacheScenarioMapVote() && Start(), "another version remains votable with a missing classic table");
            const auto snapshot = vote.View(0, 0, globals.time);
            Check(!HasChoice(snapshot, map.voteId) && HasChoice(snapshot, map.mapId),
                "a missing classic table excludes only that card");
        }
    }
    Reset("zs_trap");
    Check(resources.BeginMapFromCatalog(profile, "zs_trap", files, error, 16074) &&
        resources.Tables()->mapId == 76 && resources.Tables()->rounds.rows.size() == 5,
        "stale classic selection for another BSP falls back to the current physical map");
}

void LegacyDifficulty()
{
    ResourceError error;
    const ResourceFileApi files{Load, Release};
    Reset(LegacyDifficultyMaps[0].bsp);
    missingFile = ExpandedPresentationResource;
    Check(CSOL_PrecacheScenarioMapVote() && Start(), "missing expanded art keeps the base vote available");
    const auto baseOnly = vote.View(0, 0, globals.time);
    Check(HasChoice(baseOnly, LegacyDifficultyMaps[0].mapId) &&
        std::none_of(std::begin(LegacyDifficultyMaps), std::end(LegacyDifficultyMaps),
            [&](const auto& variant) { return HasChoice(baseOnly, variant.voteId); }),
        "missing expanded art never exposes legacy difficulty cards");
    Reset("zs_lostcity");
    missingFile="gfx/csol/mapvote/v1/map-zs_2gate_hard.tga";
    Check(CSOL_PrecacheScenarioMapVote() && Start(),"a missing optional texture retains the base vote");
    const auto missingArt=vote.View(0,0,globals.time);
    Check(HasChoice(missingArt,74) && HasChoice(missingArt,75) &&
        std::none_of(std::begin(LegacyDifficultyMaps),std::end(LegacyDifficultyMaps),
            [&](const auto& v){return HasChoice(missingArt,v.voteId);}) &&
        std::find(advertised.begin(),advertised.end(),ExpandedPresentationResource)==advertised.end(),
        "an incomplete expansion neither advertises v2 nor exposes a hidden winner");
    Reset("zs_lostcity");
    Check(CSOL_PrecacheScenarioMapVote(),"valid pair of manifests is accepted");
    Check(!CSOL_StartScenarioMapVote(static_cast<RulesProfile>(0),DefaultSeconds) &&
        vote.State()==Phase::Idle,"unsupported profile fails before vote generation");
    for (const auto& variant : LegacyDifficultyMaps) {
        Reset(variant.bsp);
        Check(CSOL_PrecacheScenarioMapVote() && Start(), "legacy difficulty closes real asset precache and vote startup");
        const auto ballot = vote.View(0, 0, globals.time);
        Check(HasChoice(ballot, variant.voteId) && HasChoice(ballot, variant.mapId),
            "legacy difficulty and current map have independent choices");
        Check(!std::filesystem::exists(root / "maps" / (std::string(variant.tableName) + ".bsp")),
            "variant does not require the old placeholder BSP");
        Check(vote.Connect(1, 101) && vote.Cast(1, 101, generation, variant.voteId, globals.time) == Ballot::Accepted,
            "authoritative ballot accepts the legacy difficulty ID");
        const auto winner = vote.Finish(globals.time + DefaultSeconds, 0);
        Check(winner && winner->id == variant.voteId && winner->mapName == variant.tableName,
            "the winning choice retains the requested ruleset");
        MapResources resources;
        const bool loaded = resources.BeginMapFromCatalog(RulesProfile::StandardVer2, variant.bsp, files, error, variant.voteId);
        Check(loaded, "real positional loaders accept the variant");
        if (!loaded) { std::cerr << error.path << ' ' << error.detail.message << '\n'; continue; }
        const auto& tables = *resources.Tables();
        Check(tables.monsterTypes.source.records.front().fields.size()==17 &&
            !tables.monsterTypes.rows.empty() && std::all_of(tables.monsterTypes.rows.begin(),
                tables.monsterTypes.rows.end(),[](const auto& monster){return monster.experience==0;}),
            "real legacy monster tables lack exp and use the requested zero reward");
        Check(tables.rulesProfile==RulesProfile::StandardVer2 && tables.rounds.headerRecord==6 &&
            tables.rounds.rows.size()==20 && tables.rounds.rows.front().recordIndex==7 &&
            tables.rounds.rows.back().recordIndex==26,"variant uses the original positional mode and row offsets");
        Check(tables.mapId == variant.mapId && tables.mapName == variant.bsp,
            "base BSP and combat identity remain intact");
        Check(tables.rounds.rows.size() == 20 && tables.rounds.source.records.at(1).fields.at(1) == "180",
            "legacy variant retains the twenty original 180-second rounds");
        Check(resources.Reload(files, error) && resources.Tables()->rounds.rows.size() == 20,
            "same-map replay keeps the selected variant");
        const auto* prior=resources.Tables();
        missingFile="maps/zbs_"+std::string(variant.tableName)+".cso";
        Check(!resources.Reload(files,error) && resources.Tables()==prior &&
            resources.Tables()->rounds.rows.size()==20 && error.path==missingFile,
            "failed reload preserves the active twenty-round variant");
        missingFile.clear();
        const bool left=variant.mapId==74;
        Check(resources.BeginMapFromCatalog(RulesProfile::StandardVer2,left?"zs_2gate":"zs_lostcity",files,error,variant.voteId) &&
            resources.Tables()->mapId==(left?75:74) && resources.Tables()->rounds.rows.size()==5,
            "a stale variant cannot switch the rules on a different BSP");
        Check(!resources.BeginMapFromCatalog(static_cast<RulesProfile>(0),variant.bsp,files,error,variant.voteId) &&
            !resources.Tables(),"unsupported profile clears the old map and never guesses a rule");
        for(const auto* prefix:{"maps/zbs_","maps/zbs_wave_","maps/ZBS_ZT_"}){
            Reset(variant.bsp);
            missingFile = prefix + std::string(variant.tableName) + ".cso";
            Check(CSOL_PrecacheScenarioMapVote() && Start(), "missing variant table does not block other ballots");
            const auto incomplete = vote.View(0, 0, globals.time);
            Check(!HasChoice(incomplete, variant.voteId) && HasChoice(incomplete, variant.mapId) &&
                std::all_of(std::begin(LegacyDifficultyMaps),std::end(LegacyDifficultyMaps),
                    [&](const auto& other){return variant.voteId==other.voteId || HasChoice(incomplete,other.voteId);}),
                "missing table hides its legacy card only");
        }
    }
}
// Exercise each new ticket independently, including failure at the BSP gate.
// The complete catalog test below also checks every previously issued ticket.
void NineTickets()
{
    const auto collect = [](const char* current, RulesProfile profile, const char* blocked = "")
    {
        Reset(current);
        blockedMap = blocked;
        Check(CSOL_PrecacheScenarioMapVote(), "nine-ticket assets");
        Check(CSOL_StartScenarioMapVote(profile, DefaultSeconds), "nine-ticket production ballot");
        return vote.View(0, 0, globals.time);
    };
    const auto modern = RulesProfile::StandardVer2;
    const auto classic = collect("zs_chaos", RulesProfile::Classic);
    Check(!HasChoice(classic,117), "classic excludes the modern mother nest ballot");
    const auto visible = collect("zs_angra", modern);
    Check(HasChoice(visible,117) && advertised.size() == (HasChoice(visible,60209) ? 82u : 80u),
        "mother nest and complete resources for the installed tier");
    const int grades[]{5,6,6,4,5,6,6,6}, rounds[]{30,30,20,50,50,2,7,2};
    for (int i = 0; i < 8; ++i)
    {
        const auto id = static_cast<std::uint16_t>(60201+i);
        const auto* entry = FindChallenge(id);
        Check(entry && HasChoice(visible,id) && HasChoice(classic,id), "challenge offered in both profiles");
        if (!entry) continue;
        MapResources map;
        ResourceError error;
        const ResourceFileApi files{Load, Release};
        if (!map.BeginMapFromCatalog(modern, entry->bsp, files, error, id))
        {
            std::cerr << "ticket=" << id << " " << error.path << " " << error.detail.message << '\n';
            Check(false, "load challenge tables");
            continue;
        }
        Check(map.Tables() && map.Tables()->mapId == entry->mapId &&
            map.Tables()->rounds.rows.size() == static_cast<std::size_t>(rounds[i]), "challenge stage count");
        Check(map.Reload(files, error) && map.Tables() &&
            map.Tables()->rounds.rows.size() == static_cast<std::size_t>(rounds[i]), "challenge reload");
        for (int requested = 0; requested <= 7; ++requested)
            Check(TicketGrade(id,requested)==grades[i] && TicketGrade(117,requested)==requested,
                "override applies to the challenge alone");
        const auto legacy = collect(entry->bsp, RulesProfile::Classic);
        Check(HasChoice(legacy,id) && vote.Connect(32,142) &&
            vote.Cast(32,142,generation,id,globals.time)==Ballot::Accepted, "classic challenge ballot");
        const auto won=vote.Finish(globals.time+DefaultSeconds,0);
        Check(won && won->id==id && won->mapName==entry->tableName &&
              TicketGrade(id,1,true)==1, "classic challenge destination and replay grade");
        Check(map.BeginMapFromCatalog(RulesProfile::Classic,entry->bsp,files,error,id) &&
            map.LoadedTicket()==id && map.Tables()->mapId==entry->mapId &&
            map.Tables()->difficultyLimit==1 && map.Tables()->rounds.rows.size()==entry->rounds,
            "classic ticket loads its installed schedule");
        Check(!HasChoice(collect("zs_chaos",RulesProfile::Classic,entry->bsp),id),
            "classic challenge requires complete physical map");
        const auto voteWithoutMap = collect("zs_angra", modern, entry->bsp);
        Check(!HasChoice(voteWithoutMap,id) && HasChoice(voteWithoutMap,117), "no placeholder BSP");
        const auto ballot = collect(entry->bsp, modern);
        Check(HasChoice(ballot,id) && vote.Connect(32,142) &&
            vote.Cast(32,142,generation,id,globals.time)==Ballot::Accepted, "challenge ballot");
        const auto winner=vote.Finish(globals.time+DefaultSeconds,0);
        Check(winner && winner->id==id && winner->mapName==entry->tableName, "same-map vote identity");
    }
    const auto noNest = collect("zs_lostcity",modern,"zs_angra");
    Check(!HasChoice(noNest,117) && HasChoice(noNest,60201), "independent original BSP gate");
    const auto ballot = collect("zs_angra",modern);
    Check(HasChoice(ballot,117) && vote.Connect(32,142) &&
        vote.Cast(32,142,generation,117,globals.time)==Ballot::Accepted, "mother nest ballot");
    const auto winner=vote.Finish(globals.time+DefaultSeconds,0);
    Check(winner && winner->id==117 && winner->mapName=="zs_angra", "mother nest vote destination");
    AngraChecks({Load,Release},Check);
}

void FullInstallation()
{
    const auto open = [](const char* current, RulesProfile profile = RulesProfile::StandardVer2)
    {
        Reset(current);
        Check(CSOL_PrecacheScenarioMapVote(), "production catalog precache");
        Check(CSOL_StartScenarioMapVote(profile, DefaultSeconds), "production candidate collection");
        return vote.View(0,0,globals.time);
    };
    const auto all = open("zs_angra");
    std::cout << "modern=" << unsigned(all.count) << " resources=" << advertised.size() << '\n';
    for (const auto& [id, name] : voteMaps) {
        if (!HasChoice(all,id)) std::cerr << "missing " << id << ' ' << name << '\n';
        Check(HasChoice(all,id), "every installed candidate present");
    }
    Check(all.count == 30 && advertised.size() == 82, "modern catalog and downloaded asset count");
    Check(std::set<std::string>(advertised.begin(), advertised.end()).size()==advertised.size(),
        "no repeated precache when tiers share assets");
    for (const auto& [id, name] : voteMaps) {
        if (RequiredCatalog(id) < VoteCatalog::Challenges) continue;
        const auto* variant = FindChallenge(id);
        const auto ballot = open(variant ? variant->bsp : name);
        Check(HasChoice(ballot,id) && vote.Connect(32,142) &&
            vote.Cast(32,142,generation,id,globals.time)==Ballot::Accepted, "new ticket accepts real vote");
        const auto winner=vote.Finish(globals.time+DefaultSeconds,0);
        Check(winner && winner->id==id && winner->mapName==name, "same BSP retains winning ticket");
    }
    const auto classics=open("zs_chaos",RulesProfile::Classic);
    std::cout << "classic=" << unsigned(classics.count) << '\n';
    Check(classics.count==20 && HasChoice(classics,60209),"twenty classic maps including the finale");
    Check(LegacyView(classics,VoteCatalog::Challenges).count==19 &&
          LegacyView(all,VoteCatalog::Challenges).count==29,"v4 keeps both previous slates");
    Check(LegacyView(classics,VoteCatalog::Events).count==11 &&
        LegacyView(classics,VoteCatalog::Expanded).count==11 &&
        LegacyView(classics,VoteCatalog::Base).count==9, "older clients retain the original classic ballots");
    for (const auto& [id, name] : voteMaps)
        Check(HasChoice(classics,id)==bool(FindClassicMap(id)), "classic whitelist and real file check");
    for (const auto& [asset,size] : std::array{
        std::pair{FinalePresentationResource,29},std::pair{ChallengePresentationResource,20},std::pair{EventPresentationResource,18},
        std::pair{ExpandedPresentationResource,14}})
    {
        Reset("zs_chaos");
        missingFile=asset;
        Check(CSOL_PrecacheScenarioMapVote() && Start(), "lower tier remains playable");
        const auto lower=vote.View(0,0,globals.time);
        Check(lower.count==size && !HasChoice(lower,60209) && HasChoice(lower,117)==(size==29) && HasChoice(lower,60208)==(size==29), "missing tier excluded");
    }
    const auto without=[](const char* absent,RulesProfile profile) {
        Reset("zs_chaos");
        missingFile=absent;
        Check(CSOL_PrecacheScenarioMapVote() && CSOL_StartScenarioMapVote(profile,DefaultSeconds),
            "missing a single dependency does not disable voting");
        return vote.View(0,0,globals.time);
    };
    for (const auto* dependency : {"maps/classic/zbs_rrr_zs_chaos.cso","maps/classic/zbs_sk_zs_chaos.cso",
             "maps/classic/zbs_map_trg_zs_chaos.cso","maps/classic/zbs_sp_zs_chaos.cso"}) {
        const auto partial=without(dependency,RulesProfile::Classic);
        Check(!HasChoice(partial,85) && !HasChoice(partial,60207) && HasChoice(partial,60208),
            "base and challenge both require the classic chaos data");
    }
    for (auto profile : {RulesProfile::Classic, RulesProfile::StandardVer2}) {
        const auto nav=without("maps/zs_trapgate.nav",profile);
        Check(!HasChoice(nav,60209) && HasChoice(nav,60205),"the finale requires navigation");
        const auto sp=without(profile==RulesProfile::Classic ?
            "maps/classic/zbs_sp_zs_trapgate.cso" : "maps/zbs_sp_zs_trapgate.cso",profile);
        Check(!HasChoice(sp,60209) && HasChoice(sp,60205),"a bare finale BSP has no player starts");
    }
    const auto cities=without("maps/classic/zbs_wave_zs_lostcity.cso",RulesProfile::Classic);
    Check(!HasChoice(cities,16074) && !HasChoice(cities,60201) && !HasChoice(cities,60202) &&
        HasChoice(cities,16079), "only the shared city source was removed");
    Check(HasChoice(without("maps/zbs_wave_zs_lostcity.cso",RulesProfile::Classic),60201) &&
        HasChoice(without("maps/classic/zbs_wave_zs_lostcity.cso",RulesProfile::StandardVer2),60202),
        "the other profile's missing file does not remove a complete ticket");
    Reset("zs_chaos");
    blockedMap="zs_angra";
    Check(CSOL_PrecacheScenarioMapVote() && Start() && vote.View(0,0,globals.time).count==29,
        "missing mother nest BSP only excludes the original ticket");
    Reset("zs_chaos");
    missingFile="maps/zbs_wave_zs_angra.cso";
    Check(CSOL_PrecacheScenarioMapVote() && Start() && !HasChoice(vote.View(0,0,globals.time),117),
        "missing mother nest table excluded");
    Reset("zs_chaos");
    blockedMap="zs_trap";
    Check(CSOL_PrecacheScenarioMapVote() && Start(),"remaining maps can be played");
    const auto partial=vote.View(0,0,globals.time);
    Check(!HasChoice(partial,60204) && !HasChoice(partial,60205) && !HasChoice(partial,76) &&
        !HasChoice(partial,16076) && HasChoice(partial,117), "shared BSP gate");
    Reset("zs_angra");
    AngraChecks({Load,Release},Check);
}

void SingleCurrentMap()
{
    Reset("zs_deadend");onlyMap="zs_deadend";
    Check(CSOL_PrecacheScenarioMapVote(),"prepare single current-map installation");
    const bool started=Start();Check(started,"a single validated current map is sufficient to start");
    if(!started)return;
    const auto prior=generation;const auto snapshot=vote.View(0,0,globals.time);
    Check(snapshot.count==1&&HasChoice(snapshot,98),"single-current slate contains exactly the real installed map");
    Check(vote.Connect(1,101)&&vote.Cast(1,101,prior,98,globals.time)==Ballot::Accepted,
        "single-current startup accepts its current-generation vote");
    const auto winner=vote.Finish(globals.time+20,UINT32_MAX);
    Check(winner&&winner->mapName=="zs_deadend","single current map settles normally");
    Reset("zs_deadend");onlyMap="zs_deadend";
    Check(CSOL_PrecacheScenarioMapVote()&&Start()&&generation>prior,
        "actual map reset and startup preserve monotonically increasing generation");
    Check(vote.Connect(1,101)&&vote.Cast(1,101,prior,98,globals.time)==Ballot::Stale,
        "previous-map generation cannot vote after reloading the same map");
    Reset("zs_deadend");onlyMap="zs_deadend";blockedMap="zs_deadend";
    Check(CSOL_PrecacheScenarioMapVote()&&!Start(),"current map still fails the ordinary BSP existence gate");
    Reset("zs_deadend");onlyMap="zs_deadend";
    Check(CSOL_PrecacheScenarioMapVote(),"prepare current-map missing-table case");
    missingFile="maps/zbs_wave_zs_deadend.cso";
    Check(!Start(),"current map still requires its actual MapResources closure");
}
int main(int argc,char** argv)
{
    if (argc < 2 || argc > 5) return 2;
    root = argv[1];
    const auto mode = argc >= 3 ? std::string_view(argv[2]) : std::string_view{};
    const bool nine = mode == "--nine-maps";
    const bool full = mode == "--all-maps";
    const bool cardsOnly = mode == "--cards-only";
    const bool classic = mode == "--classic";
    const bool legacy = mode == "--legacy-difficulty";
    if ((legacy || full || nine) != (argc >= 4) || (argc >= 3 && !legacy && !classic && !cardsOnly && !full && !nine)) return 2;
    if (legacy || full || nine) variantResources = argv[3];
    if (argc == 5 && !ReadOriginals(argv[4])) return 2;
    if (nine) NineTickets();
    else if (full) FullInstallation();
    else CardClosure(std::filesystem::is_regular_file(root / "maps/zbs_zs_lostcity_classic.cso"));
    if (legacy) { LegacyDifficulty(); ClassicSurvival(); SingleCurrentMap(); }
    else if (classic) ClassicSurvival();
    else if (!cardsOnly && !full && !nine) { RealFiles(); Failures(); SingleCurrentMap(); }
    Check(allocations == releases, "last actual resource loads released");
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
