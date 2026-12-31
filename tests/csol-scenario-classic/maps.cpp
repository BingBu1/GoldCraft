// SPDX-License-Identifier: GPL-3.0-or-later
// Usage: maps <server cstrike> <staged classic cstrike>
#include "../../native/csol/scenario/core/classic_maps.hpp"
#include "../../native/csol/scenario/core/classic_survival.hpp"
#include "../../native/csol/scenario/core/map_resources.hpp"
#include "../../native/csol/scenario/core/deadend_point.hpp"
#include "../../native/csol/scenario/core/event_reservations.hpp"
#include "../../native/csol/scenario/core/difficulty.hpp"
#include "../../native/csol/scenario/core/drop_items.hpp"
#include "../../native/csol/scenario/core/wall_damage.hpp"
#include "../../native/csol/scenario/bosses/boss_skills.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace csol::scenario;
namespace fs = std::filesystem;
namespace
{
fs::path host, staged;
unsigned opens{},freeCount{},classicReads{},modernReads{};
bool missing{};
int checks{};
void Check(bool ok,const char* text)
{
    ++checks;
    if (!ok) throw std::runtime_error(text);
}
unsigned char* Load(const char* path, int* length)
{
    *length=0;
    const auto name=std::string_view(path);
    const bool classic=name.starts_with("maps/classic/");
    if (classic) ++classicReads;
    else if (name.starts_with("maps/")) ++modernReads;
    if (classic && missing) return nullptr;
    std::ifstream input((classic ? staged : host)/path,std::ios::binary|std::ios::ate);
    if (!input) return nullptr;
    const auto size=input.tellg();
    Check(size>0 && size<=8*1024*1024,"invalid resource length");
    auto bytes=std::make_unique<unsigned char[]>(std::size_t(size)+1);
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.get()),size);
    Check(input.good(),"short resource read");
    *length=static_cast<int>(size);
    ++opens;
    return bytes.release();
}
void Release(void* bytes) { ++freeCount; delete[] static_cast<unsigned char*>(bytes); }
const ResourceFileApi files{Load,Release};

void Run(const ClassicMap& entry)
{
    const auto* variant=FindSurvivalMapVariant(entry.ticket);
    const auto* bsp=variant?variant->bsp:entry.stem;
    const int id=variant?variant->mapId:entry.ticket;
    ResourceError error;
    ConfigError detail;
    auto LoadOk=[&](bool ok)
    {
        if (!ok) std::cerr<<entry.ticket<<" "<<error.path<<" "<<error.detail.byteOffset<<" "<<error.detail.message<<'\n';
        Check(ok,"failed to read configuration");
    };
    MapResources map;
    DifficultyResources difficulty;
    const auto modernBefore=modernReads;
    LoadOk(map.BeginMapFromCatalog(RulesProfile::Classic,bsp,files,error,entry.ticket));
    const auto* tables=map.Tables();
    Check(tables && tables->mapId==id && map.LoadedTicket()==entry.ticket,"ticket and combat identity");
    Check(tables->difficultyLimit==1 && tables->rounds.rows.size()==entry.rounds,"classic sequence");
    Check(!tables->monsterTypes.rows.empty() && !tables->waves.rows.empty(),"populated classic tables");
    Check(!difficulty.BeginClassic(*tables,2,error),"classic refuses modern grade");
    LoadOk(difficulty.BeginClassic(*tables,1,error));
    Check(difficulty.Classic() && !difficulty.Table() && difficulty.SourcePath().empty(),"no grade overlay");
    if (const auto* challenge=FindChallenge(entry.ticket))
    {
        Check(entry.rounds==challenge->rounds && entry.pursuit==(id>76),"correct classic source kind");
        const auto* source=FindClassicMap(id==74 ? 16074 : id==75 ? 16080 : id==76 ? 16076 : id);
        Check(source && std::string_view(entry.stem)==source->stem,"classic challenge table source");
        Check(TicketGrade(entry.ticket,1,true)==1 && TicketGrade(entry.ticket,0,true)==0 &&
              TicketGrade(entry.ticket,1)==challenge->grade,"profile-specific replay uses the correct grade");
        Check((id==85)==tables->chaosRoutes.has_value() && entry.pursuit==tables->triggerRules.has_value(),
            "classic pursuit routes");
        for (unsigned i=0;i<entry.rounds;++i)
            Check(tables->rounds.source.records.at(i+7).fields.at(0)==std::to_string(i+challenge->firstRound),
                "classic physical row mapping");
        if (id==74)
            for (int wave : {7,8,16,19,25}) {
                const auto& group=tables->waves.groups.at(WaveKey(wave));
                Check(!group.contains(36) && !group.contains(37),"absent monster points in city challenge");
            }
    }
    if (entry.ticket == 16074)
    {
        const auto& row = tables->rounds.rows.at(21);
        for (int wave : {14,15,29})
            Check(std::count(row.waves.begin(), row.waves.end(), wave) == 1, "classic city missing or repeated event");
        const auto& closing = tables->rounds.rows.at(45).waves;
        Check(std::count(closing.begin(), closing.end(), 103) == 1 &&
            std::count(closing.begin(), closing.end(), 1033) == 0, "classic missing city wave");
    }
    if (entry.ticket == 16080)
    {
        SpawnPoints points;
        for (int i = 0; i < 4; ++i) points.RegisterMonsterPoint({{}, {}, 1, i}, 0);
        auto plan = map_events::Reservations(*tables, entry.ticket, 0, points);
        Check(plan.classic && plan.Vacant(0) == 4 && plan.Claims(*tables->monsterTypes.Find(1024)),
            "classic thrower reservation");
        points.Clear();
        Check(!map_events::Reservations(*tables, entry.ticket, 0, points).Vacant(0), "reserved unreachable point");
    }
    if (entry.ticket == 98)
    {
        SpawnPoints points;
        points.RegisterMonsterPoint({{1464,-832,240}, {}, 1, 121}, 0);
        points.RegisterMonsterPoint({{1424,-912,240}, {}, 1, 123}, 0);
        Check(!map_events::RestoreDeadEndPoint(points), "unrecognized platform");
        points.RegisterMonsterPoint({{1504,-912,240}, {}, 1, 124}, 0);
        Check(map_events::RestoreDeadEndPoint(points) && points.FindMonsterPoint(1,122)->point.origin ==
            std::array<float,3>{1528,-1024,288}, "missing platform spawn");
        points.RegisterMonsterPoint({{1,2,3}, {}, 1, 122}, 2);
        Check(!map_events::RestoreDeadEndPoint(points) && points.FindMonsterPoint(1,122)->maxSpawn == 2,
            "existing spawn was overwritten");
    }
    const auto before=tables->monsterTypes.rows;
    Check(map.CheckDifficulty(difficulty,detail) && map.ApplyDifficulty(difficulty,detail),"apply classic map");
    for (std::size_t i=0;i<before.size();++i)
    {
        const auto& a=before[i];
        const auto& b=map.Tables()->monsterTypes.rows[i];
        Check(b.health==a.health && b.armor==a.armor && b.speed==a.speed && b.attackDamage==a.attackDamage &&
              b.bonusMoney==a.bonusMoney && !b.experience,"grade scaling changed a classic monster");
    }
    WallRewardSettings wall;
    Check(ReadWallRewardSettings(tables->rounds,difficulty,wall,detail) &&
          !wall.experience && wall.moneyRatio==1,"wall reward metadata");
    DropItemResources drops, replayDrops;
    LoadOk(drops.Load(1,files,error,true));
    Check(drops.Present() && drops.Rules().rows.size()==21,"drop rows");
    for (const auto& row : drops.Rules().rows)
        Check(!row.difficulty && !row.dropEffect && row.removeSeconds==60,"original removal time and drop fields");
    BossSkillResources skills;
    LoadOk(skills.Load(bsp,files,[](const void*){return true;},nullptr,error,true));
    DifficultyResources next;
    Check(difficulty.PrepareSelection(1,next,detail) && next.Classic() && !next.Table() &&
        !difficulty.PrepareSelection(2,next,detail) && next.Classic() && map.CheckDifficulty(next,detail),
        "fixed selection survives replay");
    Check(drops.PrepareSelection(1,replayDrops,detail) &&
        replayDrops.Rules().rows.size()==drops.Rules().rows.size(),"drop replay");
    missing=true;
    Check(!map.Reload(files,error) && map.Tables()==tables && map.LoadedTicket()==entry.ticket,
        "no fallthrough to modern files on missing classic data");
    missing=false;
    LoadOk(map.Reload(files,error));
    Check(modernBefore==modernReads,"classic path accidentally read a modern table");
    const auto reads=classicReads;
    LoadOk(map.BeginMapFromCatalog(RulesProfile::StandardVer2,bsp,files,error,entry.ticket));
    Check(!map.ApplyDifficulty(next,detail),"classic settings cannot be applied to modern data");
    LoadOk(difficulty.BeginMap(bsp,1,files,error));
    Check(!difficulty.Classic() && difficulty.Table() && map.ApplyDifficulty(difficulty,detail),
        "modern selection still uses per-grade stats");
    Check(reads==classicReads,"modern profile loaded classic files");
    Check(opens==freeCount,"resource allocation retained");
    std::cout<<entry.ticket<<" "<<bsp<<" classic rounds="<<entry.rounds<<" actors="<<before.size()
        <<" modern rounds="<<map.Tables()->rounds.rows.size()<<'\n';
}
}
int main(int argc,char** argv)
{
    if (argc!=3) return 2;
    host=argv[1]; staged=argv[2];
    int errors=0;
    Check(std::size(ClassicMaps)==19,"classic original and challenge ticket count");
    for (auto& entry : ClassicMaps)
        try { Run(entry); }
        catch (const std::exception& e)
        { ++errors; std::cerr<<"FAIL "<<entry.ticket<<" "<<e.what()<<'\n'; }
    MapResources map;
    ResourceError error;
    Check(!map.BeginMapFromCatalog(RulesProfile::Classic,"zs_lostcity",files,error,16086),
        "later easy ticket cannot impersonate the original");
    Check(!map.BeginMapFromCatalog(RulesProfile::Classic,"zs_2gate",files,error,16087),
        "unsupported classic 2gate ticket");
    std::cout<<"map checks "<<checks<<" failed "<<errors<<" reads "<<opens<<" released "<<freeCount<<'\n';
    return errors || opens!=freeCount;
}
